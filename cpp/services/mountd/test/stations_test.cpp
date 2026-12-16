// ICS-041's "Done when": three stations track one target from one cue.
#include "ics/mountd/station.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "emulated_pwi4.hpp"
#include "mount_support.hpp"
#include "frame_maker.h"
#include "ics/encoder/pointing_model.hpp"
#include "ics/mount/sun.hpp"
#include "ics/store/segment_writer.hpp"
#include "ics/tagger/pps_clock.hpp"
#include "ics/tagger/sampler.hpp"
#include "mountd_support.hpp"
#include "support.hpp"
#include "udp_sender.hpp"
#include "world.h"

namespace {

using ics::handoff_test::Flight;
using ics::handoff_test::origin;
using ics::handoff_test::point;
using ics::handoff_test::record_of;
using ics::handoff_test::sample_of;
using ics::handoff_test::stations;
using ics::handoff_test::tracking;
using ics::timing::testing::TempDir;

constexpr ics::uint32 counts_per_rev = 16'777'216U;
constexpr ics::int64 sample_ns = 1'000'000;
constexpr ics::int32 batch_count = 10;
constexpr double central_part = 4.0;
constexpr Flight target_flight{{0.0, -20.0, 55.0}, {0.0, 40.0, 55.0}, 0.0, 40.0, 0.0};

struct Cue_clock {
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
  ics::frames::EnuFrame range = ics::frames::EnuFrame(point(origin));
};

[[nodiscard]] double flight_seconds(const Cue_clock& clock) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - clock.start).count();
}

