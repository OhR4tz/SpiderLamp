#pragma once

// Each lamp has two 68-pixel strips sharing one data signal. Both strips
// show the same 68 logical pixels; do not add the two strip lengths together.
constexpr uint16_t kLedCount = 68;
constexpr uint8_t kPinA = 27;
constexpr uint8_t kPinB = 33;
constexpr uint8_t kButtonPin = 32;
constexpr uint32_t kButtonHoldMs = 600;
constexpr float kBrightnessMin = 0.01f;
constexpr float kBrightnessMax = 0.25f;
constexpr float kBrightnessStepPerSecond = 0.06f;
// Independent onboard power indicator: a dim, continuous rainbow.
constexpr uint8_t kOnboardBrightness = 16;  // About 6% of full brightness.
constexpr uint32_t kOnboardCycleMs = 16000;
static_assert(kLedCount > 0 && kLedCount < UINT16_MAX,
              "Logical pixel count must fit the renderer's uint16_t indices");
