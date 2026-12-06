#pragma once

// Data: controller -> first DIN -> first DOUT -> second DIN.
// Power and ground remain parallel. Second DOUT is left disconnected.
// The U-shaped chain uses 134 physical pixels and 67 mirrored positions.
constexpr uint16_t kLedCount = 67;
constexpr uint16_t kPhysicalPixelCount = kLedCount * 2;
constexpr bool kReverseSecondStrip = true;
constexpr uint16_t kEffectBpm = 132;       // Internal clock; no audio input.
constexpr uint8_t kPinA = 27;
constexpr uint8_t kPinB = 33;
constexpr uint8_t kButtonPin = 32;
constexpr uint32_t kButtonHoldMs = 600;
constexpr float kBrightnessMin = 0.01f;
constexpr float kBrightnessMax = 0.75f;
constexpr float kBrightnessStepPerSecond = 0.06f;
// Independent onboard power indicator: a dim, continuous rainbow.
constexpr uint8_t kOnboardBrightness = 16;  // About 6% of full brightness.
constexpr uint32_t kOnboardCycleMs = 16000;
static_assert(kLedCount > 0 && kLedCount < UINT16_MAX / 2,
              "Logical pixel count must fit the renderer's uint16_t indices");
