# ics-mountd (ICS-041): packages mount control, encoder tracking, cue,
# closed-loop tracker and hand-off into one service per station.
# See cpp/README.md and the issue for the full wiring plan.

add_library(ics_mountd STATIC
  src/config.cpp
  src/run.cpp)
add_library(ics::mountd ALIAS ics_mountd)
target_include_directories(ics_mountd PUBLIC include)
target_link_libraries(ics_mountd PUBLIC
  ics::config
  ics::logging
  ics::mount
  ics::encoder
  ics::cue
  ics::tracker
  ics::handoff
  ics::timing)

add_executable(ics-mountd src/main.cpp)
target_link_libraries(ics-mountd PRIVATE ics::mountd)

# Basic usage test.
add_test(NAME ics-mountd_usage COMMAND ics-mountd --help)
set_tests_properties(ics-mountd_usage PROPERTIES PASS_REGULAR_EXPRESSION
                     "^usage: ics-mountd\nThe config file is /etc/ics/ics-mountd.toml.\n$")
