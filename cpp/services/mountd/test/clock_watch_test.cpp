#include "ics/mountd/clock_watch.h"

#include <chrono>
#include <memory>
#include <span>
#include <string>

#include "ics/logging/logger.hpp"

#include <gtest/gtest.h>

#include "ics/timingd/report_server.hpp"
#include "ics/v1/time_quality.pb.h"
#include "support.hpp"

namespace {

using ics::mountd::Clock_watch;
using ics::timing::testing::TempDir;

ics::v1::TimeQuality report_in(const ics::v1::TimeQuality::ClockState state) {
  ics::v1::TimeQuality quality;
  quality.set_station_id("station-1");
  quality.set_clock_state(state);
  quality.set_time_utc_ns(ics::to_utc_ns(ics::logging::system_now()));
  quality.set_error_bound_ns(1000);
  return quality;
}

std::unique_ptr<ics::timingd::ReportServer> serve(const std::filesystem::path& socket,
                                                  const ics::v1::TimeQuality& report) {
  auto server = ics::timingd::ReportServer::open(socket);
  EXPECT_TRUE(server.has_value());
  const std::string bytes = report.SerializeAsString();
  (*server)->reserve(bytes.size());
  (*server)->post(std::as_bytes(std::span(bytes)));
  return std::move(*server);
}

TEST(MountdClockWatch, FollowsALockedReport) {
  const TempDir dir;
  const auto server = serve(dir / "time", report_in(ics::v1::TimeQuality::CLOCK_STATE_LOCKED));
  Clock_watch watch(dir / "time");
  ASSERT_TRUE(watch.wait_for_report(std::chrono::seconds(5)));
  const std::optional<ics::mount::ClockHealth> health = watch.health();
  ASSERT_TRUE(health.has_value());
  EXPECT_TRUE(health->traceable);
  EXPECT_EQ(health->error_bound, ics::Duration(1000));
  EXPECT_EQ(watch.report().station_id(), "station-1");
  const ics::Duration skew = ics::logging::system_now() - watch.now();
  EXPECT_LT(skew, std::chrono::seconds(2));
  EXPECT_GT(skew, std::chrono::seconds(-2));
}

TEST(MountdClockWatch, TreatsHoldoverAsTraceableAndFreeRunningAsNot) {
  const TempDir dir;
  const auto hold = serve(dir / "hold", report_in(ics::v1::TimeQuality::CLOCK_STATE_HOLDOVER));
  Clock_watch holding(dir / "hold");
  ASSERT_TRUE(holding.wait_for_report(std::chrono::seconds(5)));
  EXPECT_TRUE(holding.health()->traceable);
  const auto free_server = serve(dir / "free", report_in(ics::v1::TimeQuality::CLOCK_STATE_FREE_RUNNING));
  Clock_watch running(dir / "free");
  ASSERT_TRUE(running.wait_for_report(std::chrono::seconds(5)));
  EXPECT_FALSE(running.health()->traceable);
}

TEST(MountdClockWatch, EndsWithoutAReportWhenTimingdIsAbsent) {
  const TempDir dir;
  Clock_watch watch(dir / "missing");
  EXPECT_FALSE(watch.wait_for_report(std::chrono::seconds(5)));
  EXPECT_FALSE(watch.health().has_value());
  EXPECT_EQ(watch.report().station_id(), "");
}

TEST(MountdClockWatch, TimesOutWhileTheStreamStaysOpen) {
  const TempDir dir;
  auto server = ics::timingd::ReportServer::open(dir / "time");
  ASSERT_TRUE(server.has_value());
  Clock_watch watch(dir / "time");
  EXPECT_FALSE(watch.wait_for_report(std::chrono::milliseconds(50)));
  EXPECT_FALSE(watch.health().has_value());
}

}  // namespace
