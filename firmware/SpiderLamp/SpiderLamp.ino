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
#include "wikimedia_ca.h"
#include "web_assets.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#warning "Using placeholder settings; copy secrets.example.h to secrets.h before upload."
#endif

namespace {
constexpr uint8_t kLedCount = 72;
constexpr uint8_t kPinA = 27;
constexpr uint8_t kPinB = 33;
constexpr uint8_t kButtonPin = 32;
constexpr uint32_t kFrameMs = 33;
constexpr uint32_t kWindowMs = 5000;
constexpr uint32_t kConnectMs = 10000;
constexpr uint32_t kReconnectMs = 5000;
constexpr uint32_t kStreamIdleMs = 45000;
constexpr uint32_t kTestMs = 20000;
constexpr size_t kMaxEvent = 6144;
constexpr uint8_t kMaxComets = 12;

enum class Mode : uint8_t { Wikipedia, Solid, Fade, Identify };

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
  }
  return "wikipedia";
}

bool parseMode(const char *s, Mode &out) {
  if (!s) return false;
  if (!strcmp(s, "wikipedia")) out = Mode::Wikipedia;
  else if (!strcmp(s, "solid")) out = Mode::Solid;
  else if (!strcmp(s, "fade")) out = Mode::Fade;
  else if (!strcmp(s, "identify")) out = Mode::Identify;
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
  prefs.putUChar("mode", static_cast<uint8_t>(activeMode));
  prefs.putUInt("colorA", (uint32_t(activeA.r) << 16) | (uint32_t(activeA.g) << 8) | activeA.b);
  prefs.putUInt("colorB", (uint32_t(activeB.r) << 16) | (uint32_t(activeB.g) << 8) | activeB.b);
  prefs.putFloat("bright", brightness);
}

void restoreSelection() {
  String id = prefs.getString("cmd", "");
  strlcpy(appliedCommandId, id.c_str(), sizeof(appliedCommandId));
  uint8_t mode = prefs.getUChar("mode", 0);
  if (mode <= static_cast<uint8_t>(Mode::Identify)) activeMode = static_cast<Mode>(mode);
  uint32_t a = prefs.getUInt("colorA", 0xFF9A24);
  uint32_t b = prefs.getUInt("colorB", 0x9B59FF);
  activeA = {uint8_t(a >> 16), uint8_t(a >> 8), uint8_t(a)};
  activeB = {uint8_t(b >> 16), uint8_t(b >> 8), uint8_t(b)};
  brightness = constrain(prefs.getFloat("bright", 0.12f), 0.0f, 0.25f);
}

void applyCommand(const PollData &data) {
  if (!data.commandId[0] || !strcmp(data.commandId, appliedCommandId)) return;
  activeMode = data.mode;
  activeA = data.colorA;
  activeB = data.colorB;
  brightness = data.brightness;
  strlcpy(appliedCommandId, data.commandId, sizeof(appliedCommandId));
  modeStarted = millis();
  saveSelection();
  publishSelection();
  Serial.printf("Command %s, mode %s\n", appliedCommandId, modeName(activeMode));
}

void handleButton(uint32_t now) {
  static bool raw = HIGH, stable = HIGH;
  static uint32_t changedAt = 0;
  bool reading = digitalRead(kButtonPin);
  if (reading != raw) { raw = reading; changedAt = now; }
  if (reading != stable && now - changedAt >= 35) {
    stable = reading;
    if (stable == LOW) {
      if (activeMode == Mode::Wikipedia) activeMode = Mode::Solid;
      else if (activeMode == Mode::Solid) activeMode = Mode::Fade;
      else activeMode = Mode::Wikipedia;
      modeStarted = now;
      saveSelection();
      publishSelection();
      Serial.printf("Button mode %s\n", modeName(activeMode));
    }
  }
}

uint8_t scale8(uint8_t base, float level) {
  return uint8_t(constrain(lroundf(base * constrain(level, 0.0f, 0.25f)), 0L, 255L));
}

void fillSolid(Adafruit_NeoPixel &strip, Color color, float level) {
  uint32_t packed = strip.Color(scale8(color.r, level), scale8(color.g, level), scale8(color.b, level));
  strip.fill(packed);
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
  for (uint8_t i = 0; i < kLedCount; ++i) {
    float level = 0.0f;
    for (Comet &comet : channel.comets) {
      if (!comet.active) continue;
      float behind = comet.head - i;
      if (behind >= -1.3f && behind <= 20.0f)
        level += comet.power * (behind < 0 ? expf(behind * 2.5f) : expf(-behind / 5.0f));
    }
    float perLed = brightness * channel.gain * constrain(level, 0.0f, 1.0f);
    uint8_t physical = reverse ? kLedCount - 1 - i : i;
    strip.setPixelColor(physical, scale8(color.r, perLed), scale8(color.g, perLed), scale8(color.b, perLed));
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
  } else {
    uint32_t elapsed = (now - modeStarted) % 4200;
    if (elapsed < 1500) {
      fillSolid(stripA, {255, 0, 0}, 0.06f);
      fillSolid(stripB, {0, 0, 255}, 0.06f);
    } else {
      stripA.clear(); stripB.clear();
      uint8_t position = ((elapsed - 1500) / 37) % kLedCount;
      stripA.setPixelColor(position, stripA.Color(18, 0, 0));
      stripB.setPixelColor(kLedCount - 1 - position, stripB.Color(0, 0, 18));
    }
  }
  stripA.show();
  stripB.show();
}


#include "network_site.h"
}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(kButtonPin, INPUT_PULLUP);
  stripA.begin(); stripB.begin();
  stripA.clear(); stripB.clear();
  stripA.show(); stripB.show();
  prefs.begin("spiderlamp", false);
  restoreSelection();
  modeStarted = millis();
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
