#include "ics/mountd/run.hpp"

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>

#include <poll.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include "ics/common/check.hpp"
#include "ics/common/error.hpp"
#include "ics/config/reader.hpp"
#include "ics/mountd/clock_watch.h"
#include "ics/mountd/command_server.hpp"
#include "ics/mountd/station.h"
#include "ics/timing/unix_socket.hpp"
#include "ics/tracker/aravis_camera.h"

namespace ics::mountd {
namespace {

[[nodiscard]] timing::Fd stop_signals() noexcept {
  sigset_t signals{};
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  sigaddset(&signals, SIGTERM);
  static_cast<void>(ics::check(::pthread_sigmask(SIG_BLOCK, &signals, nullptr) == 0));
  return timing::Fd(::signalfd(-1, &signals, SFD_CLOEXEC));
}

[[nodiscard]] std::int64_t wait_for_stop(const int stop) noexcept {
  pollfd ready{stop, POLLIN, 0};
  static_cast<void>(ics::check(::poll(&ready, 1, -1) == 1));
  signalfd_siginfo info{};
  static_cast<void>(ics::check(::read(stop, &info, sizeof(info)) == static_cast<ssize_t>(sizeof(info))));
  return info.ssi_signo;
}

[[nodiscard]] int open_failed(const logging::Logger& logger, const Error error) {
  logger.error("start_failed", {{"error", to_string(error)}});
  return kExitUnavailable;
}

}  // namespace

int serve(const Config& config, const logging::Logger& logger) {
  const timing::Fd stop = stop_signals();
  if (!stop.valid()) {
    logger.error("start_failed", {{"error", "no descriptor for SIGINT and SIGTERM"}});
    return kExitUnavailable;
  }
  Clock_watch clock(config.mountd.time_socket);
  if (!clock.wait_for_report(config.mountd.time_wait)) {
    logger.warn("no_time_quality", {{"time_socket", config.mountd.time_socket.native()}});
  }
  Result<std::unique_ptr<tracker::Aravis_camera>> camera =
      tracker::Aravis_camera::open(config.tracker.camera_id, config.tracker.fake_camera);
  if (!camera) {
    return open_failed(logger, camera.error());
  }
  Station::Parts parts{.config = config, .clock = clock, .camera = **camera, .logger = logger};
  Result<std::unique_ptr<Station>> station = Station::open(std::move(parts));
  if (!station) {
    return open_failed(logger, station.error());
  }
  Result<std::unique_ptr<CommandServer>> server = CommandServer::open(**station, config, logger);
  if (!server) {
    return open_failed(logger, server.error());
  }
  logger.info("started", {{"station", config.mountd.station_id},
                          {"command_socket", config.mountd.command_socket.native()}});
  const std::int64_t signal = wait_for_stop(stop.get());
  server->reset();
  logger.info("stopped", {{"signal", signal}});
  return kExitStopped;
}

int run(const std::span<const char* const> args, const std::filesystem::path& path) {
  if (args.size() != 1) {
    std::fputs("usage: ics-mountd\nThe config file is /etc/ics/ics-mountd.toml.\n", stderr);
    return kExitUsage;
  }
  const auto config = config::read_file(path, &read_config);
  if (!config) {
    std::fputs(config::format_errors(path.string(), config.error()).c_str(), stderr);
    return kExitUsage;
  }
  const logging::Logger logger = logging::Logger::to_stderr(config->service, config->log_level);
  return serve(*config, logger);
}

}  // namespace ics::mountd
