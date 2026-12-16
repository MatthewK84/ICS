// ics-mountd (ICS-041): one station's mount, encoder, tracker and hand-off.
// See cpp/README.md.

#include <cstddef>
#include <span>

#include "ics/mountd/run.hpp"

int main(const int argc, char* argv[]) {
  return ics::mountd::run(std::span<const char* const>(argv, static_cast<std::size_t>(argc)), ics::mountd::kConfigPath);
}
