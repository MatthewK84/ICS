#pragma once

#include <chrono>
#include <filesystem>
#include <memory>

#include "ics/common/error.hpp"
#include "ics/logging/logger.hpp"
#include "ics/mountd/config.h"
#include "ics/mountd/station.h"

namespace grpc {
class Server;
}  // namespace grpc

namespace ics::mountd {

class CommandService;

// Serves MountService (ics/v1/mount_service.proto) over gRPC on the config's
// command socket (ICS-041). status, track, stop and park call the station.
// The station must outlive the server.
class CommandServer {
  struct Key {
    explicit Key() = default;
  };

 public:
  // How long stopping waits for a command to finish.
  static constexpr std::chrono::seconds kShutdownGrace{5};

  // Listens at the config's command socket, removing a file left there first.
  // kInvalidArgument for a path too long for a socket address; kUnavailable
  // when the socket cannot be made.
  [[nodiscard]] static Result<std::unique_ptr<CommandServer>> open(Station& station, const Config& config,
                                                                   const logging::Logger& logger);

  CommandServer(Key key, std::filesystem::path socket, std::unique_ptr<CommandService> service,
                std::unique_ptr<grpc::Server> server);
  ~CommandServer();
  CommandServer(const CommandServer&) = delete;
  CommandServer& operator=(const CommandServer&) = delete;
  CommandServer(CommandServer&&) = delete;
  CommandServer& operator=(CommandServer&&) = delete;

 private:
  std::filesystem::path socket_;
  std::unique_ptr<CommandService> service_;
  std::unique_ptr<grpc::Server> server_;
};

}  // namespace ics::mountd
