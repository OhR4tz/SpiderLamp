#pragma once

// Opt-in test build: no Wi-Fi, web server, NTP, or Wikimedia tasks.
// Normal uploads leave this undefined (or zero).
#ifndef SPIDERLAMP_OFFLINE_DIAGNOSTIC
#define SPIDERLAMP_OFFLINE_DIAGNOSTIC 0
#endif
constexpr bool kOfflineDiagnostic = SPIDERLAMP_OFFLINE_DIAGNOSTIC != 0;

// Data: controller -> sacrificial DIN -> sacrificial DOUT -> first DIN -> second DIN.
// Power and ground remain parallel. Second DOUT is left disconnected.
// Each output has one dark sacrificial pixel, then 134 lamp pixels / 67 mirrored positions.
constexpr uint16_t kLedCount = 67;
constexpr uint16_t kPhysicalPixelCount = kLedCount * 2;
constexpr uint16_t kLeadingPixelCount = 1;
constexpr uint16_t kOutputPixelCount = kLeadingPixelCount + kPhysicalPixelCount;
constexpr bool kReverseSecondStrip = true;
constexpr uint16_t kEffectBpm = 132;       // Internal clock; no audio input.
constexpr uint8_t kPinA = 27;
constexpr uint8_t kPinB = 33;
constexpr uint8_t kButtonPin = 32;
constexpr uint32_t kButtonDoublePressMs = 350;
constexpr float kBrightnessMax = 1.0f;
static_assert(kLedCount > 0 && kLedCount < UINT16_MAX / 2,
              "Logical pixel count must fit the renderer's uint16_t indices");