[[nodiscard]] ics::encoder::Direction direction_of(const Cue_clock& clock, const ics::cue::Site& site) {
  const ics::cue::Station station = ics::cue::station_at(clock.range, point(site));
  const ics::handoff_test::Sample sample = sample_of(target_flight, flight_seconds(clock));
  ics::cue::Estimate truth{};
  truth.time = ics::logging::system_now();
  truth.state = {sample.position[0], sample.position[1], sample.position[2], 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
  const ics::Result<ics::cue::Cue> cue = ics::cue::cue_for(truth, station);
  ics::encoder::Direction direction{};
  if (cue.has_value())
  {
    direction = {cue->azimuth_rad, cue->elevation_rad};
  }
  return direction;
}

[[nodiscard]] ics::int32 counts_for(const double radians) {
  const double scaled = (radians / (2.0 * std::numbers::pi)) * static_cast<double>(counts_per_rev);
  return static_cast<ics::int32>(std::llround(scaled));
}

void fill_sample(ics::tagger::Sample& sample, const ics::int64 stamp, const ics::mount::AltAz& pointing) {
  sample.utc_ns = stamp;
  sample.bound_ns = sample_ns;
  sample.azimuth_counts = counts_for(pointing.azimuth.value());
  sample.elevation_counts = counts_for(pointing.altitude.value());
  sample.state = ics::tagger::ClockState::kLocked;
}

void send_encoder(const std::atomic<bool>& stop, ics::mount::testing::EmulatedPwi4& mount,
                  const ics::encoder::testing::UdpSender& sender) {
  ics::int64 stamp = ics::to_utc_ns(ics::logging::system_now());
  ics::uint32 sequence = 0;
  ics::tagger::Batch batch{};
  int filled = 0;
  while (!stop.load()) {
    const ics::int64 now = ics::to_utc_ns(ics::logging::system_now());
    while ((filled < batch_count) && ((stamp + sample_ns) <= now)) {
      fill_sample(batch.samples[static_cast<std::size_t>(filled)], stamp, mount.pointing());
      stamp += sample_ns;
      ++filled;
    }
    if (filled == batch_count) {
      batch.sequence = sequence;
      EXPECT_TRUE(sender.send(batch));
      ++sequence;
      filled = 0;
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
  }
}

class Painted_camera final : public ics::tracker::Tracking_camera {
 public:
  Painted_camera(ics::mount::testing::EmulatedPwi4& mount, const Cue_clock& clock, const ics::cue::Site& site)
      : mount_(mount), clock_(clock), site_(site) {}

  [[nodiscard]] ics::Status start(const ics::tracker::Camera_settings& settings) override {
    width_ = settings.region.width;
    height_ = settings.region.height;
    return {};
  }
  [[nodiscard]] ics::Result<ics::tracker::Frame> next(const ics::Duration timeout) override {
    std::this_thread::sleep_for(timeout < std::chrono::milliseconds(20) ? timeout : std::chrono::milliseconds(20));
    ics::tracker_test::Frame_maker maker(width_, height_, 1000.0);
    const ics::encoder::Direction target = direction_of(clock_, site_);
    const std::optional<ics::tracker::Pixel_point> pixel = pixel_of(target);
    if (pixel.has_value()) {
      maker.spot(pixel->x, pixel->y, 1.2, 2000.0);
    }
    ics::tracker::Frame frame = maker.frame(ics::logging::system_now() - std::chrono::milliseconds(15));
    bytes_ = std::vector<ics::uint8>(frame.bytes.begin(), frame.bytes.end());
    frame.bytes = bytes_;
    frame.number = ++number_;
    return frame;
  }
  [[nodiscard]] ics::Status release(const ics::tracker::Frame& /*frame*/) override { return {}; }
  [[nodiscard]] ics::Status stop() override { return {}; }

  [[nodiscard]] bool centred() const {
    const std::optional<ics::tracker::Pixel_point> pixel = pixel_of(direction_of(clock_, site_));
    bool inside = false;
    if (pixel.has_value()) {
      const bool across = std::abs(pixel->x - ics::handoff_test::boresight_x) <= (static_cast<double>(width_) / central_part);
      inside = across && (std::abs(pixel->y - ics::handoff_test::boresight_y) <= (static_cast<double>(height_) / central_part));
    }
    return inside;
  }

 private:
  [[nodiscard]] std::optional<ics::tracker::Pixel_point> pixel_of(const ics::encoder::Direction& target) const {
    const ics::mount::AltAz pointing = mount_.pointing();
    const ics::encoder::Direction line{ics::encoder::wrap_turn(pointing.azimuth.value()), pointing.altitude.value()};
    const ics::Result<ics::tracker::Pixel_point> pixel =
        ics::tracker::pixel_of_sky(target, line, tracking().camera);
    std::optional<ics::tracker::Pixel_point> inside;
    if (pixel.has_value()) {
      inside = *pixel;
    }
    return inside;
  }

  ics::mount::testing::EmulatedPwi4& mount_;
  const Cue_clock& clock_;
  ics::cue::Site site_;
  ics::int32 width_ = 128;
  ics::int32 height_ = 96;
  ics::int64 number_ = 0;
  std::vector<ics::uint8> bytes_;
};

[[nodiscard]] std::array<ics::mount::testing::EmulatedAxis, 2> aimed(const ics::encoder::Direction& direction) {
  std::array<ics::mount::testing::EmulatedAxis, 2> axes = ics::mount::testing::default_axes();
  double azimuth = direction.azimuth_rad * 180.0 / std::numbers::pi;
  if (azimuth > 180.0) {
    azimuth -= 360.0;
  }
  axes[0].position_deg = azimuth;
  axes[1].position_deg = direction.elevation_rad * 180.0 / std::numbers::pi;
  return axes;
}

void write_reports(const std::atomic<bool>& stop, const std::filesystem::path& folder, const Cue_clock& clock) {
  auto writer = ics::store::SegmentWriter::open(folder, ics::logging::system_now());
  if (!writer.has_value())
  {
    return;
  }
  while (!stop.load()) {
    const ics::handoff_test::Sample sample = sample_of(target_flight, flight_seconds(clock));
    const ics::int64 valid = ics::to_utc_ns(ics::logging::system_now() - std::chrono::milliseconds(100));
    EXPECT_TRUE(writer->append(record_of(clock.range, "uas-1", sample, valid)).has_value());
    EXPECT_TRUE(writer->flush().has_value());
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

[[nodiscard]] ics::mountd::Config config_for(const std::filesystem::path& dir, const ics::cue::Site& site,
                                                 const ics::mount::testing::EmulatedPwi4& mount) {
  ics::mountd::Config config = ics::mountd::testing::example_in(dir);
  config.mountd.station_id = "station";
  ics::mountd::testing::write_model(config.encoder.pointing_model_file, config.mountd.station_id);
  config.handoff.cue.station = site;
  config.handoff.count = 1;
  config.handoff.pairings[0] = {"uas-1", "int-1"};
  config.tracker.tracker = tracking();
  config.tracker.camera.region = {0, 0, 128, 96};
  config.tracker.camera.format = ics::tracker::Pixel_format::mono16;
  config.mount.pwi4.port = mount.port();
  config.mount.pwi4.timeout = std::chrono::milliseconds(40);
  config.mount.pwi4.retry.attempts = 1;
  config.mount.loop.rate_hz = 20.0;
  config.mount.loop.stale_after = std::chrono::seconds(1);
  config.mount.loop.max_failed_periods = 30;
  config.encoder.encoders.azimuth.counts_per_rev = counts_per_rev;
  config.encoder.encoders.elevation.counts_per_rev = counts_per_rev;
  return config;
}

[[nodiscard]] bool tracks(const ics::cue::Site& site, const std::filesystem::path& dir, const Cue_clock& clock) {
  const ics::encoder::Direction initial = direction_of(clock, site);
  ics::mount::testing::EmulatedPwi4 mount(aimed(initial));
  ics::mountd::Config config = config_for(dir, site, mount);
  ics::mount::testing::TestClock time(ics::mount::testing::night());
  const ics::frames::Geodetic where = point(site);
  mount.set_sun(ics::mount::sun_position(time.now(), where, {}).value());
  Painted_camera camera(mount, clock, site);
  ics::mountd::testing::Logged logged;
  ics::mountd::Station::Parts parts{.config = std::move(config), .clock = time, .camera = camera, .logger = logged.logger};
  auto station = ics::mountd::Station::open(std::move(parts));
  EXPECT_TRUE(station.has_value()) << (station ? "" : ics::to_string(station.error()));
  if (!station) {
    return false;
  }
  std::atomic<bool> stop{false};
  ics::encoder::testing::UdpSender sender((*station)->tagger_port());
  std::thread encoder([&stop, &mount, &sender] { send_encoder(stop, mount, sender); });
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  EXPECT_TRUE((*station)->track().has_value());
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
  bool held = false;
  while (std::chrono::steady_clock::now() < deadline) {
    const ics::mountd::Station_status status = (*station)->status();
    held = (status.tracker_mode == ics::tracker::Mode::tracking) && camera.centred();
    if (held) {
      break;
    }
  }
  EXPECT_TRUE((*station)->stop_mount().has_value());
  stop.store(true);
  encoder.join();
  if (!held) {
    const ics::mountd::Station_status status = (*station)->status();
    ADD_FAILURE() << "mode " << ics::mountd::mode_name(status.mode) << " tracker "
                  << ics::mountd::tracker_name(status.tracker_mode) << " frames " << status.frames
                  << " detections " << status.detections << " reports " << status.reports << " centred "
                  << camera.centred() << " fault " << ics::mountd::loop_fault_name(status.loop_fault) << " sun "
                  << ics::mountd::sun_fault_name(status.sun_fault);
  }
  return held;
}

TEST(MountdStations, ThreeStationsTrackOneTarget) {
  const TempDir dir;
  const Cue_clock clock;
  std::filesystem::create_directories(dir / "pli");
  std::atomic<bool> stop{false};
  std::thread reports([&stop, &dir, &clock] { write_reports(stop, dir / "pli", clock); });
  int tracking_stations = 0;
  for (const ics::cue::Site& site : stations) {
    if (tracks(site, dir / "", clock)) {
      ++tracking_stations;
    }
  }
  stop.store(true);
  reports.join();
  EXPECT_EQ(tracking_stations, 3);
}

}  // namespace
