// station.cpp: one station's scheduler, rate loop, interlock, encoder and camera (ICS-041).
// JSF deviation D-6: the mount, encoder, tracker and logging come from .hpp headers.
#include <ics/mountd/station.h>

#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include <ics/common/check.hpp>
#include <ics/common/error.hpp>
#include <ics/common/units.hpp>
#include <ics/common/universal_types.h>
#include <ics/cue/extrapolator.h>
#include <ics/encoder/pointing_model.hpp>
#include <ics/encoder/receiver.hpp>
#include <ics/encoder/track.hpp>
#include <ics/frames/geodetic.hpp>
#include <ics/handoff/scheduler.h>
#include <ics/mountd/pli_follower.h>
#include <ics/mount/interlock.hpp>
#include <ics/mount/pwi4_client.hpp>
#include <ics/mount/pwi4_status.hpp>
#include <ics/mount/rate_loop.hpp>
#include <ics/tagger/sampler.hpp>
#include <ics/tracker/camera.h>
#include <ics/tracker/tracker.h>
#include <ics/v1/pli.pb.h>

namespace
{

constexpr std::chrono::milliseconds encoder_wait{20};
constexpr ics::Duration frame_wait = std::chrono::milliseconds(50);
constexpr ics::Duration demand_poll = std::chrono::milliseconds(10);
constexpr ics::Duration command_budget = std::chrono::seconds(1);

void join_thread(std::thread& thread)
{
  if (thread.joinable())
  {
    thread.join();
  }
}

// The station's surveyed position, for the sun.
ics::Result<ics::frames::Geodetic> site_of(const ics::cue::Site& site)
{
  return ics::frames::Geodetic::make(ics::Degrees(site.latitude_deg),
                                     ics::Degrees(site.longitude_deg),
                                     ics::Meters(site.height_m));
}

}  // namespace

