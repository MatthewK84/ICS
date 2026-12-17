#include "ics/mountd/station.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "emulated_pwi4.hpp"
#include "mount_support.hpp"
#include "ics/mount/rate_loop.hpp"
#include "ics/mount/sun.hpp"
#include "ics/v1/pli.pb.h"
#include "mountd_support.hpp"
#include "support.hpp"
#include "udp_sender.hpp"

namespace {

using ics::mountd::Station;
using ics::mountd::testing::Logged;
using ics::mountd::testing::Quiet_camera;
using ics::mountd::testing::example_in;
using ics::timing::testing::TempDir;

class Broken_camera final : public ics::tracker::Tracking_camera {
 public:
  [[nodiscard]] ics::Status start(const ics::tracker::Camera_settings& /*settings*/) override {
    return ics::fail(ics::Error::kUnavailable);
  }
  [[nodiscard]] ics::Result<ics::tracker::Frame> next(const ics::Duration /*timeout*/) override {
    return ics::fail(ics::Error::kEmpty);
  }
  [[nodiscard]] ics::Status release(const ics::tracker::Frame& /*frame*/) override { return {}; }
  [[nodiscard]] ics::Status stop() override { return {}; }
};

ics::mountd::Config mounted(const std::filesystem::path& dir, const ics::mount::testing::EmulatedPwi4& mount) {
  ics::mountd::Config config = example_in(dir);
  config.mount.pwi4.port = mount.port();
  config.mount.pwi4.timeout = std::chrono::milliseconds(50);
  config.mount.pwi4.retry.attempts = 1;
  return config;
}

void place_sun(ics::mount::testing::EmulatedPwi4& mount, const ics::mountd::Config& config,
               ics::mount::testing::TestClock& clock) {
  const ics::frames::Geodetic site =
      ics::frames::Geodetic::make(ics::Degrees(config.handoff.cue.station.latitude_deg),
                                  ics::Degrees(config.handoff.cue.station.longitude_deg),
                                  ics::Meters(config.handoff.cue.station.height_m))
          .value();
  mount.set_sun(ics::mount::sun_position(clock.now(), site, {}).value());
}

TEST(MountdStation, RefusesAMissingPointingModel) {
  const TempDir dir;
  ics::mountd::Config config = example_in(dir / "");
  config.encoder.pointing_model_file = dir / "missing.json";
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_FALSE(Station::open(std::move(parts)).has_value());
}

TEST(MountdStation, RefusesATaggerAddressThatIsNotIpv4) {
  const TempDir dir;
  ics::mountd::Config config = example_in(dir / "");
  config.encoder.tagger_address = "not-an-address";
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kInvalidArgument);
}

TEST(MountdStation, RefusesAParkTheSunCanReach) {
  const TempDir dir;
  ics::mountd::Config config = example_in(dir / "");
  config.mount.interlock.park.altitude = ics::Radians(0.52);
  config.mount.interlock.park.azimuth = ics::Radians(3.141592653589793);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kInvalidArgument);
}

TEST(MountdStation, RefusesAModelForAnotherStation) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mountd::testing::write_model(config.encoder.pointing_model_file, "other-station");
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kInvalidArgument);
}

TEST(MountdStation, RefusesAMountThatIsNotListening) {
  const TempDir dir;
  ics::mountd::Config config = example_in(dir / "");
  config.mount.pwi4.port = 9;
  config.mount.pwi4.timeout = std::chrono::milliseconds(20);
  config.mount.pwi4.retry.attempts = 1;
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kUnavailable);
}

TEST(MountdStation, RefusesACameraThatWillNotStart) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Broken_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kUnavailable);
}

TEST(MountdStation, StopsAndParks) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  place_sun(mount, config, clock);
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = config, .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value()) << ics::to_string(station.error());
  EXPECT_EQ((*station)->status().mode, ics::mountd::Station_mode::idle);
  ASSERT_TRUE((*station)->track().has_value());
  ASSERT_TRUE((*station)->track().has_value());
  EXPECT_EQ((*station)->status().mode, ics::mountd::Station_mode::tracking);
  ASSERT_TRUE((*station)->park().has_value());
  EXPECT_EQ((*station)->status().mode, ics::mountd::Station_mode::parking);
  EXPECT_GE(mount.seen().gotos, 1U);
  EXPECT_EQ((*station)->tagger_port() > 0, true);
}

