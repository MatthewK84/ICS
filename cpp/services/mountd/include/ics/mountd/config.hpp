#pragma once

#include "ics/config/reader.hpp"
#include "ics/cue/extrapolator.h"
#include "ics/encoder/config.hpp"
#include "ics/handoff/config.h"
#include "ics/mount/rate_loop.hpp"
#include "ics/tracker/config.h"

namespace ics::mountd {

// Combined settings for one station's ics-mountd.
struct Config {
  // From [log].
  logging::Level log_level = logging::Level::kInfo;
  std::string service = "ics-mountd";

  // Mount / rate loop / interlock.
  mount::LoopSettings loop;
  // PWI4 endpoint, limits, etc. (expanded as needed).
  std::string pwi4_host = "127.0.0.1";
  std::uint16_t pwi4_port = 8220;

  // Encoder datagram receiver.
  encoder::EncoderSettings encoder;

  // Cue extrapolator.
  cue::Cue_settings cue;

  // Tracker / handoff.
  tracker::Tracker_settings tracker;
  // handoff::Handoff_settings handoff; // TODO

  // Station identity.
  std::string station_id = "station-1";
};

// Reads the full ics-mountd config. Returns placeholders on error; call finish() or use config::read.
[[nodiscard]] Config read_config(config::Reader& root);

}  // namespace ics::mountd
