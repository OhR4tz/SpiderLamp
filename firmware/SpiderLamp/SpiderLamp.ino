#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <time.h>
#include <math.h>
#include "hardware_config.h"
#include "wikimedia_ca.h"
#include "web_assets.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#warning "Using placeholder settings; copy secrets.example.h to secrets.h before upload."
#endif

namespace {
constexpr uint32_t kFrameMs = 33;
constexpr uint32_t kWindowMs = 5000;
constexpr uint32_t kConnectMs = 10000;
constexpr uint32_t kReconnectMs = 5000;
constexpr uint32_t kStreamIdleMs = 45000;
constexpr uint32_t kTestMs = 20000;
constexpr size_t kMaxEvent = 6144;
constexpr uint8_t kMaxComets = 12;

enum class Mode : uint8_t {
  Wikipedia, Fade, Identify, ColorStack, NeonElevator, CenterBloom,
  BrokenSignal, WarehouseSparks, Music
};

struct Color { uint8_t r, g, b; };
struct Comet { bool active; uint32_t born; float speed; float power; float head; };
struct Channel {
  Comet comets[kMaxComets] = {};
  float spawnCredit = 0;
  float activity = 0;
  float gain = 0;
};
struct PollData {
  bool valid = false;
  bool feedLive = false;
  bool streamConnected = false;
  bool wifiConnected = false;
  bool clockSynchronized = false;
  int httpStatus = 0;
  uint32_t connectionAttempts = 0;
  uint32_t eventsReceived = 0;
  uint32_t qualifyingEvents = 0;
  uint32_t parseErrors = 0;
  uint32_t lastByteAt = 0;
  char status[24] = "starting";
  char lastError[80] = {};
  uint32_t receivedAt = 0;
  uint64_t lastEventAt = 0;
  uint16_t human = 0;
  uint16_t bot = 0;
  char humanTitle[257] = {}, humanUrl[257] = {};
  char botTitle[257] = {}, botUrl[257] = {};
  uint64_t humanTimeMs = 0, botTimeMs = 0;
  char commandId[81] = {};
  Mode mode = Mode::Wikipedia;
  Color colorA = {255, 154, 36};
  Color colorB = {155, 89, 255};
  float brightness = 0.12f;
};

Adafruit_NeoPixel stripA(kPhysicalPixelCount, kPinA, NEO_GRB + NEO_KHZ800);
Adafruit_NeoPixel stripB(kPhysicalPixelCount, kPinB, NEO_GRB + NEO_KHZ800);
Adafruit_NeoPixel onboardPixel(1, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);
SemaphoreHandle_t mailboxMutex;
SemaphoreHandle_t selectionMutex;
SemaphoreHandle_t wifiReady;
PollData mailbox;
struct AudioFrame { float bass = 0, mid = 0, high = 0; uint32_t at = 0; } audioFrame;
Preferences prefs;
WebServer server(80);
Channel channelA, channelB;
Mode activeMode = Mode::Wikipedia;
Color activeA = {255, 154, 36}, activeB = {155, 89, 255};
float brightness = 0.12f;
char appliedCommandId[81] = {};
uint32_t modeStarted = 0;
struct SelectionView {
  Mode mode;
  Color a, b;
  float level;
  char id[81];
} selectionView;
struct Bucket { uint32_t slot = 0; uint16_t count = 0; };
Bucket buckets[2][50];
uint32_t seenHashes[128] = {};
uint8_t seenNext = 0;
struct TestState {
  bool active = false;
  uint32_t startedAt = 0;
  uint16_t human = 0, bot = 0;
} testState;

const char *modeName(Mode mode) {
  switch (mode) {
    case Mode::Wikipedia: return "wikipedia";
    case Mode::Fade: return "fade";
    case Mode::Identify: return "identify";
    case Mode::ColorStack: return "stack";
    case Mode::NeonElevator: return "elevator";
    case Mode::CenterBloom: return "bloom";
    case Mode::BrokenSignal: return "broken";
    case Mode::WarehouseSparks: return "sparks";
    case Mode::Music: return "music";
  }
  return "wikipedia";
}

bool parseMode(const char *s, Mode &out) {
  if (!s) return false;
  if (!strcmp(s, "wikipedia")) out = Mode::Wikipedia;
  else if (!strcmp(s, "fade")) out = Mode::Fade;
  else if (!strcmp(s, "identify")) out = Mode::Identify;
  else if (!strcmp(s, "stack")) out = Mode::ColorStack;
  else if (!strcmp(s, "elevator")) out = Mode::NeonElevator;
  else if (!strcmp(s, "bloom")) out = Mode::CenterBloom;
  else if (!strcmp(s, "broken")) out = Mode::BrokenSignal;
  else if (!strcmp(s, "sparks")) out = Mode::WarehouseSparks;
  else if (!strcmp(s, "music")) out = Mode::Music;
  else return false;
  return true;
}

int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseColor(const char *s, Color &out) {
  if (!s || strlen(s) != 7 || s[0] != '#') return false;
  uint8_t *parts[] = {&out.r, &out.g, &out.b};
  for (int i = 0; i < 3; ++i) {
    int hi = hexNibble(s[1 + 2 * i]), lo = hexNibble(s[2 + 2 * i]);
    if (hi < 0 || lo < 0) return false;
    *parts[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return true;
}

void publishSelection() {
  SelectionView view = {activeMode, activeA, activeB, brightness, {}};
  strlcpy(view.id, appliedCommandId, sizeof(view.id));
  if (xSemaphoreTake(selectionMutex, portMAX_DELAY) == pdTRUE) {
    selectionView = view;
    xSemaphoreGive(selectionMutex);
  }
}

void saveSelection() {
  prefs.putString("cmd", appliedCommandId);
  prefs.putUInt("colorA", (uint32_t(activeA.r) << 16) | (uint32_t(activeA.g) << 8) | activeA.b);
  prefs.putUInt("colorB", (uint32_t(activeB.r) << 16) | (uint32_t(activeB.g) << 8) | activeB.b);
  prefs.putFloat("bright", brightness);
}

void restoreSelection() {
  String id = prefs.getString("cmd", "");
  strlcpy(appliedCommandId, id.c_str(), sizeof(appliedCommandId));
  activeMode = Mode::Wikipedia;  // Every power cycle starts with the live feed.
  uint32_t a = prefs.getUInt("colorA", 0xFF9A24);
  uint32_t b = prefs.getUInt("colorB", 0x9B59FF);
  activeA = {uint8_t(a >> 16), uint8_t(a >> 8), uint8_t(a)};
  activeB = {uint8_t(b >> 16), uint8_t(b >> 8), uint8_t(b)};
  brightness = constrain(prefs.getFloat("bright", 0.12f), 0.0f, 0.25f);
}

void enterMode(Mode mode, uint32_t now) {
  activeMode = mode;
  modeStarted = now;
  if (mode == Mode::Wikipedia) {
    channelA = Channel{};
    channelB = Channel{};
    // The first live window should launch a comet without a long idle wait.
    channelA.spawnCredit = 1.0f;
    channelB.spawnCredit = 1.0f;
  }
}

void applyCommand(const PollData &data) {
  if (!data.commandId[0] || !strcmp(data.commandId, appliedCommandId)) return;
  enterMode(data.mode, millis());
  activeA = data.colorA;
  activeB = data.colorB;
  brightness = data.brightness;
  strlcpy(appliedCommandId, data.commandId, sizeof(appliedCommandId));
  saveSelection();
  publishSelection();
  Serial.printf("Command %s, mode %s\n", appliedCommandId, modeName(activeMode));
}

void handleButton(uint32_t now) {
  static bool raw = HIGH, stable = HIGH;
  static bool adjusting = false, increasing = true, brightnessChanged = false;
  static uint32_t changedAt = 0, pressedAt = 0, adjustedAt = 0;
  bool reading = digitalRead(kButtonPin);
  if (reading != raw) { raw = reading; changedAt = now; }
  if (reading != stable && now - changedAt >= 35) {
    stable = reading;
    if (stable == LOW) {
      pressedAt = now;
      adjusting = false;
      brightnessChanged = false;
    } else if (adjusting || now - pressedAt >= kButtonHoldMs) {
      // Persist once on release, never on each animation frame.
      if (brightnessChanged) {
        prefs.putFloat("bright", brightness);
        Serial.printf("Button brightness %u%%\n", unsigned(lroundf(brightness * 100)));
      }
      adjusting = false;
    } else {
      // Wait for release so a long hold never advances the effect first.
      Mode next = Mode::Wikipedia;
      switch (activeMode) {
        case Mode::Wikipedia: next = Mode::ColorStack; break;
        case Mode::ColorStack: next = Mode::NeonElevator; break;
        case Mode::NeonElevator: next = Mode::CenterBloom; break;
        case Mode::CenterBloom: next = Mode::BrokenSignal; break;
        case Mode::BrokenSignal: next = Mode::WarehouseSparks; break;
        case Mode::WarehouseSparks: next = Mode::Wikipedia; break;
        default: break;  // Website-only modes return to the live feed.
      }
      enterMode(next, now);
      publishSelection();
      Serial.printf("Button mode %s\n", modeName(activeMode));
    }
  }
  if (stable != LOW) return;
  if (!adjusting && now - pressedAt >= kButtonHoldMs) {
    adjusting = true;
    adjustedAt = now;
    if (brightness >= kBrightnessMax) increasing = false;
    else if (brightness <= kBrightnessMin) increasing = true;
  }
  if (!adjusting) return;
  float seconds = min(uint32_t(now - adjustedAt), uint32_t(100)) * 0.001f;
  adjustedAt = now;
  float next = brightness + (increasing ? 1.0f : -1.0f) * kBrightnessStepPerSecond * seconds;
  next = constrain(next, kBrightnessMin, kBrightnessMax);
  if (next >= kBrightnessMax) increasing = false;
  else if (next <= kBrightnessMin) increasing = true;
  if (next != brightness) {
    brightness = next;
    brightnessChanged = true;
    publishSelection();
  }
}

uint8_t scale8(uint8_t base, float level) {
  return uint8_t(constrain(lroundf(base * constrain(level, 0.0f, 0.25f)), 0L, 255L));
}

void fillSolid(Adafruit_NeoPixel &strip, Color color, float level) {
  uint32_t packed = strip.Color(scale8(color.r, level), scale8(color.g, level), scale8(color.b, level));
  strip.fill(packed);
}

void updateOnboardPixel(uint32_t now) {
  const uint16_t hue = uint32_t(now % kOnboardCycleMs) * 65536UL / kOnboardCycleMs;
  uint32_t color = onboardPixel.ColorHSV(hue, 255, kOnboardBrightness);
  static uint32_t previous = UINT32_MAX;
  if (color == previous) return;
  previous = color;
  onboardPixel.setPixelColor(0, color);
  onboardPixel.show();
}

float activityLevel(uint16_t count) {
  return constrain(log1pf(float(count)) / log1pf(150.0f), 0.0f, 1.0f);
}

void updateChannel(Channel &channel, Adafruit_NeoPixel &strip, Color color,
                   uint16_t count, bool live, bool reverse, uint32_t now, float dt) {
  float targetActivity = live ? activityLevel(count) : 0.0f;
  float alpha = 1.0f - expf(-dt / 1.2f);
  channel.activity += (targetActivity - channel.activity) * alpha;
  channel.gain += ((live ? 1.0f : 0.0f) - channel.gain) * (1.0f - expf(-dt / 0.7f));

  if (live) channel.spawnCredit += (0.035f + 1.65f * channel.activity) * dt;
  else channel.spawnCredit = 0;
  if (live && channel.spawnCredit >= 1.0f) {
    channel.spawnCredit -= 1.0f;
    for (Comet &comet : channel.comets) {
      if (!comet.active) {
        comet = {true, now, 12.0f + 21.0f * channel.activity,
                 0.65f + 0.35f * channel.activity, 0.0f};
        break;
      }
    }
  }

  for (Comet &comet : channel.comets) {
    if (!comet.active) continue;
    float desiredSpeed = 12.0f + 21.0f * channel.activity;
    comet.speed += (desiredSpeed - comet.speed) * (1.0f - expf(-dt / 0.8f));
    comet.head += comet.speed * dt;
    if (comet.head > kLedCount + 48) comet.active = false;
  }
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float level = 0.0f;
    for (Comet &comet : channel.comets) {
      if (!comet.active) continue;
      float behind = comet.head - i;
      float attack = constrain((now - comet.born) / 220.0f, 0.0f, 1.0f);
      attack = attack * attack * (3.0f - 2.0f * attack);
      if (behind >= -5.0f && behind <= 48.0f)
        level += comet.power * attack * (behind < 0 ? expf(-behind * behind / 3.2f) : expf(-behind / 7.5f));
    }
    float perLed = brightness * channel.gain * (1.0f - expf(-level));
    uint16_t physical = reverse ? kLedCount - 1 - i : i;
    strip.setPixelColor(physical, scale8(color.r, perLed), scale8(color.g, perLed), scale8(color.b, perLed));
  }
}

Color mixColor(Color a, Color b, float blend) {
  blend = constrain(blend, 0.0f, 1.0f);
  return {uint8_t(a.r + (b.r - a.r) * blend),
          uint8_t(a.g + (b.g - a.g) * blend),
          uint8_t(a.b + (b.b - a.b) * blend)};
}

void effectPixel(Adafruit_NeoPixel &strip, uint16_t logical, bool reverse,
                 Color color, float strength) {
  uint16_t physical = reverse ? kLedCount - 1 - logical : logical;
  float level = brightness * constrain(strength, 0.0f, 1.0f);
  strip.setPixelColor(physical, scale8(color.r, level),
                      scale8(color.g, level), scale8(color.b, level));
}

// Stateless seeds keep intentional variations stable between animation frames.
uint32_t effectHash(uint32_t value) {
  value ^= value >> 16;
  value *= 0x7feb352du;
  value ^= value >> 15;
  value *= 0x846ca68bu;
  return value ^ (value >> 16);
}

struct LightMix { float r = 0, g = 0, b = 0, energy = 0; };

void addLight(LightMix &mix, Color color, float energy) {
  mix.r += color.r * energy;
  mix.g += color.g * energy;
  mix.b += color.b * energy;
  mix.energy += energy;
}

void paintLight(Adafruit_NeoPixel &strip, uint16_t pixel, const LightMix &mix) {
  if (mix.energy <= 0) { effectPixel(strip, pixel, false, {0, 0, 0}, 0); return; }
  Color color = {uint8_t(constrain(mix.r / mix.energy, 0.0f, 255.0f)),
                 uint8_t(constrain(mix.g / mix.energy, 0.0f, 255.0f)),
                 uint8_t(constrain(mix.b / mix.energy, 0.0f, 255.0f))};
  effectPixel(strip, pixel, false, color, 1.0f - expf(-mix.energy));
}

const Color fragmentPalette[] = {
  {27, 226, 255}, {255, 43, 174}, {255, 174, 35},
  {139, 82, 255}, {63, 248, 159}
};

void addFragments(LightMix &mix, float x, uint32_t step, uint8_t channel, float gain) {
  for (uint8_t fragment = 0; fragment < 7; ++fragment) {
    uint32_t seed = effectHash(step * 0x9e3779b9u + fragment * 0x85ebca6bu + channel * 0x27d4eb2du);
    if ((seed & 7) == 0) continue;
    float center = ((seed >> 3) & 1023) / 1023.0f;
    float width = 0.035f + ((seed >> 13) & 255) / 255.0f * 0.055f;
    float shape = constrain((width + 0.018f - fabsf(x - center)) / 0.018f, 0.0f, 1.0f);
    shape = shape * shape * (3.0f - 2.0f * shape);
    addLight(mix, fragmentPalette[(seed >> 21) % 5], gain * shape * 0.9f);
  }
}

void renderBrokenSignal(Adafruit_NeoPixel &strip, uint32_t elapsed, uint8_t channel) {
  // Cyan/magenta/amber fragments split and reform every half beat.
  // Previous blocks leave colored ghosts; there are no random per-frame flashes.
  uint64_t ticks = uint64_t(elapsed) * kEffectBpm * 2;
  uint32_t step = ticks / 60000;
  float phase = (ticks % 60000) / 60000.0f;
  float morph = constrain(phase / 0.75f, 0.0f, 1.0f);
  morph = morph * morph * (3.0f - 2.0f * morph);
  float ghost = 0.20f * sinf(PI * phase);
  for (uint16_t i = 0; i < kLedCount; ++i) {
    LightMix mix;
    addLight(mix, {16, 12, 35}, 0.35f);
    float x = (i + 0.5f) / kLedCount;
    addFragments(mix, x, step, channel, 1.0f - morph + ghost);
    addFragments(mix, x, step + 1, channel, morph);
    paintLight(strip, i, mix);
  }
}

void renderWarehouseSparks(Adafruit_NeoPixel &strip, uint32_t elapsed, uint8_t channel) {
  // Seeded short-lived clusters trade hits between the two lamps.
  // All cluster envelopes have a soft attack and a finite fade-out.
  struct Spark { float center, width, level; Color color; };
  Spark sparks[6];
  uint8_t count = 0;
  uint64_t ticks = uint64_t(elapsed) * kEffectBpm * 2;
  uint32_t step = ticks / 60000;
  float fraction = (ticks % 60000) / 60000.0f;
  for (uint8_t previous = 0; previous < 6 && previous <= step; ++previous) {
    uint32_t event = step - previous;
    uint32_t seed = effectHash(event * 0x9e3779b9u + channel * 0x85ebca6bu + 17);
    if (event % 4 != channel * 2 && (seed & 3) != 0) continue;
    float age = (fraction + previous) * 30.0f / kEffectBpm;
    float duration = 0.30f + ((seed >> 16) & 255) / 255.0f * 0.40f;
    if (age >= duration) continue;
    float attack = constrain(age / 0.035f, 0.0f, 1.0f);
    attack = attack * attack * (3.0f - 2.0f * attack);
    float decay = 1.0f - age / duration;
    sparks[count++] = {((seed >> 3) & 1023) / 1023.0f,
                       0.025f + ((seed >> 13) & 7) * 0.006f,
                       2.0f * attack * decay * decay,
                       fragmentPalette[(seed >> 24) % 5]};
  }
  for (uint16_t i = 0; i < kLedCount; ++i) {
    LightMix mix;
    addLight(mix, {22, 16, 50}, 0.45f);
    float x = (i + 0.5f) / kLedCount;
    for (uint8_t j = 0; j < count; ++j) {
      float distance = (x - sparks[j].center) / sparks[j].width;
      addLight(mix, sparks[j].color, sparks[j].level * expf(-distance * distance));
    }
    paintLight(strip, i, mix);
  }
}

void renderColorStack(Adafruit_NeoPixel &strip, bool reverse, uint32_t elapsed,
                      uint8_t channel) {
  // Eight blocks land on the internal beat, then drain in a staggered cascade.
  static const Color palette[] = {{190, 255, 24}, {34, 206, 255}, {185, 64, 255}, {255, 80, 48}};
  uint64_t ticks = uint64_t(elapsed) * kEffectBpm;
  uint32_t cycle = ticks / (60000ULL * 12);
  float beat = (ticks % (60000ULL * 12)) / 60000.0f;
  uint8_t settled = min(uint8_t(beat), uint8_t(8));
  float travel = beat - floorf(beat);
  travel = travel * travel * (3.0f - 2.0f * travel);
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float x = (i + 0.5f) / kLedCount;
    uint8_t block = min(uint8_t(x * 8), uint8_t(7));
    Color color = palette[(block + cycle + channel) % 4];
    float level = block < settled ? 0.72f : 0.015f;
    if (beat < 8) {
      float target = (settled + 0.5f) / 8;
      float head = 1.1f + (target - 1.1f) * travel;
      float distance = fabsf(x - head);
      float moving = expf(-powf(distance / 0.055f, 4.0f));
      if (moving > level) {
        level = moving;
        color = palette[(settled + cycle + channel) % 4];
      }
    } else if (beat >= 9) {
      float fade = constrain(1.0f - (beat - 9 - (7 - block) * 0.15f) / 1.7f, 0.0f, 1.0f);
      level *= fade * fade * (3.0f - 2.0f * fade);
    }
    // Narrow seams keep the stack legible through diffusion.
    float edge = fmodf(x * 8, 1.0f);
    float seam = constrain(min(edge, 1.0f - edge) * 18.0f + 0.18f, 0.0f, 1.0f);
    effectPixel(strip, i, reverse, color, level * seam);
  }
}

void renderNeonElevator(Adafruit_NeoPixel &strip, bool reverse, uint32_t elapsed,
                        uint8_t channel) {
  // RATCHET: interlocking sixteenth-note teeth on a 132 BPM clock.
  // Spatial black gaps and shaped attacks, rather than full-field strobes.
  static const Color palettes[3][2] = {
    {{190, 255, 18}, {25, 190, 255}},
    {{228, 47, 155}, {166, 114, 255}},
    {{255, 105, 27}, {26, 238, 188}}
  };
  uint64_t ticks = uint64_t(elapsed) * kEffectBpm;
  uint32_t phrase = ticks / (60000ULL * 16);
  float beat = (ticks % (60000ULL * 16)) / 60000.0f;
  float morph = constrain((beat - 12) / 4, 0.0f, 1.0f);
  morph = morph * morph * (3 - 2 * morph);
  Color first = mixColor(palettes[phrase % 3][0], palettes[(phrase + 1) % 3][0], morph);
  Color second = mixColor(palettes[phrase % 3][1], palettes[(phrase + 1) % 3][1], morph);
  float sixteenth = beat * 4 + channel * 2;
  uint8_t step = uint8_t(sixteenth) % 16;
  float fraction = sixteenth - floorf(sixteenth);
  const uint16_t rhythm = 0xA6D5;
  float gate = (rhythm & (1u << step)) ? 1.0f : 0.28f;
  float attack = constrain(fraction / 0.24f, 0.0f, 1.0f);
  attack = attack * attack * (3 - 2 * attack);
  float kick = expf(-fmodf(beat + channel * 0.5f, 1.0f) * 6);
  float drive = beat * 0.75f * (channel ? -1 : 1);
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float x = (i + 0.5f) / kLedCount;
    float tooth = 0.5f + 0.5f * cosf(2 * PI * (x * 5 - drive));
    tooth = powf(tooth, 5);
    float counter = 0.5f + 0.5f * cosf(2 * PI * (x * 2 + drive * 0.5f));
    Color color = mixColor(first, second, counter);
    float level = 0.025f + tooth * (0.48f + 0.38f * kick) * (0.35f + 0.65f * gate * attack);
    effectPixel(strip, i, reverse, color, level);
  }
}