namespace ics::mountd
{

const char* mode_name(const Station_mode mode)
{
  const char* name = "fault";
  if (mode == Station_mode::idle)
  {
    name = "idle";
  }
  else if (mode == Station_mode::tracking)
  {
    name = "tracking";
  }
  else if (mode == Station_mode::stopped)
  {
    name = "stopped";
  }
  else if (mode == Station_mode::parking)
  {
    name = "parking";
  }
  else
  {
    static_cast<void>(mode);
  }
  return name;
}

const char* tracker_name(const tracker::Mode mode)
{
  const char* name = "cueing";
  if (mode == tracker::Mode::acquiring)
  {
    name = "acquiring";
  }
  else if (mode == tracker::Mode::tracking)
  {
    name = "tracking";
  }
  else if (mode == tracker::Mode::coasting)
  {
    name = "coasting";
  }
  else
  {
    static_cast<void>(mode);
  }
  return name;
}

const char* sun_fault_name(const mount::SunFault fault)
{
  const char* name = "none";
  if (fault == mount::SunFault::kClock)
  {
    name = "clock";
  }
  else if (fault == mount::SunFault::kEphemeris)
  {
    name = "ephemeris";
  }
  else if (fault == mount::SunFault::kBlocked)
  {
    name = "blocked";
  }
  else
  {
    static_cast<void>(fault);
  }
  return name;
}

const char* loop_fault_name(const mount::Fault fault)
{
  const char* name = "none";
  if (fault == mount::Fault::kLink)
  {
    name = "link";
  }
  else if (fault == mount::Fault::kStaleDemand)
  {
    name = "stale_demand";
  }
  else if (fault == mount::Fault::kInterlock)
  {
    name = "interlock";
  }
  else
  {
    static_cast<void>(fault);
  }
  return name;
}

Axis_bridge::Axis_bridge(encoder::AngleTrack track) : track_(std::move(track))
{
}

Result<encoder::Interpolated> Axis_bridge::axes_at(const UtcTime when)
{
  const std::scoped_lock lock(mutex_);
  return track_.at(when);
}

void Axis_bridge::add(const tagger::Batch& batch)
{
  const std::scoped_lock lock(mutex_);
  track_.add(batch);
}

Station::Station(Key key, Parts parts)
    : config_(std::move(parts.config)),
      clock_(parts.clock),
      camera_(parts.camera),
      logger_(parts.logger),
      mode_(Station_mode::idle),
      loop_fault_(mount::Fault::kNone),
      camera_started_(false),
      inputs_stop_(false),
      loop_stop_(true)
{
  static_cast<void>(key);
}

Station::~Station()
{
  inputs_stop_.store(true);
  loop_stop_.store(true);
  join_thread(control_);
  join_thread(reports_thread_);
  join_thread(frames_);
  join_thread(encoders_);
  if (camera_started_)
  {
    static_cast<void>(camera_.stop());
  }
}

Result<std::unique_ptr<Station>> Station::open(Parts parts)
{
  auto station = std::make_unique<Station>(Key{}, std::move(parts));
  const Status built = station->build();
  if (!built)
  {
    return fail(built.error());
  }
  return station;
}

Status Station::build()
{
  Status built = load_model();
  if (built)
  {
    built = open_axes();
  }
  if (built)
  {
    built = open_receiver();
  }
  if (built)
  {
    built = open_scheduler();
  }
  if (built)
  {
    built = open_interlock();
  }
  if (built)
  {
    built = connect_mount();
  }
  if (built)
  {
    built = start_camera();
  }
  if (built)
  {
    start_threads();
  }
  return built;
}

Status Station::load_model()
{
  const Result<encoder::LoadedModel> loaded = encoder::load_pointing_model(config_.encoder.pointing_model_file);
  if (!loaded)
  {
    return fail(loaded.error());
  }
  if (loaded->station_id != config_.mountd.station_id)
  {
    return fail(Error::kInvalidArgument);
  }
  model_ = loaded->model;
  static_cast<void>(ics::check(model_.has_value()));
  return {};
}

Status Station::open_axes()
{
  Result<encoder::AngleTrack> track = encoder::AngleTrack::make(config_.encoder.encoders);
  if (!track)
  {
    return fail(track.error());
  }
  axes_ = std::make_unique<Axis_bridge>(std::move(*track));
  return {};
}

Status Station::open_receiver()
{
  Result<encoder::DatagramReceiver> receiver =
    encoder::DatagramReceiver::make(config_.encoder.tagger_address, config_.encoder.tagger_port);
  if (!receiver)
  {
    return fail(receiver.error());
  }
  receiver_ = std::move(*receiver);
  return {};
}

Status Station::open_scheduler()
{
  Result<std::unique_ptr<handoff::Scheduler>> made =
    handoff::Scheduler::make(config_.handoff, config_.tracker.tracker, *model_, *axes_, time_);
  if (!made)
  {
    return fail(made.error());
  }
  scheduler_ = std::move(*made);
  reports_ = std::make_unique<Pli_follower>(config_.mountd.pli_folder, *scheduler_);
  return {};
}

Status Station::open_interlock()
{
  // open_scheduler already refused a station that is not a geodetic point.
  const frames::Geodetic site = site_of(config_.handoff.cue.station).value();
  Result<mount::Pwi4Client> client = mount::Pwi4Client::make(config_.mount.pwi4);
  if (!client)
  {
    return fail(client.error());
  }
  Result<mount::SunInterlock> made =
    mount::SunInterlock::make(std::move(*client), clock_, site, config_.mount.interlock);
  if (!made)
  {
    return fail(made.error());
  }
  interlock_ = std::move(*made);
  loop_ = std::make_unique<mount::RateLoop>(*interlock_, *scheduler_, config_.mount.loop);
  return {};
}

Status Station::connect_mount()
{
  const Status connected = interlock_->connect(soon());
  if (!connected)
  {
    return connected;
  }
  const Status azimuth = interlock_->enable(mount::Axis::kAzimuth, soon());
  if (!azimuth)
  {
    return azimuth;
  }
  return interlock_->enable(mount::Axis::kAltitude, soon());
}

Status Station::start_camera()
{
  const Status started = camera_.start(config_.tracker.camera);
  camera_started_ = started.has_value();
  return started;
}

void Station::start_threads()
{
  logger_.info("station_ready", {{"station", config_.mountd.station_id}});
  encoders_ = std::thread([this]
                          {
                            read_encoders();
                          });
  frames_ = std::thread([this]
                        {
                          read_frames();
                        });
  reports_thread_ = std::thread([this]
                                {
                                  reports_->run(inputs_stop_);
                                });
}

void Station::read_encoders()
{
  while (!inputs_stop_.load())
  {
    const Result<tagger::Batch> batch = receiver_->receive(encoder_wait);
    if (batch.has_value())
    {
      axes_->add(*batch);
    }
  }
}

void Station::read_frames()
{
  while (!inputs_stop_.load())
  {
    const Result<tracker::Frame> frame = camera_.next(frame_wait);
    if (frame.has_value())
    {
      static_cast<void>(scheduler_->take(*frame));
      static_cast<void>(camera_.release(*frame));
    }
  }
}

mount::Deadline Station::soon() const
{
  return std::chrono::steady_clock::now() + command_budget;
}

Status Station::arm()
{
  const Result<mount::MountStatus> mount_status = interlock_->status(soon());
  if (!mount_status)
  {
    return fail(mount_status.error());
  }
  const Result<mount::Action::Kind> acted = interlock_->supervise(*mount_status, soon());
  if (!acted)
  {
    return fail(acted.error());
  }
  snapshot_ = interlock_->state();
  if (snapshot_.fault != mount::SunFault::kNone)
  {
    return fail(Error::kUnavailable);
  }
  return {};
}

void Station::wait_for_demand()
{
  bool waiting = !loop_stop_.load();
  while (waiting)
  {
    waiting = !scheduler_->latest().has_value();
    if (waiting)
    {
      std::this_thread::sleep_for(demand_poll);
      waiting = !loop_stop_.load();
    }
  }
}

void Station::remember(const Status& ran)
{
  const std::scoped_lock lock(command_);
  snapshot_ = interlock_->state();
  if (!ran.has_value())
  {
    mode_ = Station_mode::fault;
    loop_fault_ = loop_->stats().fault;
  }
}

void Station::control()
{
  wait_for_demand();
  if (!loop_stop_.load())
  {
    const Status ran = loop_->run(loop_stop_);
    remember(ran);
  }
}

void Station::join_control()
{
  loop_stop_.store(true);
  std::thread control;
  {
    const std::scoped_lock lock(command_);
    control = std::move(control_);
  }
  join_thread(control);
}

Status Station::track()
{
  std::thread previous;
  bool tracking = false;
  {
    const std::scoped_lock lock(command_);
    tracking = mode_ == Station_mode::tracking;
    if (!tracking)
    {
      previous = std::move(control_);
    }
  }
  if (tracking)
  {
    return {};
  }
  join_thread(previous);
  const std::scoped_lock lock(command_);
  const Status armed = arm();
  if (!armed)
  {
    mode_ = Station_mode::fault;
    return armed;
  }
  loop_stop_.store(false);
  loop_fault_ = mount::Fault::kNone;
  mode_ = Station_mode::tracking;
  control_ = std::thread([this]
                         {
                           control();
                         });
  return {};
}

Status Station::stop_mount()
{
  join_control();
  const Status rates = interlock_->stop_rates(soon());
  const Status halted = interlock_->stop(soon());
  const std::scoped_lock lock(command_);
  if (mode_ != Station_mode::fault)
  {
    mode_ = Station_mode::stopped;
  }
  if (rates && halted)
  {
    return {};
  }
  return fail(Error::kUnavailable);
}

Status Station::park()
{
  const Status halted = stop_mount();
  if (!halted)
  {
    return halted;
  }
  const Status armed = arm();
  if (!armed)
  {
    return armed;
  }
  const Status went = interlock_->goto_alt_az(config_.mount.interlock.park, soon());
  if (went)
  {
    const std::scoped_lock lock(command_);
    mode_ = Station_mode::parking;
  }
  return went;
}

Station_status Station::status() const
{
  Station_status out{};
  {
    const std::scoped_lock lock(command_);
    out.station_id = config_.mountd.station_id;
    out.mode = mode_;
    out.interlock_ready = snapshot_.ready;
    out.interlock_active = snapshot_.active;
    out.sun_fault = snapshot_.fault;
    out.loop_fault = loop_fault_;
  }
  const handoff::Handoff_status hand = scheduler_->status();
  out.slewing = hand.slewing;
  out.reports = hand.counts.given;
  out.tracker_mode = scheduler_->mode();
  const tracker::Tracker_counts counts = scheduler_->tracker_counts();
  out.frames = counts.frames;
  out.detections = counts.detections;
  return out;
}

handoff::Take Station::take(const v1::PliRecord& record)
{
  static_cast<void>(ics::check(scheduler_ != nullptr));
  return scheduler_->take(record);
}

uint16 Station::tagger_port() const
{
  static_cast<void>(ics::check(receiver_.has_value()));
  return receiver_->port();
}

}  // namespace ics::mountd
