# ics-mountd (ICS-041): one station's mount, encoder, tracker and hand-off,
# and ics-station, the operator's commands. The service core is held to the
# JSF AV rules; the gRPC server and client are not, as ics-camd's are not.
# See cpp/README.md.
find_package(Threads REQUIRED)

add_library(ics_mountd STATIC
  src/clock_watch.cpp
  src/command_client.cpp
  src/command_server.cpp
  src/config.cpp
  src/pli_follower.cpp
  src/run.cpp
  src/station.cpp)
add_library(ics::mountd ALIAS ics_mountd)
target_include_directories(ics_mountd PUBLIC include)
target_link_libraries(ics_mountd
  PUBLIC
    ics::config
    ics::cue
    ics::encoder
    ics::frames
    ics::handoff
    ics::logging
    ics::mount
    ics::proto
    ics::proto_grpc
    ics::store
    ics::timing
    ics::tracker
    Threads::Threads)
ics_jsf_sources(
  src/clock_watch.cpp
  src/config.cpp
  src/pli_follower.cpp
  src/station.cpp)

add_executable(ics-mountd src/main.cpp)
target_link_libraries(ics-mountd PRIVATE ics::mountd)

add_executable(ics-station src/station_main.cpp)
target_link_libraries(ics-station PRIVATE ics::mountd)

ics_add_gtest(mountd_test
  SOURCES
    test/clock_watch_test.cpp
    test/command_test.cpp
    test/config_test.cpp
    test/pli_follower_test.cpp
    test/run_test.cpp
    test/station_test.cpp
    test/stations_test.cpp
  LIBRARIES ics::mountd ics::timingd)
target_include_directories(mountd_test PRIVATE
  ${PROJECT_SOURCE_DIR}/encoder/test
  ${PROJECT_SOURCE_DIR}/handoff/test
  ${PROJECT_SOURCE_DIR}/mount/test
  ${PROJECT_SOURCE_DIR}/services/timingd/test
  ${PROJECT_SOURCE_DIR}/timing/test
  ${PROJECT_SOURCE_DIR}/tracker/test
  test)
target_compile_definitions(mountd_test PRIVATE ICS_MOUNTD_EXAMPLE="${CMAKE_CURRENT_SOURCE_DIR}/ics-mountd.toml")

add_test(NAME ics-mountd_usage COMMAND ics-mountd --help)
set_tests_properties(ics-mountd_usage PROPERTIES PASS_REGULAR_EXPRESSION
                     "^usage: ics-mountd\nThe config file is /etc/ics/ics-mountd.toml.\n$")
add_test(NAME ics-station_usage COMMAND ics-station)
set_tests_properties(ics-station_usage PROPERTIES PASS_REGULAR_EXPRESSION
                     "^usage: ics-station COMMAND \\[SOCKET\\]\nCOMMAND is status, track, stop or park.\n$")
