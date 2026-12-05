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
  Wikipedia, Solid, Fade, Identify, ColorStack, NeonElevator,
  LiquidAurora, CenterBloom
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

Adafruit_NeoPixel stripA(kLedCount, kPinA, NEO_GRB + NEO_KHZ800);
Adafruit_NeoPixel stripB(kLedCount, kPinB, NEO_GRB + NEO_KHZ800);
Adafruit_NeoPixel onboardPixel(1, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);
SemaphoreHandle_t mailboxMutex;
SemaphoreHandle_t selectionMutex;
SemaphoreHandle_t wifiReady;
PollData mailbox;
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
    case Mode::Solid: return "solid";
    case Mode::Fade: return "fade";
    case Mode::Identify: return "identify";
    case Mode::ColorStack: return "stack";
    case Mode::NeonElevator: return "elevator";
    case Mode::LiquidAurora: return "aurora";
    case Mode::CenterBloom: return "bloom";
  }
  return "wikipedia";
}

bool parseMode(const char *s, Mode &out) {
  if (!s) return false;
  if (!strcmp(s, "wikipedia")) out = Mode::Wikipedia;
  else if (!strcmp(s, "solid")) out = Mode::Solid;
  else if (!strcmp(s, "fade")) out = Mode::Fade;
  else if (!strcmp(s, "identify")) out = Mode::Identify;
  else if (!strcmp(s, "stack")) out = Mode::ColorStack;
  else if (!strcmp(s, "elevator")) out = Mode::NeonElevator;
  else if (!strcmp(s, "aurora")) out = Mode::LiquidAurora;
  else if (!strcmp(s, "bloom")) out = Mode::CenterBloom;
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
        case Mode::NeonElevator: next = Mode::LiquidAurora; break;
        case Mode::LiquidAurora: next = Mode::CenterBloom; break;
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
  onboardPixel.setPixelColor(0, onboardPixel.ColorHSV(hue, 255, kOnboardBrightness));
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
    if (comet.head > kLedCount + 20) comet.active = false;
  }
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float level = 0.0f;
    for (Comet &comet : channel.comets) {
      if (!comet.active) continue;
      float behind = comet.head - i;
      if (behind >= -1.3f && behind <= 20.0f)
        level += comet.power * (behind < 0 ? expf(behind * 2.5f) : expf(-behind / 5.0f));
    }
    float perLed = brightness * channel.gain * constrain(level, 0.0f, 1.0f);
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

void renderColorStack(Adafruit_NeoPixel &strip, bool reverse, uint32_t elapsed,
                      uint8_t channel) {
  // Nine broad blocks travel from the top into a bottom-up stack.
  static const Color palettes[4][4] = {
    {{255, 39, 94}, {255, 153, 36}, {34, 222, 202}, {121, 89, 255}},
    {{54, 218, 255}, {233, 65, 255}, {255, 207, 62}, {48, 239, 137}},
    {{246, 82, 71}, {91, 117, 255}, {255, 69, 180}, {74, 230, 171}},
    {{140, 93, 255}, {255, 100, 51}, {61, 226, 255}, {232, 240, 74}}
  };
  constexpr uint32_t kCycleMs = 12000;
  constexpr uint32_t kBuildMs = 9000;
  uint32_t cycle = elapsed / kCycleMs;
  uint32_t phase = elapsed % kCycleMs;
  uint8_t settled = phase < kBuildMs ? phase / 1000 : 9;
  float travel = (phase % 1000) / 1000.0f;
  float dissolve = phase < kBuildMs ? 1.0f :
      constrain(1.0f - (phase - kBuildMs) / 3000.0f, 0.0f, 1.0f);
  const Color *palette = palettes[cycle % 4];
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float position = (i + 0.5f) / float(kLedCount);
    uint8_t block = uint8_t(position * 9.0f);
    Color color = palette[(block + channel * 2) % 4];
    float strength = block < settled ? dissolve : 0.0f;
    if (phase < kBuildMs) {
      float target = (settled + 0.5f) / 9.0f;
      float center = 1.05f + (target - 1.05f) * travel;
      float edge = (0.063f - fabsf(position - center)) * 50.0f;
      if (edge > 0.0f) {
        strength = constrain(edge, 0.0f, 1.0f);
        color = palette[(settled + channel * 2) % 4];
      }
    }
    effectPixel(strip, i, reverse, color, strength * 0.9f);
  }
}

