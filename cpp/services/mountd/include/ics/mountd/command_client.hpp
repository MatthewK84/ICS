#pragma once

#include <cstdio>
#include <span>
#include <string_view>

namespace ics::mountd {

// Where the example config puts the socket MountService listens on.
inline constexpr std::string_view kCommandSocket = "/run/ics-mountd/command";

// ics-station (ICS-041): one operator command to ics-mountd. It prints the
// response as one JSON line, with proto field names.
//
// Usage: ics-station COMMAND [SOCKET]
//
// COMMAND is status, track, stop or park. SOCKET defaults to kCommandSocket.
// Exits 0 when the command was accepted (status always, once ics-mountd
// answers); 1 when ics-mountd could not be reached or refused the command;
// and 2 for a bad argument.
[[nodiscard]] int run_station(std::span<const char* const> args, std::FILE* out);

}  // namespace ics::mountd