TEST(MountdStation, NamesEveryReportedState) {
  EXPECT_STREQ(ics::mountd::mode_name(ics::mountd::Station_mode::idle), "idle");
  EXPECT_STREQ(ics::mountd::mode_name(ics::mountd::Station_mode::tracking), "tracking");
  EXPECT_STREQ(ics::mountd::mode_name(ics::mountd::Station_mode::stopped), "stopped");
  EXPECT_STREQ(ics::mountd::mode_name(ics::mountd::Station_mode::parking), "parking");
  EXPECT_STREQ(ics::mountd::mode_name(ics::mountd::Station_mode::fault), "fault");
  EXPECT_STREQ(ics::mountd::tracker_name(ics::tracker::Mode::cueing), "cueing");
  EXPECT_STREQ(ics::mountd::tracker_name(ics::tracker::Mode::acquiring), "acquiring");
  EXPECT_STREQ(ics::mountd::tracker_name(ics::tracker::Mode::tracking), "tracking");
  EXPECT_STREQ(ics::mountd::tracker_name(ics::tracker::Mode::coasting), "coasting");
  EXPECT_STREQ(ics::mountd::sun_fault_name(ics::mount::SunFault::kNone), "none");
  EXPECT_STREQ(ics::mountd::sun_fault_name(ics::mount::SunFault::kClock), "clock");
  EXPECT_STREQ(ics::mountd::sun_fault_name(ics::mount::SunFault::kEphemeris), "ephemeris");
  EXPECT_STREQ(ics::mountd::sun_fault_name(ics::mount::SunFault::kBlocked), "blocked");
  EXPECT_STREQ(ics::mountd::loop_fault_name(ics::mount::Fault::kNone), "none");
  EXPECT_STREQ(ics::mountd::loop_fault_name(ics::mount::Fault::kLink), "link");
  EXPECT_STREQ(ics::mountd::loop_fault_name(ics::mount::Fault::kStaleDemand), "stale_demand");
  EXPECT_STREQ(ics::mountd::loop_fault_name(ics::mount::Fault::kInterlock), "interlock");
}

TEST(MountdStation, RefusesEncodersWithTooFewCounts) {
  const TempDir dir;
  ics::mountd::Config config = example_in(dir / "");
  config.encoder.encoders.azimuth.counts_per_rev = 1;
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kInvalidArgument);
}

TEST(MountdStation, RefusesAPlanWithNoEngagements) {
  const TempDir dir;
  ics::mountd::Config config = example_in(dir / "");
  config.handoff.count = 0;
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kInvalidArgument);
}

TEST(MountdStation, RefusesAMountPortOfZero) {
  const TempDir dir;
  ics::mountd::Config config = example_in(dir / "");
  config.mount.pwi4.port = 0;
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kInvalidArgument);
}

TEST(MountdStation, RefusesWhenAnAxisWillNotEnable) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  mount.fail_path("/mount/enable", 1);
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  EXPECT_EQ(Station::open(std::move(parts)).error(), ics::Error::kUnavailable);
}

TEST(MountdStation, RefusesToTrackWhenStatusFails) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  place_sun(mount, config, clock);
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value());
  mount.fail_path("/status", 1);
  EXPECT_FALSE((*station)->track().has_value());
  EXPECT_EQ((*station)->status().mode, ics::mountd::Station_mode::fault);
}

TEST(MountdStation, RefusesToTrackWhenTheInterlockCannotAct) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  place_sun(mount, config, clock);
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value());
  clock.free_running();
  mount.fail_path("/mount/stop", 1);
  EXPECT_FALSE((*station)->track().has_value());
}

TEST(MountdStation, ReportsAStopTheMountRefuses) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  place_sun(mount, config, clock);
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = config, .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value());
  mount.fail_path("/mount/offset", 1);
  EXPECT_FALSE((*station)->stop_mount().has_value());
  mount.fail_path("/mount/stop", 1);
  EXPECT_FALSE((*station)->park().has_value());
  mount.fail_path("/mount/goto_alt_az", 1);
  EXPECT_FALSE((*station)->park().has_value());
}

class One_frame final : public ics::tracker::Tracking_camera {
 public:
  void release_frame() { ready_.store(true); }

  [[nodiscard]] ics::Status start(const ics::tracker::Camera_settings& /*settings*/) override { return {}; }

