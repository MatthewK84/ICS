#include "ics/mountd/command_client.hpp"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <google/protobuf/util/json_util.h>
#include <grpcpp/grpcpp.h>

#include "ics/mountd/run.hpp"
#include "ics/v1/mount_service.grpc.pb.h"

namespace ics::mountd {
namespace {

constexpr std::size_t kCommandAt = 1;
constexpr std::size_t kSocketAt = 2;
constexpr std::size_t kMinArguments = 2;
constexpr std::size_t kMaxArguments = 3;
constexpr std::chrono::seconds kDeadline{10};

struct Command {
  std::string_view name;
  std::filesystem::path socket;
};

[[nodiscard]] std::optional<Command> command_of(const std::span<const char* const> args) {
  if (args.size() < kMinArguments || args.size() > kMaxArguments) {
    return std::nullopt;
  }
  const std::string_view name = args[kCommandAt];
  const bool known = name == "status" || name == "track" || name == "stop" || name == "park";
  if (!known) {
    return std::nullopt;
  }
  return Command{.name = name, .socket = args.size() > kSocketAt ? args[kSocketAt] : kCommandSocket};
}

[[nodiscard]] std::string json_of(const google::protobuf::Message& message) {
  google::protobuf::util::JsonPrintOptions options;
  options.preserve_proto_field_names = true;
  options.always_print_fields_with_no_presence = true;
  std::string out;
  static_cast<void>(google::protobuf::util::MessageToJsonString(message, &out, options));
  return out;
}

[[nodiscard]] std::unique_ptr<v1::MountService::Stub> stub_for(const std::filesystem::path& socket) {
  return v1::MountService::NewStub(grpc::CreateChannel("unix:" + socket.native(), grpc::InsecureChannelCredentials()));
}

void set_deadline(grpc::ClientContext& context) {
  context.set_deadline(std::chrono::system_clock::now() + kDeadline);
}

[[nodiscard]] int write_line(const google::protobuf::Message& message, const bool accepted, std::FILE* out) {
  std::fprintf(out, "%s\n", json_of(message).c_str());
  return accepted ? kExitStopped : kExitUnavailable;
}

[[nodiscard]] int call_status(v1::MountService::Stub& stub, std::FILE* out) {
  grpc::ClientContext context;
  set_deadline(context);
  v1::StatusResponse response;
  const grpc::Status status = stub.Status(&context, v1::StatusRequest(), &response);
  if (!status.ok()) {
    std::fprintf(stderr, "ics-station: %s\n", status.error_message().c_str());
    return kExitUnavailable;
  }
  return write_line(response, true, out);
}

[[nodiscard]] int call_track(v1::MountService::Stub& stub, std::FILE* out) {
  grpc::ClientContext context;
  set_deadline(context);
  v1::TrackResponse response;
  const grpc::Status status = stub.Track(&context, v1::TrackRequest(), &response);
  if (!status.ok()) {
    std::fprintf(stderr, "ics-station: %s\n", status.error_message().c_str());
    return kExitUnavailable;
  }
  return write_line(response, response.accepted(), out);
}

[[nodiscard]] int call_stop(v1::MountService::Stub& stub, std::FILE* out) {
  grpc::ClientContext context;
  set_deadline(context);
  v1::StopResponse response;
  const grpc::Status status = stub.Stop(&context, v1::StopRequest(), &response);
  if (!status.ok()) {
    std::fprintf(stderr, "ics-station: %s\n", status.error_message().c_str());
    return kExitUnavailable;
  }
  return write_line(response, response.accepted(), out);
}

[[nodiscard]] int call_park(v1::MountService::Stub& stub, std::FILE* out) {
  grpc::ClientContext context;
  set_deadline(context);
  v1::ParkResponse response;
  const grpc::Status status = stub.Park(&context, v1::ParkRequest(), &response);
  if (!status.ok()) {
    std::fprintf(stderr, "ics-station: %s\n", status.error_message().c_str());
    return kExitUnavailable;
  }
  return write_line(response, response.accepted(), out);
}

[[nodiscard]] int dispatch(const Command& command, std::FILE* out) {
  const std::unique_ptr<v1::MountService::Stub> stub = stub_for(command.socket);
  int status = kExitUsage;
  if (command.name == "status") {
    status = call_status(*stub, out);
  } else if (command.name == "track") {
    status = call_track(*stub, out);
  } else if (command.name == "stop") {
    status = call_stop(*stub, out);
  } else if (command.name == "park") {
    status = call_park(*stub, out);
  } else {
    status = kExitUsage;
  }
  return status;
}

}  // namespace

int run_station(const std::span<const char* const> args, std::FILE* out) {
  const std::optional<Command> command = command_of(args);
  if (!command) {
    std::fputs("usage: ics-station COMMAND [SOCKET]\nCOMMAND is status, track, stop or park.\n", stderr);
    return kExitUsage;
  }
  return dispatch(*command, out);
}

}  // namespace ics::mountd
