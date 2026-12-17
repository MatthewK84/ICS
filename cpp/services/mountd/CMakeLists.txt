# ics-mountd (ICS-041): one station's mount, encoder, tracker and hand-off,
# and ics-station, the operator's commands. The service core is held to the
# JSF AV rules; the gRPC server and client are not, as ics-camd's are not.
# See cpp/README.md.
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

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

# Aravis loads libgio, and the GLib build copies the static zlib archive into
# that shared library, including deflate_copyright. These binaries also link
# libz.a (protobuf, gRPC, curl, OpenSSL). AddressSanitizer then aborts on the
# two copies. OpenSSL still calls compress and uncompress, which libgio does
# not export, so the link keeps only those two objects and resolves deflate
# from libgio.
set(ICS_ZLIB_PARTS "${CMAKE_CURRENT_BINARY_DIR}/zlib-parts")
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(ICS_ZLIB_ARCHIVE "${zlib_LIB_DIRS_DEBUG}/lib${zlib_LIBS_DEBUG}.a")
else()
  set(ICS_ZLIB_ARCHIVE "${zlib_LIB_DIRS_RELEASE}/lib${zlib_LIBS_RELEASE}.a")
endif()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/select-zlib.sh"
"#!/bin/bash
compiler=\"\$1\"
shift
added=0
args=()
for arg in \"\$@\"; do
  case \"\$arg\" in
    */libz.a)
      if [[ \$added -eq 0 ]]; then
        args+=(\"${ICS_ZLIB_PARTS}/compress.o\" \"${ICS_ZLIB_PARTS}/uncompress.o\")
        added=1
      fi
      ;;
    *)
      args+=(\"\$arg\")
      ;;
  esac
done
exec \"\$compiler\" \"\${args[@]}\"
")
add_custom_command(
  OUTPUT "${ICS_ZLIB_PARTS}/compress.o" "${ICS_ZLIB_PARTS}/uncompress.o"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${ICS_ZLIB_PARTS}"
  COMMAND ${CMAKE_COMMAND} -DAR=${CMAKE_AR} -DZLIB=${ICS_ZLIB_ARCHIVE}
          -DOUT=${ICS_ZLIB_PARTS} -P ${CMAKE_CURRENT_SOURCE_DIR}/extract_zlib.cmake
  DEPENDS "${ICS_ZLIB_ARCHIVE}"
  VERBATIM)
add_custom_target(mountd_zlib_parts DEPENDS
  "${ICS_ZLIB_PARTS}/compress.o" "${ICS_ZLIB_PARTS}/uncompress.o")

add_executable(ics-mountd src/main.cpp)
target_link_libraries(ics-mountd PRIVATE ics::mountd)
add_dependencies(ics-mountd mountd_zlib_parts)
set_property(TARGET ics-mountd PROPERTY RULE_LAUNCH_LINK
             "/bin/bash ${CMAKE_CURRENT_BINARY_DIR}/select-zlib.sh")

add_executable(ics-station src/station_main.cpp)
target_link_libraries(ics-station PRIVATE ics::mountd)
add_dependencies(ics-station mountd_zlib_parts)
set_property(TARGET ics-station PROPERTY RULE_LAUNCH_LINK
             "/bin/bash ${CMAKE_CURRENT_BINARY_DIR}/select-zlib.sh")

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
add_dependencies(mountd_test mountd_zlib_parts)
set_property(TARGET mountd_test PROPERTY RULE_LAUNCH_LINK
             "/bin/bash ${CMAKE_CURRENT_BINARY_DIR}/select-zlib.sh")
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
