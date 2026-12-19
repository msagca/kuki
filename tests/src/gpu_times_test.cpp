#include <filesystem>
#include <fstream>
#include <gpu_times.hpp>
#include <gtest/gtest.h>
#include <string>
using kuki::ComparePasses;
using kuki::GpuTimes;
namespace {
auto TemporaryFile(const std::string &name) -> std::filesystem::path {
  return std::filesystem::temp_directory_path() / name;
}
} // namespace
TEST(GpuTimes, NamesWhatChangedWithTheGreatestCostFirst) {
  const GpuTimes before{.passes = {{"Scene", 2.f}, {"Depth of Field", .6f}, {"Fog", .5f}, {"Ink", .2f}}};
  const GpuTimes after{.passes = {{"Scene", 2.1f}, {"Depth of Field", 1.2f}, {"Fog", .2f}, {"Ink", .2f}}};
  const auto changes = ComparePasses(before, after);
  ASSERT_EQ(changes.size(), 3u);
  EXPECT_EQ(changes[0].name, "Depth of Field");
  EXPECT_NEAR(changes[0].Added(), .6f, 1e-4f);
  EXPECT_EQ(changes[1].name, "Scene");
  EXPECT_EQ(changes[2].name, "Fog");
  EXPECT_NEAR(changes[2].Added(), -.3f, 1e-4f);
}
TEST(GpuTimes, WhatTwoRunsOfTheSameCodeDifferByIsNoChange) {
  const GpuTimes before{.passes = {{"Scene", 2.f}, {"Overlay", .02f}}};
  const GpuTimes after{.passes = {{"Scene", 2.02f}, {"Overlay", .04f}}};
  EXPECT_TRUE(ComparePasses(before, after).empty());
}
// However little it takes: that a pass is there at all is a change.
TEST(GpuTimes, APassOnlyOneRunHadIsAChange) {
  const GpuTimes before{.passes = {{"Scene", 2.f}, {"Clouds", .01f}}};
  const GpuTimes after{.passes = {{"Scene", 2.f}, {"Kernels", .3f}}};
  const auto changes = ComparePasses(before, after);
  ASSERT_EQ(changes.size(), 2u);
  EXPECT_EQ(changes[0].name, "Kernels");
  EXPECT_FALSE(changes[0].before);
  EXPECT_EQ(changes[1].name, "Clouds");
  EXPECT_FALSE(changes[1].after);
}
TEST(GpuTimes, ReadsBackWhatItWrote) {
  const auto path = TemporaryFile("kuki_gpu_times_test.json");
  ASSERT_TRUE(kuki::WriteGpuTimes(path, {.width = 2560, .height = 1377, .frame = 4.5f, .passes = {{"Scene", 2.25f}, {"Ink", .25f}}}));
  const auto read = kuki::ReadGpuTimes(path);
  std::filesystem::remove(path);
  ASSERT_TRUE(read);
  EXPECT_EQ(read->width, 2560);
  EXPECT_EQ(read->height, 1377);
  EXPECT_FLOAT_EQ(read->frame, 4.5f);
  ASSERT_EQ(read->passes.size(), 2u);
  EXPECT_EQ(read->passes[0].name, "Scene");
  EXPECT_FLOAT_EQ(read->passes[0].millis, 2.25f);
}
TEST(GpuTimes, RefusesAFileThatIsNoReport) {
  const auto path = TemporaryFile("kuki_gpu_times_bad_test.json");
  std::ofstream(path) << R"({"steps": []})";
  EXPECT_FALSE(kuki::ReadGpuTimes(path));
  std::filesystem::remove(path);
  EXPECT_FALSE(kuki::ReadGpuTimes(path));
}
