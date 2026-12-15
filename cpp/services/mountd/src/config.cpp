#include "ics/mountd/config.hpp"

#include "ics/config/reader.hpp"
#include "ics/logging/logger.hpp"

namespace ics::mountd {

Config read_config(config::Reader& root) {
  Config config;
  // [log]
  if (auto log = root.table("log")) {
    config.log_level = logging::Level::kInfo; // TODO: parse
    config.service = log->text("service", "ics-mountd");
  }
  // Placeholder readers for the other tables; expand with the modules' schemas.
  // cue::read_cue_settings, tracker config, etc. will be called once the
  // full schema is wired.
  return config;
}

}  // namespace ics::mountd
