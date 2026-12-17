#include "ics/mountd/command_server.hpp"

#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>

#include <grpcpp/grpcpp.h>

#include "ics/common/check.hpp"
#include "ics/common/error.hpp"
#include "ics/timing/unix_socket.hpp"
#include "ics/v1/mount_service.grpc.pb.h"

namespace ics::mountd {
namespace {

constexpr int kMaxThreads = 4;
// A status request has no fields. The command requests have none either.
constexpr int kMaxRequestBytes = 64;

void set_refusal(v1::TrackResponse& response, const Status& status) {
  response.set_accepted(status.has_value());
  if (!status) {
    response.set_error(std::string(to_string(status.error())));
  }
}

void set_refusal(v1::StopResponse& response, const Status& status) {
  response.set_accepted(status.has_value());
  if (!status) {
    response.set_error(std::string(to_string(status.error())));
  }
}

void set_refusal(v1::ParkResponse& response, const Status& status) {
  response.set_accepted(status.has_value());
  if (!status) {
    response.set_error(std::string(to_string(status.error())));
  }
}

void fill_status(const Station_status& status, v1::StatusResponse& response) {
  response.set_station_id(status.station_id);
  response.set_mode(mode_name(status.mode));
  response.set_tracker_mode(tracker_name(status.tracker_mode));
  response.set_slewing(status.slewing);
  response.set_interlock_ready(status.interlock_ready);
  response.set_interlock_active(status.interlock_active);
  response.set_sun_fault(sun_fault_name(status.sun_fault));
  response.set_loop_fault(loop_fault_name(status.loop_fault));
  response.set_frames(status.frames);
  response.set_detections(status.detections);
  response.set_given_reports(status.reports);
}

}  // namespace

// MountService's handler, called on gRPC's threads.
class CommandService final : public v1::MountService::Service {
 public:
  CommandService(Station& station, const logging::Logger& logger) noexcept : station_(station), logger_(logger) {}

  grpc::Status Status(grpc::ServerContext* context, const v1::StatusRequest* request,
                      v1::StatusResponse* response) override;
  grpc::Status Track(grpc::ServerContext* context, const v1::TrackRequest* request,
                     v1::TrackResponse* response) override;
  grpc::Status Stop(grpc::ServerContext* context, const v1::StopRequest* request,
                    v1::StopResponse* response) override;
  grpc::Status Park(grpc::ServerContext* context, const v1::ParkRequest* request,
                    v1::ParkResponse* response) override;

 private:
  Station& station_;
  const logging::Logger& logger_;
  // track, stop and park are not safe to run together.
  std::mutex commands_;
};

grpc::Status CommandService::Status(grpc::ServerContext* /*context*/, const v1::StatusRequest* /*request*/,
                                    v1::StatusResponse* response) {
  fill_status(station_.status(), *response);
  return grpc::Status::OK;
}

grpc::Status CommandService::Track(grpc::ServerContext* /*context*/, const v1::TrackRequest* /*request*/,
                                   v1::TrackResponse* response) {
  const std::scoped_lock lock(commands_);
  const ics::Status tracked = station_.track();
  set_refusal(*response, tracked);
  logger_.info("track", {{"accepted", tracked.has_value()}});
  return grpc::Status::OK;
}

grpc::Status CommandService::Stop(grpc::ServerContext* /*context*/, const v1::StopRequest* /*request*/,
                                  v1::StopResponse* response) {
  const std::scoped_lock lock(commands_);
  const ics::Status stopped = station_.stop_mount();
  set_refusal(*response, stopped);
  logger_.info("stop", {{"accepted", stopped.has_value()}});
  return grpc::Status::OK;
}

grpc::Status CommandService::Park(grpc::ServerContext* /*context*/, const v1::ParkRequest* /*request*/,
                                  v1::ParkResponse* response) {
  const std::scoped_lock lock(commands_);
  const ics::Status parked = station_.park();
  set_refusal(*response, parked);
  logger_.info("park", {{"accepted", parked.has_value()}});
  return grpc::Status::OK;
}

CommandServer::CommandServer(Key /*key*/, std::filesystem::path socket, std::unique_ptr<CommandService> service,
                             std::unique_ptr<grpc::Server> server)
    : socket_(std::move(socket)), service_(std::move(service)), server_(std::move(server)) {
  static_cast<void>(ics::check(server_ != nullptr));
}

Result<std::unique_ptr<CommandServer>> CommandServer::open(Station& station, const Config& config,
                                                           const logging::Logger& logger) {
  if (!timing::unix_address(config.mountd.command_socket)) {
    return fail(Error::kInvalidArgument);
  }
  std::error_code ignored;
  static_cast<void>(std::filesystem::remove(config.mountd.command_socket, ignored));
  auto service = std::make_unique<CommandService>(station, logger);
  grpc::ResourceQuota quota("ics-mountd-commands");
  quota.SetMaxThreads(kMaxThreads);
  grpc::ServerBuilder builder;
  builder.AddListeningPort("unix:" + config.mountd.command_socket.native(), grpc::InsecureServerCredentials());
  builder.RegisterService(service.get());
  builder.SetMaxReceiveMessageSize(kMaxRequestBytes);
  builder.SetResourceQuota(quota);
  std::unique_ptr<grpc::Server> server = builder.BuildAndStart();
  if (server == nullptr) {
    return fail(Error::kUnavailable);
  }
  return std::make_unique<CommandServer>(Key{}, config.mountd.command_socket, std::move(service), std::move(server));
}

CommandServer::~CommandServer() {
  server_->Shutdown(std::chrono::system_clock::now() + kShutdownGrace);
  server_->Wait();
  std::error_code ignored;
  static_cast<void>(std::filesystem::remove(socket_, ignored));
}

}  // namespace ics::mountd
