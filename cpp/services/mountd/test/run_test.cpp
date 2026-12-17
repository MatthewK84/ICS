#include "ics/mountd/run.hpp"

#include <fstream>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <pthread.h>
#include <signal.h>

#include "emulated_pwi4.hpp"
#include "ics/mount/sun.hpp"
#include "ics/timingd/report_server.hpp"
#include "ics/v1/time_quality.pb.h"
#include "mountd_support.hpp"
#include "support.hpp"

namespace {

using ics::mountd::testing::BlockedSigterm;
using ics::mountd::testing::Logged;
using ics::mountd::testing::example_in;
using ics::mountd::testing::wait_for_file;
using ics::timing::testing::DescriptorLimit;
using ics::timing::testing::TempDir;

TEST(MountdRun, RejectsABadCommandLine) {
  const std::vector<const char*> none{};
  const std::vector<const char*> extra{"ics-mountd", "other.toml"};
  EXPECT_EQ(ics::mountd::run(none, "ics-mountd.toml"), ics::mountd::kExitUsage);
  EXPECT_EQ(ics::mountd::run(extra, "ics-mountd.toml"), ics::mountd::kExitUsage);
}

TEST(MountdRun, RejectsAMissingConfigFile) {
  const TempDir dir;
  const std::vector<const char*> args{"ics-mountd"};
  EXPECT_EQ(ics::mountd::run(args, dir / "missing.toml"), ics::mountd::kExitUsage);
}

TEST(MountdRun, ReportsNoDescriptorForSignals) {
  const TempDir dir;
  const ics::mountd::Config config = example_in(dir / "");
  const BlockedSigterm blocked;
  Logged logged;
  int status = 0;
  {
    const DescriptorLimit limit;
    status = ics::mountd::serve(config, logged.logger);
  }
  EXPECT_EQ(status, ics::mountd::kExitUnavailable);
  EXPECT_TRUE(logged.has("no descriptor for SIGINT and SIGTERM"));
}

std::filesystem::path written_config(const std::filesystem::path& path,
                                      const std::vector<std::pair<std::string, std::string>>& edits) {
  std::ifstream input(ICS_MOUNTD_EXAMPLE);
  std::string text((std::istreambuf_iterator<char>(input)), {});
  for (const auto& edit : edits) {
    const std::size_t at = text.find(edit.first);
    EXPECT_NE(at, std::string::npos) << edit.first;
    if (at != std::string::npos) {
      text.replace(at, edit.first.size(), edit.second);
    }
  }
  std::ofstream output(path);
  output << text;
  return path;
}

TEST(MountdRun, ReadsAConfigAndStopsWhenTheCameraIsMissing) {
  const TempDir dir;
  const auto time_socket = dir / "time-quality";
  auto server = ics::timingd::ReportServer::open(time_socket);
  ASSERT_TRUE(server.has_value());
  ics::v1::TimeQuality quality;
  quality.set_station_id("station-1");
  quality.set_clock_state(ics::v1::TimeQuality::CLOCK_STATE_LOCKED);
  quality.set_time_utc_ns(ics::to_utc_ns(ics::logging::system_now()));
  quality.set_error_bound_ns(1000);
  const std::string bytes = quality.SerializeAsString();
  (*server)->reserve(bytes.size());
  (*server)->post(std::as_bytes(std::span(bytes)));
  const std::filesystem::path path = written_config(
      dir / "ics-mountd.toml", {{"time_socket = \"/run/ics-timingd/time-quality\"", "time_socket = \"" + time_socket.string() + "\""},
            {"time_wait_ns = 2_000_000_000", "time_wait_ns = 1_000_000_000"},
            {"camera = \"Fake_1\"", "camera = \"missing-camera\""},
            {"fake_camera = true", "fake_camera = false"},
            {"pointing_model_file = \"/etc/ics/pointing-model.json\"",
             "pointing_model_file = \"" + (dir / "missing.json").string() + "\""}});
  const std::vector<const char*> args{"ics-mountd"};
  testing::internal::CaptureStderr();
  EXPECT_EQ(ics::mountd::run(args, path), ics::mountd::kExitUnavailable);
  const std::string logged = testing::internal::GetCapturedStderr();
  EXPECT_EQ(logged.find("no_time_quality"), std::string::npos) << logged;
  EXPECT_NE(logged.find("unavailable"), std::string::npos) << logged;
}

TEST(MountdRun, ReadsAConfigAndStopsWhenTheStationCannotOpen) {
  const TempDir dir;
  const std::filesystem::path path = written_config(
      dir / "ics-mountd.toml", {{"time_wait_ns = 2_000_000_000", "time_wait_ns = 1_000_000"},
            {"pointing_model_file = \"/etc/ics/pointing-model.json\"",
             "pointing_model_file = \"" + (dir / "missing.json").string() + "\""},
            {"pli_folder = \"/var/lib/ics/pli\"", "pli_folder = \"" + (dir / "pli").string() + "\""}});
  const std::vector<const char*> args{"ics-mountd"};
  EXPECT_EQ(ics::mountd::run(args, path), ics::mountd::kExitUnavailable);
}

TEST(MountdRun, StopsWhenTheCommandSocketPathDoesNotFit) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = example_in(dir / "");
  config.mount.pwi4.port = mount.port();
  config.mountd.time_wait = std::chrono::milliseconds(1);
  config.mountd.command_socket = std::string(108, 'b');
  const ics::frames::Geodetic site =
      ics::frames::Geodetic::make(ics::Degrees(config.handoff.cue.station.latitude_deg),
                                  ics::Degrees(config.handoff.cue.station.longitude_deg),
                                  ics::Meters(config.handoff.cue.station.height_m))
          .value();
  mount.set_sun(ics::mount::sun_position(ics::logging::system_now(), site, {}).value());
  const BlockedSigterm blocked;
  Logged logged;
  EXPECT_EQ(ics::mountd::serve(config, logged.logger), ics::mountd::kExitUnavailable);
  EXPECT_TRUE(logged.has("start_failed"));
}

TEST(MountdRun, ServesUntilSigterm) {
  const TempDir dir;
  ics::mount::testing::EmulatedPwi4 mount;
  ics::mountd::Config config = example_in(dir / "");
  config.mount.pwi4.port = mount.port();
  const ics::frames::Geodetic site =
      ics::frames::Geodetic::make(ics::Degrees(config.handoff.cue.station.latitude_deg),
                                  ics::Degrees(config.handoff.cue.station.longitude_deg),
                                  ics::Meters(config.handoff.cue.station.height_m))
          .value();
  mount.set_sun(ics::mount::sun_position(ics::logging::system_now(), site, {}).value());
  const BlockedSigterm blocked;
  Logged logged;
  const pthread_t self = ::pthread_self();
  std::thread stopper([&config, self] {
    EXPECT_TRUE(wait_for_file(config.mountd.command_socket));
    ::pthread_kill(self, SIGTERM);
  });
  EXPECT_EQ(ics::mountd::serve(config, logged.logger), ics::mountd::kExitStopped);
  stopper.join();
  EXPECT_TRUE(logged.has("\"event\":\"started\""));
  EXPECT_TRUE(logged.has("\"event\":\"stopped\""));
}

}  // namespace
