#include "ics/mountd/run.hpp"

#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <pthread.h>
#include <signal.h>

#include "emulated_pwi4.hpp"
#include "ics/mount/sun.hpp"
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
