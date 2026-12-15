#include "ics/mountd/config.hpp"

#include "ics/config/logging_config.hpp"
#include "ics/config/reader.hpp"
#include "ics/logging/logger.hpp"

namespace ics::mountd {

Config read_config(config::Reader& root) {
  Config config;
  // [log] via the shared helper used by every service.
  const auto logging = config::read_logging(root);
  config.log_level = logging.level;
  config.service = logging.service;

  // Placeholder for the remaining tables. The modules' own readers
  // (cue::read_cue_settings, etc.) will be called once the full schema is wired.
  return config;
}

}  // namespace ics::mountd