  [[nodiscard]] ics::Result<ics::tracker::Frame> next(const ics::Duration timeout) override {
    if (!ready_.load() || sent_) {
      std::this_thread::sleep_for(timeout);
      return ics::fail(ics::Error::kEmpty);
    }
    sent_ = true;
    bytes_.assign(static_cast<std::size_t>(128 * 96 * 2), 0);
    return ics::tracker::Frame{1, when_, 128, 96, ics::tracker::Pixel_format::mono16, bytes_, 0};
  }

  [[nodiscard]] ics::Status release(const ics::tracker::Frame& /*frame*/) override { return {}; }
  [[nodiscard]] ics::Status stop() override { return {}; }

  ics::UtcTime when_{};

 private:
  std::atomic<bool> ready_{false};
  bool sent_ = false;
  std::vector<ics::uint8> bytes_;
};

void send_locked_batch(const ics::encoder::testing::UdpSender& sender, const ics::int64 first) {
  ics::tagger::Batch batch{};
  batch.sequence = 1;
  for (int index = 0; index < 10; ++index) {
    ics::tagger::Sample& sample = batch.samples[static_cast<std::size_t>(index)];
    sample.utc_ns = first + static_cast<ics::int64>(index) * 1'000'000;
    sample.bound_ns = 1'000;
    sample.state = ics::tagger::ClockState::kLocked;
  }
  EXPECT_TRUE(sender.send(batch));
}

TEST(MountdStation, FaultsWhenTheRateLoopStops) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  config.mount.loop.rate_hz = 0.0;
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  place_sun(mount, config, clock);
  One_frame camera;
  Logged logged;
  Station::Parts parts{.config = config, .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value()) << ics::to_string(station.error());
  const ics::int64 first = ics::to_utc_ns(ics::logging::system_now());
  camera.when_ = ics::utc_from_ns(first + 4'000'000);
  ics::encoder::testing::UdpSender sender((*station)->tagger_port());
  send_locked_batch(sender, first);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  ics::v1::PliRecord record;
  record.set_entity_id("uas-1");
  record.set_valid_utc_ns(ics::to_utc_ns(ics::logging::system_now()));
  record.set_received_utc_ns(record.valid_utc_ns());
  record.set_fix_type(ics::v1::PliRecord::FIX_TYPE_THREE_DIMENSIONAL);
  record.mutable_position()->set_latitude_deg(40.001);
  record.mutable_position()->set_longitude_deg(-100.001);
  record.mutable_position()->set_height_ellipsoid_m(740.0);
  record.set_horizontal_sigma_m(1.5);
  record.set_vertical_sigma_m(3.0);
  EXPECT_EQ((*station)->take(record), ics::handoff::Take::given);
  camera.release_frame();
  ASSERT_TRUE((*station)->track().has_value());
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (std::chrono::steady_clock::now() < deadline &&
         (*station)->status().mode != ics::mountd::Station_mode::fault) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_EQ((*station)->status().mode, ics::mountd::Station_mode::fault);
  ASSERT_TRUE((*station)->track().has_value());
  const auto retry_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (std::chrono::steady_clock::now() < retry_deadline &&
         (*station)->status().mode != ics::mountd::Station_mode::fault) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_EQ((*station)->status().mode, ics::mountd::Station_mode::fault);
  static_cast<void>((*station)->stop_mount());
  EXPECT_EQ((*station)->status().mode, ics::mountd::Station_mode::fault);
}

TEST(MountdStation, RefusesToParkWhenTheClockIsNotTraceable) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  place_sun(mount, config, clock);
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value()) << ics::to_string(station.error());
  clock.free_running();
  EXPECT_FALSE((*station)->park().has_value());
  EXPECT_NE((*station)->status().mode, ics::mountd::Station_mode::parking);
}

TEST(MountdStation, FaultsWhenTheClockIsNotTraceable) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = mounted(dir / "", mount);
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  place_sun(mount, config, clock);
  Quiet_camera camera;
  Logged logged;
  Station::Parts parts{.config = std::move(config), .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value());
  clock.free_running();
  EXPECT_FALSE((*station)->track().has_value());
  EXPECT_EQ((*station)->status().mode, ics::mountd::Station_mode::fault);
  EXPECT_EQ((*station)->status().sun_fault, ics::mount::SunFault::kClock);
}

}  // namespace
