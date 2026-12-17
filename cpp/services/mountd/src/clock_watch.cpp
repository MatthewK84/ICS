// clock_watch.cpp: ics-timingd's time-quality stream, as the interlock's clock (ICS-041).
// JSF deviation D-6: ics::UtcTime and the interlock come from .hpp headers.
#include <ics/mountd/clock_watch.h>

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>

#include <grpcpp/grpcpp.h>
#include <grpcpp/security/credentials.h>

#include <ics/common/check.hpp>
#include <ics/common/units.hpp>
#include <ics/logging/logger.hpp>
#include <ics/mount/interlock.hpp>
#include <ics/v1/time_quality.pb.h>
#include <ics/v1/time_quality_service.grpc.pb.h>
#include <ics/v1/time_quality_service.pb.h>

namespace ics::mountd
{

Clock_watch::Clock_watch(const std::filesystem::path& socket)
    : context_(std::make_unique<grpc::ClientContext>()),
      reported_(false),
      ended_(false),
      watcher_([this, socket]
               {
                 watch(socket);
               })
{
}

Clock_watch::~Clock_watch()
{
  // A cancel before the call starts cancels it as it starts.
  context_->TryCancel();
  watcher_.join();
}

bool Clock_watch::wait_for_report(const Duration timeout)
{
  std::unique_lock lock(mutex_);
  const bool arrived = changed_.wait_for(lock, timeout,
                                         [this]
                                         {
                                           return reported_ || ended_;
                                         });
  bool ready = false;
  if (arrived)
  {
    ready = reported_;
  }
  return ready;
}

UtcTime Clock_watch::now()
{
  return logging::system_now();
}

bool Clock_watch::traceable(const v1::TimeQuality::ClockState state)
{
  bool trusted = false;
  if (state == v1::TimeQuality::CLOCK_STATE_LOCKED)
  {
    trusted = true;
  }
  else if (state == v1::TimeQuality::CLOCK_STATE_HOLDOVER)
  {
    trusted = true;
  }
  else
  {
    trusted = false;
  }
  return trusted;
}

std::optional<mount::ClockHealth> Clock_watch::health()
{
  const std::scoped_lock lock(mutex_);
  std::optional<mount::ClockHealth> out;
  if (reported_)
  {
    mount::ClockHealth sample{};
    sample.traceable = traceable(latest_.clock_state());
    sample.error_bound = Duration(latest_.error_bound_ns());
    sample.reported = utc_from_ns(latest_.time_utc_ns());
    out = sample;
  }
  return out;
}

v1::TimeQuality Clock_watch::report() const
{
  const std::scoped_lock lock(mutex_);
  return latest_;
}

void Clock_watch::watch(const std::filesystem::path& socket)
{
  const std::unique_ptr<v1::TimeQualityService::Stub> stub = v1::TimeQualityService::NewStub(
    grpc::CreateChannel("unix:" + socket.native(), grpc::InsecureChannelCredentials()));
  const std::unique_ptr<grpc::ClientReader<v1::WatchTimeQualityResponse>> reader =
    stub->WatchTimeQuality(context_.get(), v1::WatchTimeQualityRequest());
  v1::WatchTimeQualityResponse response;
  while (reader->Read(&response))
  {
    const std::scoped_lock lock(mutex_);
    latest_ = response.report();
    reported_ = true;
    changed_.notify_all();
  }
  // How the stream ended does not matter: health() keeps the latest report.
  static_cast<void>(reader->Finish());
  const std::scoped_lock lock(mutex_);
  static_cast<void>(ics::check(!ended_));
  ended_ = true;
  changed_.notify_all();
}

}  // namespace ics::mountd