void renderCenterBloom(Adafruit_NeoPixel &strip, bool reverse, uint32_t elapsed,
                       uint8_t channel) {
  // ACID SCAN: opposing narrow beams, pale cores and long colored trails.
  static const Color colors[] = {{185, 255, 22}, {145, 70, 255}, {34, 222, 255}, {255, 81, 116}};
  uint64_t ticks = uint64_t(elapsed) * kEffectBpm;
  uint32_t phrase = ticks / (60000ULL * 8);
  float beat = (ticks % (60000ULL * 8)) / 60000.0f;
  float cycle = fmodf(beat + channel * 0.5f, 4.0f) / 4;
  float head = cycle * 1.5f - 0.2f;
  float fade = constrain((1 - cycle) * 8, 0.0f, 1.0f);
  float kick = expf(-fmodf(beat + channel * 0.5f, 1.0f) * 5);
  float morph = constrain((beat - 6) / 2, 0.0f, 1.0f);
  Color color = mixColor(colors[phrase % 4], colors[(phrase + 1) % 4], morph);
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float x = (i + 0.5f) / kLedCount;
    float radius = fabsf(x * 2 - 1);
    float behind = head - radius;
    float trail = behind >= 0 ? expf(-behind / 0.23f) : expf(-behind * behind / 0.0025f);
    float core = expf(-behind * behind / 0.0007f);
    float interference = 0.5f + 0.5f * sinf(2 * PI * (x * 7 + beat * (channel ? 1 : -1)));
    Color beam = mixColor(color, {232, 241, 226}, core * 0.5f);
    float level = 0.018f + fade * (trail * (0.52f + 0.25f * kick) + core * 0.13f) * (0.7f + interference * 0.3f);
    effectPixel(strip, i, reverse, beam, level);
  }
}

