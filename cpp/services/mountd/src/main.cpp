// ics-mountd (ICS-041): packages mount control, encoder, cue, tracker and hand-off
// into one service per station. See cpp/README.md and docs/build-plan.md.

#include <cstddef>
#include <span>

#include "ics/mountd/run.hpp"

namespace mountd = ics::mountd;

int main(const int argc, char* argv[]) {
  return mountd::run(std::span<const char* const>(argv, static_cast<std::size_t>(argc)), mountd::kConfigPath);
}
