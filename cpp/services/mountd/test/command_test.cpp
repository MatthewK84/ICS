#include "ics/mountd/command_client.hpp"
#include "ics/mountd/command_server.hpp"
#include "ics/mountd/run.hpp"

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "emulated_pwi4.hpp"
#include "mount_support.hpp"
#include "ics/mount/sun.hpp"
#include "mountd_support.hpp"
#include "support.hpp"

namespace {

using ics::mountd::testing::Logged;
using ics::mountd::testing::Quiet_camera;
using ics::mountd::testing::example_in;
using ics::timing::testing::TempDir;

int client(const std::string& command, const std::filesystem::path& socket, std::string& line) {
  testing::internal::CaptureStdout();
  const std::vector<const char*> args{"ics-station", command.c_str(), socket.c_str()};
  const int status = ics::mountd::run_station(args, stdout);
  line = testing::internal::GetCapturedStdout();
  return status;
}

TEST(MountdCommand, RejectsABadCommand) {
  const std::vector<const char*> none{"ics-station"};
  const std::vector<const char*> jog{"ics-station", "jog"};
  const std::vector<const char*> extra{"ics-station", "status", "/run/ics-mountd/command", "again"};
  EXPECT_EQ(ics::mountd::run_station(none, stdout), ics::mountd::kExitUsage);
  EXPECT_EQ(ics::mountd::run_station(jog, stdout), ics::mountd::kExitUsage);
  EXPECT_EQ(ics::mountd::run_station(extra, stdout), ics::mountd::kExitUsage);
}

TEST(MountdCommand, UsesTheDefaultSocketWhenNoneIsNamed) {
  const std::vector<const char*> status{"ics-station", "status"};
  const std::vector<const char*> track{"ics-station", "track"};
  const std::vector<const char*> stop{"ics-station", "stop"};
  const std::vector<const char*> park{"ics-station", "park"};
  EXPECT_EQ(ics::mountd::run_station(status, stdout), ics::mountd::kExitUnavailable);
  EXPECT_EQ(ics::mountd::run_station(track, stdout), ics::mountd::kExitUnavailable);
  EXPECT_EQ(ics::mountd::run_station(stop, stdout), ics::mountd::kExitUnavailable);
  EXPECT_EQ(ics::mountd::run_station(park, stdout), ics::mountd::kExitUnavailable);
}

TEST(MountdCommand, ReportsASocketItCannotReach) {
  const TempDir dir;
  std::string line;
  EXPECT_EQ(client("status", dir / "missing", line), ics::mountd::kExitUnavailable);
  EXPECT_TRUE(line.empty());
}

TEST(MountdCommand, StatusStopTrackAndPark) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = example_in(dir / "");
  config.mount.pwi4.port = mount.port();
  config.mount.pwi4.timeout = std::chrono::milliseconds(50);
  config.mount.pwi4.retry.attempts = 1;
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  const ics::frames::Geodetic site =
      ics::frames::Geodetic::make(ics::Degrees(config.handoff.cue.station.latitude_deg),
                                  ics::Degrees(config.handoff.cue.station.longitude_deg),
                                  ics::Meters(config.handoff.cue.station.height_m))
          .value();
  mount.set_sun(ics::mount::sun_position(clock.now(), site, {}).value());
  Quiet_camera camera;
  Logged logged;
  ics::mountd::Station::Parts parts{.config = config, .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = ics::mountd::Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value()) << ics::to_string(station.error());
  auto server = ics::mountd::CommandServer::open(**station, config, logged.logger);
  ASSERT_TRUE(server.has_value());
  std::string line;
  EXPECT_EQ(client("status", config.mountd.command_socket, line), ics::mountd::kExitStopped);
  EXPECT_NE(line.find("\"mode\":\"idle\""), std::string::npos) << line;
  EXPECT_EQ(client("track", config.mountd.command_socket, line), ics::mountd::kExitStopped);
  EXPECT_NE(line.find("\"accepted\":true"), std::string::npos) << line;
  EXPECT_EQ(client("stop", config.mountd.command_socket, line), ics::mountd::kExitStopped);
  EXPECT_EQ(client("park", config.mountd.command_socket, line), ics::mountd::kExitStopped);
  EXPECT_GE(mount.seen().gotos, 1U);
}

TEST(MountdCommand, RefusesASocketPathThatDoesNotFit) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = example_in(dir / "");
  config.mount.pwi4.port = mount.port();
  config.mountd.command_socket = std::string(108, 'a');
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  ics::mountd::Station::Parts parts{.config = config, .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = ics::mountd::Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value());
  EXPECT_EQ(ics::mountd::CommandServer::open(**station, config, logged.logger).error(),
            ics::Error::kInvalidArgument);
}

TEST(MountdCommand, ReportsARefusedCommand) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = example_in(dir / "");
  config.mount.pwi4.port = mount.port();
  config.mount.pwi4.timeout = std::chrono::milliseconds(50);
  config.mount.pwi4.retry.attempts = 1;
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  const ics::frames::Geodetic site =
      ics::frames::Geodetic::make(ics::Degrees(config.handoff.cue.station.latitude_deg),
                                  ics::Degrees(config.handoff.cue.station.longitude_deg),
                                  ics::Meters(config.handoff.cue.station.height_m))
          .value();
  mount.set_sun(ics::mount::sun_position(clock.now(), site, {}).value());
  Quiet_camera camera;
  Logged logged;
  ics::mountd::Station::Parts parts{.config = config, .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = ics::mountd::Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value()) << ics::to_string(station.error());
  auto server = ics::mountd::CommandServer::open(**station, config, logged.logger);
  ASSERT_TRUE(server.has_value());
  std::string line;
  mount.fail_path("/mount/stop", 1);
  EXPECT_EQ(client("stop", config.mountd.command_socket, line), ics::mountd::kExitUnavailable);
  EXPECT_NE(line.find("\"accepted\":false"), std::string::npos) << line;
  mount.fail_path("/mount/goto_alt_az", 1);
  EXPECT_EQ(client("park", config.mountd.command_socket, line), ics::mountd::kExitUnavailable);
  EXPECT_NE(line.find("\"accepted\":false"), std::string::npos) << line;
  clock.free_running();
  EXPECT_EQ(client("track", config.mountd.command_socket, line), ics::mountd::kExitUnavailable);
  EXPECT_NE(line.find("\"accepted\":false"), std::string::npos) << line;
}

TEST(MountdCommand, RefusesASocketInAMissingDirectory) {
  const TempDir dir;
  ics::mountd::Config config = example_in(dir / "");
  config.mountd.command_socket = dir / "missing" / "command";
  ics::mount::testing::EmulatedPwi4 mount;
  config.mount.pwi4.port = mount.port();
  ics::mount::testing::TestClock clock(ics::mount::testing::night());
  Quiet_camera camera;
  Logged logged;
  ics::mountd::Station::Parts parts{.config = config, .clock = clock, .camera = camera, .logger = logged.logger};
  auto station = ics::mountd::Station::open(std::move(parts));
  ASSERT_TRUE(station.has_value());
  EXPECT_EQ(ics::mountd::CommandServer::open(**station, config, logged.logger).error(), ics::Error::kUnavailable);
}

}  // namespace