void renderNeonElevator(Adafruit_NeoPixel &strip, bool reverse, uint32_t elapsed,
                        uint8_t channel) {
  static const Color palettes[4][2] = {
    {{255, 33, 160}, {24, 232, 255}},
    {{255, 184, 33}, {88, 68, 255}},
    {{48, 246, 142}, {246, 45, 208}},
    {{253, 77, 65}, {45, 179, 255}}
  };
  constexpr uint32_t kPaletteMs = 18000;
  uint32_t cycle = elapsed / kPaletteMs;
  uint32_t inCycle = elapsed % kPaletteMs;
  float change = constrain((inCycle - 15000.0f) / 3000.0f, 0.0f, 1.0f);
  change = change * change * (3.0f - 2.0f * change);
  Color first = mixColor(palettes[cycle % 4][0], palettes[(cycle + 1) % 4][0], change);
  Color second = mixColor(palettes[cycle % 4][1], palettes[(cycle + 1) % 4][1], change);
  // Sine displacement reverses direction smoothly; channel B moves opposite A.
  float shift = 0.65f * sinf((elapsed % 36000) * (2.0f * PI / 18000.0f));
  if (channel) shift = -shift;
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float position = (i + 0.5f) / float(kLedCount);
    float band = 0.5f + 0.5f * sinf(2.0f * PI * (1.55f * position + shift));
    effectPixel(strip, i, reverse, mixColor(first, second, band), 0.9f);
  }
}

void renderLiquidAurora(Adafruit_NeoPixel &strip, bool reverse, uint32_t elapsed,
                        uint8_t channel) {
  static const Color clouds[4] = {
    {33, 242, 207}, {151, 69, 255}, {43, 110, 255}, {255, 81, 176}
  };
  float seconds = elapsed * 0.001f - channel * 1.4f;
  float centers[4] = {
    0.28f + 0.23f * sinf(seconds * 0.29f),
    0.70f + 0.20f * sinf(seconds * 0.21f + 1.7f),
    0.48f + 0.33f * sinf(seconds * 0.16f + 3.1f),
    0.52f + 0.28f * sinf(seconds * 0.24f + 4.8f)
  };
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float position = (i + 0.5f) / float(kLedCount);
    float red = 1.2f, green = 3.0f, blue = 12.0f, weight = 0.12f;
    for (uint8_t j = 0; j < 4; ++j) {
      float spread = (position - centers[j]) / (j & 1 ? 0.28f : 0.23f);
      float cloud = expf(-spread * spread) * (j == 3 ? 0.7f : 1.0f);
      weight += cloud;
      red += clouds[j].r * cloud;
      green += clouds[j].g * cloud;
      blue += clouds[j].b * cloud;
    }
    Color color = {uint8_t(constrain(red / weight, 0.0f, 255.0f)),
                   uint8_t(constrain(green / weight, 0.0f, 255.0f)),
                   uint8_t(constrain(blue / weight, 0.0f, 255.0f))};
    effectPixel(strip, i, reverse, color, constrain(0.23f + weight * 0.45f, 0.0f, 0.9f));
  }
}

void renderCenterBloom(Adafruit_NeoPixel &strip, bool reverse, uint32_t elapsed,
                       uint8_t channel) {
  static const Color pulseColors[5] = {
    {255, 62, 145}, {48, 211, 255}, {255, 157, 52},
    {129, 83, 255}, {49, 243, 183}
  };
  constexpr uint32_t kPulseMs = 2500;
  uint32_t pulseIndex = elapsed / kPulseMs;
  uint8_t slot = pulseIndex % 5;
  bool active = slot == 4 || (slot % 2) == channel;
  float progress = (elapsed % kPulseMs) / float(kPulseMs);
  float radius = progress * 1.18f;
  float envelope = constrain((1.0f - progress) / 0.25f, 0.0f, 1.0f);
  envelope = envelope * envelope * (3.0f - 2.0f * envelope);
  Color color = pulseColors[pulseIndex % 5];
  for (uint16_t i = 0; i < kLedCount; ++i) {
    float position = fabsf(2.0f * (i + 0.5f) / float(kLedCount) - 1.0f);
    float distance = position - radius;
    float wave = distance < 0.0f ? expf(distance / 0.22f) :
        expf(-distance * distance / 0.020f);
    effectPixel(strip, i, reverse, color, active ? (0.04f + 0.9f * wave) * envelope : 0.0f);
  }
}

void render(uint32_t now, float dt, const PollData &data) {
  if (activeMode == Mode::Wikipedia) {
    bool live = data.valid && now - data.receivedAt < 8000 && data.feedLive;
    updateChannel(channelA, stripA, activeA, live ? data.human : 0, live, false, now, dt);
    updateChannel(channelB, stripB, activeB, live ? data.bot : 0, live, true, now, dt);
  } else if (activeMode == Mode::Solid) {
    fillSolid(stripA, activeA, brightness);
    fillSolid(stripB, activeB, brightness);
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
  } else if (activeMode == Mode::LiquidAurora) {
    uint32_t elapsed = now - modeStarted;
    renderLiquidAurora(stripA, false, elapsed, 0);
    renderLiquidAurora(stripB, false, elapsed, 1);
  } else if (activeMode == Mode::CenterBloom) {
    uint32_t elapsed = now - modeStarted;
    renderCenterBloom(stripA, false, elapsed, 0);
    renderCenterBloom(stripB, false, elapsed, 1);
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
  PollData data;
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
