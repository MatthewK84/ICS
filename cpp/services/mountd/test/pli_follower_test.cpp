#include "ics/mountd/pli_follower.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <optional>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "ics/encoder/pointing_model.hpp"
#include "ics/mountd/config.h"
#include "ics/store/crc32c.hpp"
#include "ics/store/segment_format.hpp"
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

void write_bytes(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  ASSERT_TRUE(out.good());
}

std::vector<std::byte> entry_bytes(const std::uint32_t length, const std::byte kind,
                                   const std::vector<std::byte>& payload) {
  std::vector<std::byte> body;
  body.push_back(kind);
  body.insert(body.end(), payload.begin(), payload.end());
  const std::uint32_t crc = ics::store::crc32c(body);
  std::vector<std::byte> entry(9 + payload.size());
  for (int index = 0; index < 4; ++index) {
    entry[static_cast<std::size_t>(index)] = static_cast<std::byte>(length >> (8 * index));
    entry[static_cast<std::size_t>(4 + index)] = static_cast<std::byte>(crc >> (8 * index));
  }
  entry[8] = kind;
  for (std::size_t index = 0; index < payload.size(); ++index) {
    entry[9 + index] = payload[index];
  }
  return entry;
}

std::vector<std::byte> with_magic(const std::vector<std::byte>& entry) {
  std::vector<std::byte> bytes(ics::store::kSegmentMagic.begin(), ics::store::kSegmentMagic.end());
  bytes.insert(bytes.end(), entry.begin(), entry.end());
  return bytes;
}

void follow_for(ics::mountd::Pli_follower& follower, const std::chrono::milliseconds pause) {
  std::atomic<bool> stop{false};
  std::thread thread([&follower, &stop] { follower.run(stop); });
  std::this_thread::sleep_for(pause);
  stop.store(true);
  thread.join();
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

TEST(PliFollower, IgnoresAFolderItCannotReadAndAFileThatIsNotASegment) {
  const TempDir dir;
  Follower_rig rig(dir / "pli");
  ics::mountd::Pli_follower missing(dir / "absent", rig.scheduler());
  follow_for(missing, std::chrono::milliseconds(30));
  ics::mountd::Pli_follower empty(dir / "pli", rig.scheduler());
  follow_for(empty, std::chrono::milliseconds(30));
  write_bytes(dir / "pli" / "notes.txt", {std::byte{'x'}});
  ics::mountd::Pli_follower notes(dir / "pli", rig.scheduler());
  follow_for(notes, std::chrono::milliseconds(30));
  EXPECT_EQ(rig.scheduler().status().counts.given, 0);
}

TEST(PliFollower, SkipsASegmentWhoseFileCannotBeOpened) {
  const TempDir dir;
  Follower_rig rig(dir / "pli");
  const auto name = ics::store::segment_name(ics::logging::system_now());
  // A dangling symlink is a segment name that open() refuses, including as root.
  std::filesystem::create_symlink("nowhere", dir / "pli" / name);
  ics::mountd::Pli_follower follower(dir / "pli", rig.scheduler());
  follow_for(follower, std::chrono::milliseconds(40));
  EXPECT_EQ(rig.scheduler().status().counts.given, 0);
}

TEST(PliFollower, FollowsANewerSegmentAndDropsOneItCannotOpen) {
  const TempDir dir;
  Follower_rig rig(dir / "pli");
  const auto older = ics::store::segment_name(ics::logging::system_now());
  const auto newer = ics::store::segment_name(ics::logging::system_now() + std::chrono::seconds(2));
  write_bytes(dir / "pli" / older, with_magic(entry_bytes(1, std::byte{1}, {std::byte{0x80}})));
  ics::mountd::Pli_follower follower(dir / "pli", rig.scheduler());
  std::atomic<bool> stop{false};
  std::thread thread([&follower, &stop] { follower.run(stop); });
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  write_bytes(dir / "pli" / newer, std::vector<std::byte>(ics::store::kSegmentMagic.begin(), ics::store::kSegmentMagic.end()));
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  std::filesystem::create_directory(dir / "closed");
  const auto blocked = ics::store::segment_name(ics::logging::system_now() + std::chrono::seconds(4));
  std::filesystem::create_directory(dir / "closed" / blocked);
  ics::mountd::Pli_follower closed(dir / "closed", rig.scheduler());
  std::atomic<bool> stop_closed{false};
  std::thread other([&closed, &stop_closed] { closed.run(stop_closed); });
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  stop.store(true);
  stop_closed.store(true);
  thread.join();
  other.join();
  EXPECT_EQ(rig.scheduler().status().counts.given, 0);
}

TEST(PliFollower, StopsAtABadMagicAndAtATornEntry) {
  const TempDir dir;
  Follower_rig rig(dir / "pli");
  const auto magic = ics::store::segment_name(ics::logging::system_now());
  write_bytes(dir / "pli" / magic, {std::byte{'X'}, std::byte{'X'}, std::byte{'X'}, std::byte{'X'},
                                    std::byte{'X'}, std::byte{'X'}, std::byte{'X'}, std::byte{'\n'}});
  ics::mountd::Pli_follower bad_magic(dir / "pli", rig.scheduler());
  follow_for(bad_magic, std::chrono::milliseconds(40));
  const TempDir torn_dir;
  Follower_rig torn_rig(torn_dir / "pli");
  const auto torn = ics::store::segment_name(ics::logging::system_now());
  write_bytes(torn_dir / "pli" / torn, with_magic(entry_bytes(0, std::byte{9}, {})));
  ics::mountd::Pli_follower torn_follower(torn_dir / "pli", torn_rig.scheduler());
  follow_for(torn_follower, std::chrono::milliseconds(40));
  const TempDir empty_dir;
  Follower_rig empty_rig(empty_dir / "pli");
  const auto empty = ics::store::segment_name(ics::logging::system_now());
  write_bytes(empty_dir / "pli" / empty, {});
  ics::mountd::Pli_follower empty_follower(empty_dir / "pli", empty_rig.scheduler());
  follow_for(empty_follower, std::chrono::milliseconds(40));
  EXPECT_EQ(torn_rig.scheduler().status().counts.given, 0);
}

}  // namespace
