#include <gtest/gtest.h>

#include <vector>

#include <Arduino.h>
#include <Wire.h>
#include "../../src/helpers/ui/LIS3DHTap.h"

static const int TAP_VISIBLE = 100;   // TIME_LATENCY of the driver

struct Result { int doubles = 0, triples = 0; };

// Runs a UI like UITask::loop(), that draws all the time. Each frame blocks for 'draw' and then 'send' ms
static Result run(const std::vector<int>& taps, bool triple, int draw, int send, int offset) {
  g_mock_millis = 10000;
  const uint32_t start = g_mock_millis + 300 + offset;
  Wire.on_write = nullptr;
  Wire.on_read = [&](uint8_t reg) {
    if (reg == 0x0F) return 0x33;
    for (int t : taps) {
      if (g_mock_millis >= start + t && g_mock_millis < start + t + TAP_VISIBLE) return 0x51;
    }
    return 0;
  };

  LIS3DHTap input;
  Result r;
  uint32_t next_frame = 0;
  while (g_mock_millis < start + 3000) {
    int n = input.check(true, triple);
    if (n == 2) r.doubles++;
    if (n == 3) r.triples++;
    if (draw > 0 && g_mock_millis >= next_frame && !input.isCounting()) {
      next_frame = g_mock_millis + 50;
      delay(draw);
      input.poll();
      delay(send);
    }
    delay(1);
  }
  return r;
}

TEST(TapInput, CountsTapsWhileDrawing) {
  for (int draw : { 0, 10, 40, 70 }) {
    for (int gap : { 150, 200, 300, 450 }) {
      for (int offset = 0; offset < 160; offset++) {
        SCOPED_TRACE(testing::Message() << "draw " << draw << " gap " << gap << " offset " << offset);
        Result r = run({ 0, gap }, false, draw, 30, offset);
        ASSERT_EQ(1, r.doubles);
        r = run({ 0, gap }, true, draw, 30, offset);
        ASSERT_EQ(1, r.doubles);
        ASSERT_EQ(0, r.triples);
        r = run({ 0, gap, 2 * gap }, true, draw, 30, offset);
        ASSERT_EQ(0, r.doubles);
        ASSERT_EQ(1, r.triples);
      }
    }
  }
}

TEST(TapInput, ReadsAcceleration) {
  g_mock_millis = 10000;
  Wire.on_write = nullptr;
  Wire.on_read = [](uint8_t reg) {
    switch (reg) {
      case 0x0F: return 0x33;
      case 0x29: return 0x10;   // the high bytes of x, y and z
      case 0x2B: return 0xF0;
      case 0x2D: return 0x3E;
      default: return 0;
    }
  };
  LIS3DHTap input;
  int x = 0, y = 0, z = 0;
  EXPECT_FALSE(input.readAcceleration(x, y, z));   // not set up
  input.check(true);
  ASSERT_TRUE(input.readAcceleration(x, y, z));
  EXPECT_EQ(256, x);
  EXPECT_EQ(-256, y);
  EXPECT_EQ(992, z);
  input.check(false);
  EXPECT_FALSE(input.readAcceleration(x, y, z));
}

TEST(TapInput, IgnoresSingleTapsAndShaking) {
  Result r = run({ 0 }, true, 40, 30, 0);
  EXPECT_EQ(0, r.doubles + r.triples);
  r = run({ 0, 700 }, true, 40, 30, 0);
  EXPECT_EQ(0, r.doubles + r.triples);

  std::vector<int> shaking;
  for (int t = 0; t < 2500; t += 150) shaking.push_back(t);
  r = run(shaking, true, 40, 30, 0);
  EXPECT_EQ(1, r.triples);
}

TEST(TapInput, DrawingGoesOnWhenShaking) {
  g_mock_millis = 10000;
  Wire.on_read = [](uint8_t reg) { return reg == 0x0F ? 0x33 : g_mock_millis % 150 < 100 ? 0x51 : 0; };
  LIS3DHTap input;
  int blocked = 0;
  for (int i = 0; i < 5000; i++, delay(1)) {
    input.check(true, true);
    blocked += input.isCounting();
  }
  EXPECT_LT(blocked, 1000);
}

TEST(TapInput, WorksWithoutAccelerometer) {
  g_mock_millis = 10000;
  Wire.on_read = [](uint8_t) { return -1; };
  LIS3DHTap input;
  for (int i = 0; i < 20000; i++, delay(1)) {
    EXPECT_EQ(0, input.check(true, true));
    input.poll();
    EXPECT_FALSE(input.isCounting());
  }
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
