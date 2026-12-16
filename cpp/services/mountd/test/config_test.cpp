#include "ics/mountd/config.h"

#include <fstream>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include "ics/config/config.hpp"
#include "ics/config/reader.hpp"

namespace {

std::string example_text() {
  std::ifstream in(ICS_MOUNTD_EXAMPLE);
  std::stringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

TEST(MountdConfig, ReadsTheExample) {
  const auto config = ics::config::read_file(ICS_MOUNTD_EXAMPLE, &ics::mountd::read_config);
  ASSERT_TRUE(config.has_value()) << ics::config::format_errors(ICS_MOUNTD_EXAMPLE, config.error());
  EXPECT_EQ(config->service, "ics-mountd");
  EXPECT_EQ(config->mountd.station_id, "station-1");
  EXPECT_EQ(config->mountd.command_socket, "/run/ics-mountd/command");
  EXPECT_EQ(config->mountd.pli_folder, "/var/lib/ics/pli");
  EXPECT_EQ(config->mount.pwi4.port, 8220);
  EXPECT_DOUBLE_EQ(config->mount.loop.rate_hz, 20.0);
  EXPECT_EQ(config->encoder.tagger_port, 5020);
  EXPECT_EQ(config->handoff.count, 2);
  EXPECT_EQ(config->handoff.pairings[0].target, "uas-1");
  EXPECT_EQ(config->tracker.camera_id, "Fake_1");
  EXPECT_TRUE(config->tracker.fake_camera);
  EXPECT_DOUBLE_EQ(config->handoff.cue.station.latitude_deg, 39.9977477);
}

TEST(MountdConfig, RejectsAnUnknownKey) {
  std::string text = example_text();
  const std::string key = "station_id = \"station-1\"";
  const auto at = text.find(key);
  ASSERT_NE(at, std::string::npos);
  text.insert(at + key.size(), "\nnot_a_key = 1");
  const auto table = ics::config::parse(text);
  ASSERT_TRUE(table.has_value());
  EXPECT_FALSE(ics::config::read(*table, &ics::mountd::read_config).has_value());
}

}  // namespace
