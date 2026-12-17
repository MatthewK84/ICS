// pli_follower.cpp: the newest PLI segment, followed into the scheduler (ICS-041).
// JSF deviation D-6: ics::store and ics::Result come from .hpp headers.
#include <ics/mountd/pli_follower.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <ics/common/check.hpp>
#include <ics/common/error.hpp>
#include <ics/common/units.hpp>
#include <ics/common/universal_types.h>
#include <ics/handoff/scheduler.h>
#include <ics/store/segment_format.hpp>
#include <ics/store/segment_reader.hpp>
#include <ics/store/segment_writer.hpp>
#include <ics/v1/pli.pb.h>

namespace
{

constexpr ics::Duration poll_period = std::chrono::milliseconds(10);

// Gives a position report to the scheduler. Events are not reports.
bool give(const ics::store::Entry& entry, ics::handoff::Scheduler& scheduler)
{
  bool given = false;
  if (entry.kind == ics::store::EntryKind::kRecord)
  {
    ics::v1::PliRecord record;
    const ics::int32 size = static_cast<ics::int32>(entry.payload.size());
    if (record.ParseFromArray(entry.payload.data(), size))
    {
      static_cast<void>(scheduler.take(record));
      given = true;
    }
  }
  return given;
}

}  // namespace

namespace ics::mountd
{

Pli_follower::Pli_follower(const std::filesystem::path& folder, handoff::Scheduler& scheduler)
    : folder_(folder), scheduler_(scheduler)
{
  static_cast<void>(ics::check(!folder_.empty()));
}

std::optional<std::filesystem::path> Pli_follower::newest() const
{
  std::error_code error;
  std::filesystem::directory_iterator item(folder_, error);
  const std::filesystem::directory_iterator end;
  std::vector<std::filesystem::path> found;
  while ((!error) && (item != end))
  {
    const std::string name = item->path().filename().string();
    if (store::is_segment_name(name))
    {
      found.push_back(item->path());
    }
    item.increment(error);
  }
  std::optional<std::filesystem::path> best;
  if (!found.empty())
  {
    std::ranges::sort(found);
    best = found.back();
  }
  return best;
}

void Pli_follower::open_newest()
{
  const std::optional<std::filesystem::path> path = newest();
  const bool same = path.has_value() && open_path_.has_value() && (*path == *open_path_);
  if ((!path.has_value()) || same)
  {
    return;
  }
  Result<store::SegmentReader> opened = store::SegmentReader::open(*path);
  if (opened.has_value())
  {
    open_path_ = path;
    reader_ = std::move(*opened);
  }
}

bool Pli_follower::read_one()
{
  bool took = false;
  if (reader_.has_value())
  {
    const Result<std::optional<store::Entry>> entry = reader_->next();
    const bool unfinished = reader_->stopped() && (reader_->sound_bytes() == ics::uint64{0});
    if ((!entry.has_value()) || unfinished)
    {
      reader_.reset();
      open_path_.reset();
    }
    else if (reader_->stopped())
    {
      reader_.reset();
    }
    else if (entry->has_value())
    {
      static_cast<void>(give(**entry, scheduler_));
      took = true;
    }
    else
    {
      took = false;
    }
  }
  return took;
}

void Pli_follower::run(const std::atomic<bool>& stop)
{
  while (!stop.load())
  {
    open_newest();
    const bool took = read_one();
    if (!took)
    {
      std::this_thread::sleep_for(poll_period);
    }
  }
}

}  // namespace ics::mountd
