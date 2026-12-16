// station.h: one station's mount, encoder, camera and hand-off scheduler
// (ICS-041). It composes those modules and adds nothing to their interfaces.
// track, stop and park are the operator's commands; status reports them.
#ifndef ICS_MOUNTD_STATION_H
#define ICS_MOUNTD_STATION_H

// JSF deviation D-6: the mount, encoder, tracker and logging come from .hpp headers.
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <ics/common/error.hpp>
#include <ics/common/units.hpp>
#include <ics/common/universal_types.h>
#include <ics/encoder/receiver.hpp>
#include <ics/encoder/track.hpp>
#include <ics/tagger/sampler.hpp>
#include <ics/handoff/scheduler.h>
#include <ics/logging/logger.hpp>
#include <ics/mountd/config.h>
#include <ics/mount/interlock.hpp>
#include <ics/mount/rate_loop.hpp>
#include <ics/tracker/tracker.h>
#include <ics/v1/pli.pb.h>

namespace ics::mountd
{

class Pli_follower;

// What the operator has asked the station to do.
enum class Station_mode : uint8
{
  idle,
  tracking,
  stopped,
  parking,
  fault
};

// A sample of the station, safe to take from any thread.
struct Station_status
{
  // The station, as named in the config.
  std::string station_id;
  // The operator's last command, or fault when the rate loop stopped itself.
  Station_mode mode;
  // The tracker's mode.
  tracker::Mode tracker_mode;
  // Whether the demand is the slew's.
  bool slewing;
  // The interlock, as last sampled on the thread that owns it.
  bool interlock_ready;
  // Whether that sample pre-empted a command.
  bool interlock_active;
  // The interlock's fault in that sample.
  mount::SunFault sun_fault;
  // The rate loop's fault, or none while it runs.
  mount::Fault loop_fault;
  // Frames taken, detections, and reports given to the scheduler.
  int64 frames;
  int64 detections;
  int64 reports;
};

// The name of a station mode: idle, tracking, stopped, parking or fault.
[[nodiscard]] const char* mode_name(Station_mode mode);
// The name of a tracker mode: cueing, acquiring, tracking or coasting.
[[nodiscard]] const char* tracker_name(tracker::Mode mode);
// The name of a sun fault: none, clock, ephemeris or blocked.
[[nodiscard]] const char* sun_fault_name(mount::SunFault fault);
// The name of a rate-loop fault: none, link, stale_demand or interlock.
[[nodiscard]] const char* loop_fault_name(mount::Fault fault);

// The mount's axes, filled by the encoder thread and read by the tracker.
class Axis_bridge final : public tracker::Axis_source
{
public:
  explicit Axis_bridge(encoder::AngleTrack track);
  [[nodiscard]] Result<encoder::Interpolated> axes_at(UtcTime when) override;
  // Adds one tagger batch. Safe from the encoder thread.
  void add(const tagger::Batch& batch);

private:
  std::mutex mutex_;
  encoder::AngleTrack track_;
};

// One station. clock, camera and logger must outlive it. Not safe to call
// track, stop_mount and park from two threads at once; status is.
class Station
{
public:
  // Only open makes a station.
  struct Key
  {
    explicit Key() = default;
  };

  // What open builds a station from. The camera is started.
  struct Parts
  {
    Config config;
    mount::ClockSource& clock;
    tracker::Tracking_camera& camera;
    const logging::Logger& logger;
  };

  // kInvalidArgument for a pointing model that is not this station's, or for
  // settings the scheduler or the interlock refuse; kUnavailable when the
  // tagger socket, the mount or the camera cannot be opened.
  [[nodiscard]] static Result<std::unique_ptr<Station>> open(Parts parts);

  Station(Key key, Parts parts);
  ~Station();
  Station(const Station&) = delete;
  Station& operator=(const Station&) = delete;
  Station(Station&&) = delete;
  Station& operator=(Station&&) = delete;

  // Follow demands. kUnavailable when the mount cannot be read, or the
  // interlock has already faulted.
  [[nodiscard]] Status track();
  // Stop the axes where they are.
  [[nodiscard]] Status stop_mount();
  // Stop, then slew to the configured park position.
  [[nodiscard]] Status park();
  [[nodiscard]] Station_status status() const;
  // Gives one report to the scheduler. The follower calls this too.
  [[nodiscard]] handoff::Take take(const v1::PliRecord& record);
  // The UDP port the tagger socket is bound to.
  [[nodiscard]] uint16 tagger_port() const;

private:
  [[nodiscard]] Status build();
  [[nodiscard]] Status load_model();
  [[nodiscard]] Status open_axes();
  [[nodiscard]] Status open_receiver();
  [[nodiscard]] Status open_scheduler();
  [[nodiscard]] Status open_interlock();
  [[nodiscard]] Status connect_mount();
  [[nodiscard]] Status start_camera();
  void start_threads();
  void read_encoders();
  void read_frames();
  void control();
  void wait_for_demand();
  void remember(const Status& ran);
  [[nodiscard]] Status arm();
  [[nodiscard]] mount::Deadline soon() const;
  void join_control();

  Config config_;
  mount::ClockSource& clock_;
  tracker::Tracking_camera& camera_;
  const logging::Logger& logger_;
  std::optional<encoder::PointingModel> model_;
  std::unique_ptr<Axis_bridge> axes_;
  tracker::System_time time_;
  std::optional<encoder::DatagramReceiver> receiver_;
  std::unique_ptr<handoff::Scheduler> scheduler_;
  std::optional<mount::SunInterlock> interlock_;
  std::unique_ptr<mount::RateLoop> loop_;
  std::unique_ptr<Pli_follower> reports_;
  mutable std::mutex command_;
  Station_mode mode_;
  mount::InterlockState snapshot_;
  mount::Fault loop_fault_;
  bool camera_started_;
  std::atomic<bool> inputs_stop_;
  std::atomic<bool> loop_stop_;
  std::thread encoders_;
  std::thread frames_;
  std::thread reports_thread_;
  std::thread control_;
};

}  // namespace ics::mountd

#endif  // ICS_MOUNTD_STATION_H
