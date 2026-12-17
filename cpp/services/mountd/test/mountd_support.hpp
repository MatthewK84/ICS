#pragma once

// Shared fixtures for the ics-mountd tests (ICS-041).

#include <chrono>
#include <csignal>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include <gtest/gtest.h>
#include <pthread.h>
#include <signal.h>

#include "ics/logging/logger.hpp"
#include "ics/mountd/config.h"
#include "ics/tracker/camera.h"

namespace ics::mountd::testing {

inline UtcTime fixed_clock() noexcept { return utc_from_ns(0); }

struct Logged {
  std::ostringstream out;
  logging::Logger logger = logging::Logger::to_stream("ics-mountd", logging::Level::kDebug, out, &fixed_clock);

  [[nodiscard]] bool has(const std::string& text) const { return out.str().find(text) != std::string::npos; }
};

class BlockedSigterm {
 public:
  BlockedSigterm() {
    sigemptyset(&sigterm_);
    sigaddset(&sigterm_, SIGTERM);
    ::pthread_sigmask(SIG_BLOCK, &sigterm_, &saved_);
  }
  ~BlockedSigterm() {
    const timespec now{};
    ::sigtimedwait(&sigterm_, nullptr, &now);
    ::pthread_sigmask(SIG_SETMASK, &saved_, nullptr);
  }
  BlockedSigterm(const BlockedSigterm&) = delete;
  BlockedSigterm& operator=(const BlockedSigterm&) = delete;
  BlockedSigterm(BlockedSigterm&&) = delete;
  BlockedSigterm& operator=(BlockedSigterm&&) = delete;

 private:
  sigset_t sigterm_{};
  sigset_t saved_{};
};

inline bool wait_for_file(const std::filesystem::path& path) {
  for (int i = 0; i < 500 && !std::filesystem::exists(path); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return std::filesystem::exists(path);
}

// A pointing model with a zero IA term, so the sky matches the encoders.
inline void write_model(const std::filesystem::path& path, const std::string& station) {
  std::ofstream out(path);
  out << "{\n"
      << "  \"format\": \"ics-pointing-model\",\n"
      << "  \"format_version\": 1,\n"
      << "  \"model_id\": \"test\",\n"
      << "  \"station_id\": \"" << station << "\",\n"
      << "  \"created_utc\": \"2026-10-16T00:00:00Z\",\n"
      << "  \"terms\": [{\"name\": \"IA\", \"value_rad\": 0.0, \"sigma_rad\": 0.0}]\n"
      << "}\n";
}

// The example config, with this station's files under dir.
inline Config example_in(const std::filesystem::path& dir) {
  const auto read = config::read_file(ICS_MOUNTD_EXAMPLE, &read_config);
  EXPECT_TRUE(read.has_value()) << (read ? "" : config::format_errors(ICS_MOUNTD_EXAMPLE, read.error()));
  Config config = *read;
  config.mountd.command_socket = dir / "command";
  config.mountd.time_socket = dir / "time-quality";
  config.mountd.pli_folder = dir / "pli";
  std::filesystem::create_directories(config.mountd.pli_folder);
  config.encoder.tagger_address = "127.0.0.1";
  config.encoder.tagger_port = 0;
  config.encoder.pointing_model_file = dir / "model.json";
  write_model(config.encoder.pointing_model_file, config.mountd.station_id);
  return config;
}

// A camera that never has a frame. next() waits, so the camera thread can be stopped.
class Quiet_camera final : public tracker::Tracking_camera {
 public:
  [[nodiscard]] Status start(const tracker::Camera_settings& /*settings*/) override { return {}; }
  [[nodiscard]] Result<tracker::Frame> next(const Duration timeout) override {
    std::this_thread::sleep_for(timeout);
    return fail(Error::kEmpty);
  }
  [[nodiscard]] Status release(const tracker::Frame& /*frame*/) override { return {}; }
  [[nodiscard]] Status stop() override { return {}; }
};

}  // namespace ics::mountd::testing
