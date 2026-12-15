#include "ics/mountd/run.hpp"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <iostream>

#include "ics/config/reader.hpp"
#include "ics/logging/logger.hpp"
#include "ics/mountd/config.hpp"

namespace ics::mountd {

namespace {

std::atomic<bool> g_stop{false};

void on_signal(int) { g_stop.store(true); }

}  // namespace

int serve(const Config& config, const logging::Logger& logger) {
  logger.info("started", {{"station", config.station_id}});

  // Signal handling.
  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);

  // TODO: construct Pwi4Client, SunInterlock, RateLoop, DatagramReceiver,
  // Cue_extrapolator, Tracker / Handoff scheduler, camera, and the adapter
  // sources (Axis_source, Cue_source, RateSource). Then run the rate loop
  // until g_stop, feeding encoder batches, PLI records and camera frames.

  logger.info("stopped", {});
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
