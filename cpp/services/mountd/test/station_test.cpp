#include "ics/mountd/station.h"

#include <chrono>
#include <thread>

#include <gtest/gtest.h>

#include "emulated_pwi4.hpp"
#include "mount_support.hpp"
#include "ics/mount/sun.hpp"
#include "mountd_support.hpp"
#include "support.hpp"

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
