// clock_watch.h: the station clock for the sun interlock (ICS-041). It follows
// ics-timingd's time-quality stream, as ics-camd's QualityWatch does, and
// presents it as the interlock's ClockSource. No code moves out of ics-camd.
#ifndef ICS_MOUNTD_CLOCK_WATCH_H
#define ICS_MOUNTD_CLOCK_WATCH_H

// JSF deviation D-6: ics::Duration, ics::UtcTime and the interlock come from .hpp headers.
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include <ics/common/units.hpp>
#include <ics/mount/interlock.hpp>
#include <ics/v1/time_quality.pb.h>

namespace grpc
{
class ClientContext;
}  // namespace grpc

namespace ics::mountd
{

// ics-timingd's reports, from the moment this is made until it is destroyed.
// now() is the host clock, which ics-timingd disciplines. health() is the
// latest report: nothing until the first, and the last one if the stream ends.
class Clock_watch final : public mount::ClockSource
{
public:
  explicit Clock_watch(const std::filesystem::path& socket);
  ~Clock_watch() override;
  Clock_watch(const Clock_watch&) = delete;
  Clock_watch& operator=(const Clock_watch&) = delete;
  Clock_watch(Clock_watch&&) = delete;
  Clock_watch& operator=(Clock_watch&&) = delete;

  // Waits up to timeout for the first report: whether one came.
  [[nodiscard]] bool wait_for_report(const Duration timeout);
  // The host's UTC.
  [[nodiscard]] UtcTime now() override;
  // The latest report, or nothing before the first.
  [[nodiscard]] std::optional<mount::ClockHealth> health() override;
  // The latest report itself, empty before the first.
  [[nodiscard]] v1::TimeQuality report() const;

private:
  // The thread: reads each report until the stream ends.
  void watch(const std::filesystem::path& socket);
  // Whether that clock state is traceable to UTC.
  [[nodiscard]] static bool traceable(v1::TimeQuality::ClockState state);

  std::unique_ptr<grpc::ClientContext> context_;
  mutable std::mutex mutex_;
  std::condition_variable changed_;
  v1::TimeQuality latest_;
  bool reported_;
  bool ended_;
  // Last, so the thread starts after the members it uses.
  std::thread watcher_;
};

}  // namespace ics::mountd

#endif  // ICS_MOUNTD_CLOCK_WATCH_H
