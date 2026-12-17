// pli_follower.h: follows the segment ics-plid is writing and gives each new
// position report to the station's hand-off scheduler (ICS-041). The store's
// reader already follows a file that is still being written, so ics-plid and
// its contract do not change.
#ifndef ICS_MOUNTD_PLI_FOLLOWER_H
#define ICS_MOUNTD_PLI_FOLLOWER_H

// JSF deviation D-6: ics::store and the scheduler's units come from .hpp headers.
#include <atomic>
#include <filesystem>
#include <optional>

#include <ics/handoff/scheduler.h>
#include <ics/store/segment_reader.hpp>

namespace ics::mountd
{

// Follows the newest segment in one folder until stop is set.
class Pli_follower
{
public:
  Pli_follower(const std::filesystem::path& folder, handoff::Scheduler& scheduler);
  Pli_follower(const Pli_follower&) = delete;
  Pli_follower& operator=(const Pli_follower&) = delete;
  Pli_follower(Pli_follower&&) = delete;
  Pli_follower& operator=(Pli_follower&&) = delete;
  ~Pli_follower() = default;

  // Reads until stop is set. Safe to call from the thread that owns it.
  void run(const std::atomic<bool>& stop);

private:
  // The newest segment in the folder, by the time in its name.
  [[nodiscard]] std::optional<std::filesystem::path> newest() const;
  // Opens newest when it is a different file from the one already open.
  void open_newest();
  // Reads one entry. True when an entry was taken, so the caller reads again.
  [[nodiscard]] bool read_one();

  std::filesystem::path folder_;
  handoff::Scheduler& scheduler_;
  std::optional<std::filesystem::path> open_path_;
  std::optional<store::SegmentReader> reader_;
};

}  // namespace ics::mountd

#endif  // ICS_MOUNTD_PLI_FOLLOWER_H
