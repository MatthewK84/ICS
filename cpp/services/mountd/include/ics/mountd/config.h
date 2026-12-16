// config.h: the station config ics-mountd reads (ICS-041). It reuses the
// encoder, cue, handoff and tracker tables and adds the mount's limits and
// the [mountd] table: the command socket, ics-timingd's socket and ics-plid's
// segment folder.
#ifndef ICS_MOUNTD_CONFIG_H
#define ICS_MOUNTD_CONFIG_H

// JSF deviation D-6: logging, config, mount, encoder and Duration come from .hpp headers.
#include <filesystem>
#include <string>

#include <ics/common/units.hpp>
#include <ics/common/universal_types.h>
#include <ics/config/reader.hpp>
#include <ics/encoder/config.hpp>
#include <ics/handoff/config.h>
#include <ics/logging/json_line.hpp>
#include <ics/mount/interlock.hpp>
#include <ics/mount/pwi4_client.hpp>
#include <ics/mount/rate_loop.hpp>
#include <ics/tracker/config.h>

namespace ics::mountd
{

// The [mountd] table: where this station's process listens and what it follows.
struct Mountd_settings
{
  // The station, as named in the range configuration.
  std::string station_id;
  // MountService's Unix-domain socket.
  std::filesystem::path command_socket;
  // ics-timingd's time-quality socket.
  std::filesystem::path time_socket;
  // The folder where ics-plid writes its segment files.
  std::filesystem::path pli_folder;
  // How long the service waits for ics-timingd's first report.
  Duration time_wait;
};

// The [mount] table: the PWI4 client, the rate loop and the sun interlock.
struct Mount_settings
{
  // Where PWI4 listens, and the axis limits.
  mount::Pwi4Settings pwi4;
  // The rate loop's period and its stale-demand limit.
  mount::LoopSettings loop;
  // The sun keep-out, the park position and the clock bounds.
  mount::InterlockSettings interlock;
};

// One station's ics-mountd config.
struct Config
{
  // From [log].
  logging::Level log_level;
  // The service field of each log line.
  std::string service;
  // From [mountd].
  Mountd_settings mountd;
  // From [mount].
  Mount_settings mount;
  // From [encoder].
  encoder::EncoderSettings encoder;
  // From [cue] and [handoff].
  handoff::Handoff_settings handoff;
  // From [tracker].
  tracker::Tracker_config tracker;
};

// The whole file. Like every config::Reader schema, it records each missing or
// invalid setting and returns placeholders; use the config only once
// config::Reader::finish() finds no errors, as config::read does.
[[nodiscard]] Config read_config(config::Reader& root);

}  // namespace ics::mountd

#endif  // ICS_MOUNTD_CONFIG_H
