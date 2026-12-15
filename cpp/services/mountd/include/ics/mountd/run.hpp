#pragma once

#include <filesystem>
#include <span>
#include <string_view>

#include "ics/logging/logger.hpp"
#include "ics/mountd/config.hpp"

namespace ics::mountd {

// Exit statuses of ics-mountd (ICS-041).
inline constexpr int kExitStopped = 0;      // Stopped by SIGINT or SIGTERM.
inline constexpr int kExitUnavailable = 1;  // A socket, mount link or camera could not be opened.
inline constexpr int kExitUsage = 2;        // A bad command line or config file.

// The config file ics-mountd reads. Fixed so the service only ever opens this one file.
inline constexpr std::string_view kConfigPath = "/etc/ics/ics-mountd.toml";

// Runs the service as configured until SIGINT or SIGTERM.
// Blocks both signals in the calling thread.
[[nodiscard]] int serve(const Config& config, const logging::Logger& logger);

// ics-mountd: reads the config file at path (kConfigPath from main), then serves.
// A bad config is reported on stderr, naming each bad field.
[[nodiscard]] int run(std::span<const char* const> args, const std::filesystem::path& path);

}  // namespace ics::mountd
