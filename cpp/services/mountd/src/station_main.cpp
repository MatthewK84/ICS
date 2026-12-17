// ics-station (ICS-041): the operator's commands to ics-mountd.

#include <cstddef>
#include <cstdio>
#include <span>

#include "ics/mountd/command_client.hpp"

int main(const int argc, char* argv[]) {
  return ics::mountd::run_station(std::span<const char* const>(argv, static_cast<std::size_t>(argc)), stdout);
}