void render(uint32_t now, float dt, const PollData &data) {
  if (activeMode == Mode::Music) {
    static AudioFrame frame;
    if (xSemaphoreTake(mailboxMutex, 0) == pdTRUE) {
      frame = audioFrame;
      xSemaphoreGive(mailboxMutex);
    }
    static float bass = 0, mid = 0, high = 0;
    bool fresh = frame.at && now - frame.at < 600;
    float ease = 1.0f - expf(-dt / 0.13f);
    bass += ((fresh ? frame.bass : 0) - bass) * ease;
    mid += ((fresh ? frame.mid : 0) - mid) * ease;
    high += ((fresh ? frame.high : 0) - high) * ease;
    float motion = (now - modeStarted) * 0.001f;
    for (uint16_t i = 0; i < kLedCount; ++i) {
      float x = (i + 0.5f) / kLedCount;
      for (uint8_t lamp = 0; lamp < 2; ++lamp) {
        float pos = lamp ? 1.0f - x : x;
        LightMix mix;
        float block = constrain((bass - pos) * 12.0f, 0.0f, 1.0f);
        addLight(mix, lamp ? Color{255, 45, 157} : Color{36, 224, 255}, block * bass * 1.8f);
        float band = 0.5f + 0.5f * sinf(pos * 24.0f - motion * 5.0f);
        addLight(mix, {139, 64, 255}, mid * band * band);
        float sparkle = powf(0.5f + 0.5f * sinf(pos * 73.0f + motion * 11.0f + lamp * 2.0f), 12);
        addLight(mix, {194, 255, 110}, high * sparkle);
        paintLight(lamp ? stripB : stripA, i, mix);
      }
    }
  } else if (activeMode == Mode::Wikipedia) {
    bool live = data.valid && now - data.receivedAt < 8000 && data.feedLive;
    updateChannel(channelA, stripA, activeA, live ? data.human : 0, live, false, now, dt);
    updateChannel(channelB, stripB, activeB, live ? data.bot : 0, live, true, now, dt);
  } else if (activeMode == Mode::Fade) {
    float blend = 0.5f - 0.5f * cosf((now - modeStarted) * (2.0f * PI / 30000.0f));
    Color a = {uint8_t(activeA.r + (activeB.r - activeA.r) * blend),
               uint8_t(activeA.g + (activeB.g - activeA.g) * blend),
               uint8_t(activeA.b + (activeB.b - activeA.b) * blend)};
    Color b = {uint8_t(activeB.r + (activeA.r - activeB.r) * blend),
               uint8_t(activeB.g + (activeA.g - activeB.g) * blend),
               uint8_t(activeB.b + (activeA.b - activeB.b) * blend)};
    fillSolid(stripA, a, brightness);
    fillSolid(stripB, b, brightness);
  } else if (activeMode == Mode::ColorStack) {
    uint32_t elapsed = now - modeStarted;
    renderColorStack(stripA, false, elapsed, 0);
    renderColorStack(stripB, false, elapsed, 1);
  } else if (activeMode == Mode::NeonElevator) {
    uint32_t elapsed = now - modeStarted;
    renderNeonElevator(stripA, false, elapsed, 0);
    renderNeonElevator(stripB, false, elapsed, 1);
  } else if (activeMode == Mode::CenterBloom) {
    uint32_t elapsed = now - modeStarted;
    renderCenterBloom(stripA, false, elapsed, 0);
    renderCenterBloom(stripB, false, elapsed, 1);
  } else if (activeMode == Mode::BrokenSignal) {
    uint32_t elapsed = now - modeStarted;
    renderBrokenSignal(stripA, elapsed, 0);
    renderBrokenSignal(stripB, elapsed, 1);
  } else if (activeMode == Mode::WarehouseSparks) {
    uint32_t elapsed = now - modeStarted;
    renderWarehouseSparks(stripA, elapsed, 0);
    renderWarehouseSparks(stripB, elapsed, 1);
  } else {
    uint32_t elapsed = (now - modeStarted) % 4200;
    float identifyLevel = brightness * 0.5f;
    if (elapsed < 1500) {
      fillSolid(stripA, {255, 0, 0}, identifyLevel);
      fillSolid(stripB, {0, 0, 255}, identifyLevel);
    } else {
      stripA.clear(); stripB.clear();
      uint16_t position = ((elapsed - 1500) / 37) % kLedCount;
      stripA.setPixelColor(position, stripA.Color(scale8(255, identifyLevel), 0, 0));
      stripB.setPixelColor(kLedCount - 1 - position, stripB.Color(0, 0, scale8(255, identifyLevel)));
    }
  }
  for (uint16_t i = 0; i < kLedCount; ++i) {
    uint16_t source = kReverseSecondStrip ? kLedCount - 1 - i : i;
    stripA.setPixelColor(kLedCount + i, stripA.getPixelColor(source));
    stripB.setPixelColor(kLedCount + i, stripB.getPixelColor(source));
  }
  stripA.show();
  stripB.show();
}


