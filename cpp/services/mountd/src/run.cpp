#include "ics/mountd/run.hpp"

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <poll.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include "ics/common/check.hpp"
#include "ics/config/reader.hpp"
#include "ics/logging/logger.hpp"
#include "ics/mountd/config.hpp"
#include "ics/timing/unix_socket.hpp"

namespace ics::mountd {
namespace {

// Blocks SIGINT and SIGTERM, and returns a descriptor that becomes readable
// when either arrives; invalid if none can be made.
[[nodiscard]] timing::Fd stop_signals() noexcept {
  sigset_t signals{};
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  sigaddset(&signals, SIGTERM);
  static_cast<void>(ics::check(::pthread_sigmask(SIG_BLOCK, &signals, nullptr) == 0));
  return timing::Fd(::signalfd(-1, &signals, SFD_CLOEXEC | SFD_NONBLOCK));
}

// The signal that made stop readable.
[[nodiscard]] std::int64_t stop_signal(const int stop) noexcept {
  signalfd_siginfo info{};
  static_cast<void>(ics::check(::read(stop, &info, sizeof(info)) == static_cast<ssize_t>(sizeof(info))));
  return info.ssi_signo;
}

}  // namespace

int serve(const Config& config, const logging::Logger& logger) {
  const timing::Fd stop = stop_signals();
  if (!stop.valid()) {
    logger.error("start_failed", {{"error", "no descriptor for SIGINT and SIGTERM"}});
    return kExitUnavailable;
  }

  logger.info("started", {{"station", config.station_id}});

  // TODO: construct Pwi4Client, SunInterlock, RateLoop, DatagramReceiver,
  // Cue_extrapolator, Tracker / Handoff scheduler, camera, and the adapter
  // sources (Axis_source, Cue_source, RateSource). Then run the rate loop
  // until the stop descriptor becomes readable, feeding encoder batches,
  // PLI records and camera frames.

  // Placeholder wait so the scaffold can be signalled to exit.
  pollfd ready{stop.get(), POLLIN, 0};
  static_cast<void>(::poll(&ready, 1, -1));

  logger.info("stopped", {{"signal", stop_signal(stop.get())}});
  return kExitStopped;
}

int run(std::span<const char* const> args, const std::filesystem::path& path) {
  if (args.size() != 1) {
    std::fputs("usage: ics-mountd\nThe config file is /etc/ics/ics-mountd.toml.\n", stderr);
    return kExitUsage;
  }

  auto logger = logging::Logger::to_stderr("ics-mountd", logging::Level::kInfo);
  auto config_result = config::read_file(path, &read_config);
  if (!config_result) {
    std::fputs(config::format_errors(path.string(), config_result.error()).c_str(), stderr);
    return kExitUsage;
  }

  return serve(*config_result, logger);
}

}  // namespace ics::mountd
