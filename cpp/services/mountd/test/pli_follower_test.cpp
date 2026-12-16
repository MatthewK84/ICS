#include "ics/mountd/pli_follower.h"

#include <atomic>
#include <chrono>
#include <optional>
#include <thread>

#include <gtest/gtest.h>

#include "ics/encoder/pointing_model.hpp"
#include "ics/mountd/config.h"
#include "ics/store/segment_writer.hpp"
#include "ics/v1/pli.pb.h"
#include "support.hpp"

namespace {

using ics::timing::testing::TempDir;

class Deaf_axes final : public ics::tracker::Axis_source {
 public:
  [[nodiscard]] ics::Result<ics::encoder::Interpolated> axes_at(const ics::UtcTime /*when*/) override {
    return ics::fail(ics::Error::kOutOfRange);
  }
};

ics::v1::PliRecord target_record() {
  ics::v1::PliRecord record;
  record.set_entity_id("uas-1");
  const ics::UtcTime valid = ics::logging::system_now() - std::chrono::milliseconds(100);
  record.set_valid_utc_ns(ics::to_utc_ns(valid));
  record.set_received_utc_ns(ics::to_utc_ns(ics::logging::system_now()));
  record.set_fix_type(ics::v1::PliRecord::FIX_TYPE_THREE_DIMENSIONAL);
  record.mutable_position()->set_latitude_deg(40.001);
  record.mutable_position()->set_longitude_deg(-100.001);
  record.mutable_position()->set_height_ellipsoid_m(740.0);
  record.set_horizontal_sigma_m(1.5);
  record.set_vertical_sigma_m(3.0);
  return record;
}

class Follower_rig {
 public:
  explicit Follower_rig(const std::filesystem::path& folder) : folder_(folder) {
    const auto config = ics::config::read_file(ICS_MOUNTD_EXAMPLE, &ics::mountd::read_config);
    EXPECT_TRUE(config.has_value());
    model_ = ics::encoder::PointingModel::make({}).value();
    auto made = ics::handoff::Scheduler::make(config->handoff, config->tracker.tracker, *model_, axes_, time_);
    EXPECT_TRUE(made.has_value()) << (made ? "" : ics::to_string(made.error()));
    scheduler_ = std::move(*made);
    std::filesystem::create_directories(folder_);
  }

  ics::handoff::Scheduler& scheduler() { return *scheduler_; }

  void append(const ics::v1::PliRecord& record) {
    if (!writer_) {
      auto opened = ics::store::SegmentWriter::open(folder_, ics::logging::system_now());
      EXPECT_TRUE(opened.has_value());
      writer_ = std::move(*opened);
    }
    EXPECT_TRUE(writer_->append(record).has_value());
    EXPECT_TRUE(writer_->flush().has_value());
  }

 private:
  std::filesystem::path folder_;
  std::optional<ics::encoder::PointingModel> model_;
  Deaf_axes axes_;
  ics::tracker::System_time time_;
  std::unique_ptr<ics::handoff::Scheduler> scheduler_;
  std::optional<ics::store::SegmentWriter> writer_;
};

TEST(PliFollower, GivesEachNewRecordToTheScheduler) {
  const TempDir dir;
  Follower_rig rig(dir / "pli");
  ics::mountd::Pli_follower follower(dir / "pli", rig.scheduler());
  std::atomic<bool> stop{false};
  std::thread thread([&follower, &stop] { follower.run(stop); });
  rig.append(target_record());
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (std::chrono::steady_clock::now() < deadline && rig.scheduler().status().counts.given == 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  stop.store(true);
  thread.join();
  EXPECT_GE(rig.scheduler().status().counts.given, 1);
}

TEST(PliFollower, SkipsEventsAndARecordThatDoesNotParse) {
  const TempDir dir;
  Follower_rig rig(dir / "pli");
  ics::v1::PliEvent event;
  event.set_entity_id("uas-1");
  auto writer = ics::store::SegmentWriter::open(dir / "pli", ics::logging::system_now());
  ASSERT_TRUE(writer.has_value());
  ASSERT_TRUE(writer->append(event).has_value());
  ASSERT_TRUE(writer->flush().has_value());
  ics::mountd::Pli_follower follower(dir / "pli", rig.scheduler());
  std::atomic<bool> stop{false};
  std::thread thread([&follower, &stop] { follower.run(stop); });
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  stop.store(true);
  thread.join();
  EXPECT_EQ(rig.scheduler().status().counts.given, 0);
}

}  // namespace
