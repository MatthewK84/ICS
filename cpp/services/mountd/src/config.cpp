// config.cpp: the [mountd] and [mount] tables, and the module tables ics-mountd reuses (ICS-041).
// JSF deviation D-6: ics::config, ics::Duration and the mount types come from .hpp headers.
#include <ics/mountd/config.h>

#include <chrono>
#include <cstddef>

#include <ics/common/units.hpp>
#include <ics/common/universal_types.h>
#include <ics/config/logging_config.hpp>
#include <ics/config/reader.hpp>
#include <ics/cue/config.h>
#include <ics/cue/extrapolator.h>
#include <ics/mount/pwi4_status.hpp>
#include <ics/encoder/config.hpp>
#include <ics/handoff/config.h>
#include <ics/mount/interlock.hpp>
#include <ics/mount/keep_out.hpp>
#include <ics/mount/limits.hpp>
#include <ics/mount/pwi4_client.hpp>
#include <ics/mount/rate_loop.hpp>
#include <ics/mount/sun.hpp>
#include <ics/tracker/config.h>

namespace
{

using ics::float64;
using ics::int64;
using ics::uint16;
using ics::uint32;

constexpr int64 min_port = 1;
constexpr int64 max_port = 65535;
constexpr int64 min_attempts = 1;
constexpr int64 max_attempts = 10;
constexpr int64 min_failures = 1;
constexpr int64 max_failures = 100;
constexpr float64 min_rate_hz = 20.0;
constexpr float64 max_rate_hz = 50.0;
constexpr float64 min_angle_rad = -7.0;
constexpr float64 max_angle_rad = 7.0;
constexpr float64 min_axis_rate = 0.001;
constexpr float64 max_axis_rate = 3.0;
constexpr float64 min_pressure = 0.0;
constexpr float64 max_pressure = 2000.0;
constexpr float64 min_temperature = -80.0;
constexpr float64 max_temperature = 60.0;
constexpr ics::Duration min_positive = std::chrono::milliseconds(1);
constexpr ics::Duration max_stale = std::chrono::seconds(5);
constexpr ics::Duration max_timeout = std::chrono::seconds(1);
constexpr ics::Duration max_backoff = std::chrono::seconds(1);
constexpr ics::Duration min_lookahead = std::chrono::milliseconds(100);
constexpr ics::Duration max_lookahead = std::chrono::seconds(10);
constexpr ics::Duration max_bound = std::chrono::seconds(10);
constexpr ics::Duration min_report_age = std::chrono::seconds(1);
constexpr ics::Duration max_report_age = std::chrono::seconds(120);
constexpr ics::Duration min_refresh = std::chrono::milliseconds(100);
constexpr ics::Duration max_refresh = std::chrono::seconds(60);
constexpr ics::Duration max_delta_t = std::chrono::seconds(120);
constexpr ics::Duration max_time_wait = std::chrono::seconds(10);
constexpr float64 min_cone_rad = 0.0;
constexpr float64 max_cone_rad = 1.0;
constexpr float64 min_escape_rate = 0.001;
constexpr float64 max_escape_rate = 1.0;

// One axis's limits.
ics::mount::AxisLimits read_axis(ics::config::Reader& mount,
                                  const char* const min_key,
                                  const char* const max_key,
                                  const char* const rate_key)
{
  ics::mount::AxisLimits axis{};
  const ics::Radians lowest(min_angle_rad);
  const ics::Radians highest(max_angle_rad);
  axis.min = mount.radians(min_key, lowest, highest);
  axis.max = mount.radians(max_key, lowest, highest);
  axis.max_rate_rad_per_s = mount.number(rate_key, min_axis_rate, max_axis_rate);
  return axis;
}

// Both axes, and how far ahead a rate is projected.
ics::mount::MountLimits read_limits(ics::config::Reader& mount)
{
  ics::mount::MountLimits limits{};
  limits.axes[static_cast<std::size_t>(ics::mount::Axis::kAzimuth)] =
    read_axis(mount, "azimuth_min_rad", "azimuth_max_rad", "azimuth_max_rate_rad_s");
  limits.axes[static_cast<std::size_t>(ics::mount::Axis::kAltitude)] =
    read_axis(mount, "elevation_min_rad", "elevation_max_rad", "elevation_max_rate_rad_s");
  limits.lookahead = mount.duration("lookahead_ns", min_lookahead, max_lookahead);
  return limits;
}

// The rate loop.
ics::mount::LoopSettings read_loop(ics::config::Reader& mount)
{
  ics::mount::LoopSettings loop{};
  loop.rate_hz = mount.number("rate_hz", min_rate_hz, max_rate_hz);
  loop.stale_after = mount.duration("stale_after_ns", min_positive, max_stale);
  loop.max_failed_periods = static_cast<uint32>(mount.integer("max_failed_periods", min_failures, max_failures));
  return loop;
}

// PWI4's port, its timeout and the axis limits.
ics::mount::Pwi4Settings read_pwi4(ics::config::Reader& mount)
{
  ics::mount::Pwi4Settings settings{};
  settings.port = static_cast<uint16>(mount.integer("pwi4_port", min_port, max_port));
  settings.timeout = std::chrono::duration_cast<std::chrono::milliseconds>(
    mount.duration("timeout_ns", min_positive, max_timeout));
  settings.retry.attempts = static_cast<uint32>(mount.integer("attempts", min_attempts, max_attempts));
  settings.retry.first_backoff = std::chrono::duration_cast<std::chrono::milliseconds>(
    mount.duration("backoff_ns", ics::Duration::zero(), max_backoff));
  settings.limits = read_limits(mount);
  return settings;
}

// The park position. It must sit outside the guard zone all year; the interlock checks.
void read_park(ics::config::Reader& mount, ics::mount::InterlockSettings& settings)
{
  const ics::Radians lowest(min_angle_rad);
  const ics::Radians highest(max_angle_rad);
  settings.park.altitude = mount.radians("park_altitude_rad", lowest, highest);
  settings.park.azimuth = mount.radians("park_azimuth_rad", lowest, highest);
}

// The sun keep-out cone and the escape.
void read_keep_out(ics::config::Reader& mount, ics::mount::KeepOut& keep_out)
{
  const ics::Radians none(min_cone_rad);
  const ics::Radians wide(max_cone_rad);
  keep_out.cone = mount.radians("sun_cone_rad", none, wide);
  keep_out.margin = mount.radians("sun_margin_rad", none, wide);
  keep_out.escape_rate_rad_per_s = mount.number("escape_rate_rad_s", min_escape_rate, max_escape_rate);
  keep_out.escape_clearance = mount.radians("escape_clearance_rad", none, wide);
}

// The clock and ephemeris bounds, and the weather the sun position uses.
void read_clock_bounds(ics::config::Reader& mount, ics::mount::InterlockSettings& settings)
{
  const ics::Radians narrow(min_escape_rate);
  const ics::Radians wide(max_cone_rad);
  settings.max_error_bound = mount.duration("max_error_bound_ns", min_positive, max_bound);
  settings.max_report_age = mount.duration("max_report_age_ns", min_report_age, max_report_age);
  settings.max_disagreement = mount.radians("max_disagreement_rad", narrow, wide);
  settings.sun_refresh = mount.duration("sun_refresh_ns", min_refresh, max_refresh);
  settings.sun.delta_t = mount.duration("delta_t_ns", ics::Duration::zero(), max_delta_t);
  settings.sun.pressure_mbar = mount.number("pressure_mbar", min_pressure, max_pressure);
  settings.sun.temperature_c = mount.number("temperature_c", min_temperature, max_temperature);
}

// The sun interlock.
ics::mount::InterlockSettings read_interlock(ics::config::Reader& mount)
{
  ics::mount::InterlockSettings settings{};
  read_park(mount, settings);
  read_keep_out(mount, settings.keep_out);
  read_clock_bounds(mount, settings);
  return settings;
}

// The [mountd] table.
ics::mountd::Mountd_settings read_mountd(ics::config::Reader& mountd)
{
  ics::mountd::Mountd_settings settings{};
  settings.station_id = mountd.text("station_id");
  settings.command_socket = mountd.text("command_socket");
  settings.time_socket = mountd.text("time_socket");
  settings.pli_folder = mountd.text("pli_folder");
  settings.time_wait = mountd.duration("time_wait_ns", ics::Duration::zero(), max_time_wait);
  return settings;
}

}  // namespace

namespace ics::mountd
{

Config read_config(config::Reader& root)
{
  Config config{};
  const config::LoggingConfig logging = config::read_logging(root);
  config.log_level = logging.level;
  config.service = logging.service;
  config::Reader mountd = root.section("mountd");
  config.mountd = read_mountd(mountd);
  config::Reader mount = root.section("mount");
  config.mount.pwi4 = read_pwi4(mount);
  config.mount.loop = read_loop(mount);
  config.mount.interlock = read_interlock(mount);
  config::Reader encoder = root.section("encoder");
  config.encoder = encoder::read_encoder_settings(encoder);
  config::Reader cue = root.section("cue");
  const cue::Cue_settings cue_settings = cue::read_cue_settings(cue);
  config::Reader handoff = root.section("handoff");
  config.handoff = handoff::read_handoff_settings(handoff, cue_settings);
  config::Reader tracker = root.section("tracker");
  config.tracker = tracker::read_tracker_settings(tracker);
  return config;
}

}  // namespace ics::mountd