#include "network_site.h"
}  // namespace

void setup() {
  // Enable the Feather V2's onboard NeoPixel regulator before any Wi-Fi work.
  pinMode(NEOPIXEL_I2C_POWER, OUTPUT);
  digitalWrite(NEOPIXEL_I2C_POWER, HIGH);
  onboardPixel.begin();
  updateOnboardPixel(millis());
  Serial.begin(115200);
  pinMode(kButtonPin, INPUT_PULLUP);
  stripA.begin(); stripB.begin();
  stripA.clear(); stripB.clear();
  stripA.show(); stripB.show();
  prefs.begin("spiderlamp", false);
  restoreSelection();
  enterMode(Mode::Wikipedia, millis());
  mailboxMutex = xSemaphoreCreateMutex();
  selectionMutex = xSemaphoreCreateMutex();
  wifiReady = xSemaphoreCreateBinary();
  publishSelection();
  configureSite();
  if (xTaskCreatePinnedToCore(networkTask, "wiki-stream", 20480, nullptr, 1, nullptr, 0) != pdPASS)
    Serial.println("Could not start Wikimedia stream task");
  if (xTaskCreatePinnedToCore(webTask, "local-site", 8192, nullptr, 1, nullptr, 0) != pdPASS)
    Serial.println("Could not start local site task");
}

void loop() {
  static uint32_t lastFrame = 0;
  uint32_t now = millis();
  if (now - lastFrame < kFrameMs) { delay(1); return; }
  float dt = constrain((now - lastFrame) * 0.001f, 0.001f, 0.2f);
  lastFrame = now;
  updateOnboardPixel(now);
  handleButton(now);
  static PollData data;  // A busy mailbox must not blank one animation frame.
  TestState test;
  if (xSemaphoreTake(mailboxMutex, 0) == pdTRUE) {
    data = mailbox;
    test = testState;
    if (test.active && millis() - test.startedAt >= kTestMs) {
      testState.active = false;
      test.active = false;
    }
    xSemaphoreGive(mailboxMutex);
  }
  applyCommand(data);
  now = millis();
  if (test.active) {
    data.valid = true;
    data.feedLive = true;
    data.receivedAt = now;
    data.human = test.human;
    data.bot = test.bot;
  }
  render(now, dt, data);
}
