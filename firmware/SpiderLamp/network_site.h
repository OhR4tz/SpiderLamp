// Included by SpiderLamp.ino after renderer state and helpers are defined.

bool clockReady() { return time(nullptr) > 1700000000; }

uint64_t wallTimeMs() {
  if (!clockReady()) return 0;
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return uint64_t(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

void colorText(Color c, char out[8]) {
  snprintf(out, 8, "#%02X%02X%02X", c.r, c.g, c.b);
}

SelectionView currentSelection() {
  SelectionView view;
  xSemaphoreTake(selectionMutex, portMAX_DELAY);
  view = selectionView;
  xSemaphoreGive(selectionMutex);
  return view;
}

void sendJson(int code, const JsonDocument &doc) {
  String body;
  serializeJson(doc, body);
  server.send(code, "application/json", body);
}

void sendError(int code, const char *message) {
  JsonDocument doc;
  doc["error"] = message;
  sendJson(code, doc);
}

void fillCommandJson(JsonObject obj, const SelectionView &selection) {
  char a[8], b[8];
  colorText(selection.a, a);
  colorText(selection.b, b);
  obj["id"] = selection.id;
  obj["mode"] = modeName(selection.mode);
  obj["colorA"] = a;
  obj["colorB"] = b;
  obj["brightness"] = selection.level;
  obj["brightnessEditing"] = selection.brightnessEditing;
}

void handleState() {
  PollData state;
  TestState test;
  xSemaphoreTake(mailboxMutex, portMAX_DELAY);
  state = mailbox;
  test = testState;
  if (test.active && millis() - test.startedAt >= kTestMs) {
    testState.active = false;
    test.active = false;
  }
  xSemaphoreGive(mailboxMutex);
  SelectionView selection = currentSelection();
  uint32_t now = millis();
  bool testActive = test.active;
  bool freshSnapshot = state.valid && now - state.receivedAt <= 1500;
  bool feedLive = state.feedLive && freshSnapshot;
  JsonDocument doc;
  doc["schemaVersion"] = 1;
  doc["serverTimeMs"] = wallTimeMs();
  doc["windowMs"] = kWindowMs;
  doc["windowBasis"] = "arrival";
  doc["feed"]["maxSourceAgeMs"] = kMaxSourceAgeMs;
  doc["feed"]["connected"] = state.streamConnected && freshSnapshot;
  doc["feed"]["stale"] = !feedLive;
  doc["feed"]["endpoint"] = "https://stream.wikimedia.org/v2/stream/recentchange";
  doc["feed"]["status"] = freshSnapshot || !state.streamConnected ? state.status : "status-delayed";
  doc["feed"]["httpStatus"] = state.httpStatus;
  doc["feed"]["attempts"] = state.connectionAttempts;
  doc["feed"]["reconnects"] = state.connectionAttempts ? state.connectionAttempts - 1 : 0;
  doc["feed"]["eventsReceived"] = state.eventsReceived;
  doc["feed"]["qualifyingEvents"] = state.qualifyingEvents;
  doc["feed"]["parseErrors"] = state.parseErrors;
  doc["feed"]["staleEdits"] = state.staleEdits;
  uint64_t wallNow = wallTimeMs();
  if (state.newestSourceTimeMs && wallNow)
    doc["feed"]["sourceAgeMs"] = wallNow > state.newestSourceTimeMs ? wallNow - state.newestSourceTimeMs : 0;
  else doc["feed"]["sourceAgeMs"] = nullptr;
  doc["feed"]["lastError"] = state.lastError;
  if (state.lastByteAt) doc["feed"]["lastSignalAgeMs"] = now - state.lastByteAt;
  else doc["feed"]["lastSignalAgeMs"] = nullptr;
  if (state.lastEventAt) doc["feed"]["lastEventAtMs"] = state.lastEventAt;
  else doc["feed"]["lastEventAtMs"] = nullptr;
  doc["activity"]["human"] = testActive ? test.human : state.human;
  doc["activity"]["bot"] = testActive ? test.bot : state.bot;
  if (!testActive && state.humanTitle[0]) {
    JsonObject human = doc["latest"]["human"].to<JsonObject>();
    human["title"] = state.humanTitle;
    human["url"] = state.humanUrl;
    human["timestampMs"] = state.humanTimeMs;
  } else doc["latest"]["human"] = nullptr;
  if (!testActive && state.botTitle[0]) {
    JsonObject bot = doc["latest"]["bot"].to<JsonObject>();
    bot["title"] = state.botTitle;
    bot["url"] = state.botUrl;
    bot["timestampMs"] = state.botTimeMs;
  } else doc["latest"]["bot"] = nullptr;
  fillCommandJson(doc["command"].to<JsonObject>(), selection);
  doc["testing"]["active"] = testActive;
  if (testActive && clockReady()) doc["testing"]["expiresAtMs"] = wallTimeMs() + (kTestMs - (now - test.startedAt));
  else doc["testing"]["expiresAtMs"] = nullptr;
  doc["device"]["rssi"] = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
  doc["device"]["ip"] = WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "";
  doc["device"]["wifiConnected"] = WiFi.status() == WL_CONNECTED;
  doc["device"]["network"] = WiFi.status() == WL_CONNECTED ? WiFi.SSID() : "";
  doc["device"]["clockSynchronized"] = state.clockSynchronized;
  doc["device"]["uptimeMs"] = now;
  doc["device"]["freeHeap"] = ESP.getFreeHeap();
  doc["device"]["pixelsPerSide"] = kLedCount;
  doc["device"]["pixelsPerLamp"] = kPhysicalPixelCount;
  doc["device"]["pixelsPerOutput"] = kOutputPixelCount;
  doc["device"]["leadingPixels"] = kLeadingPixelCount;
  doc["device"]["onboardPixelEnabled"] = false;
  doc["device"]["ledDriver"] = "spi-dma";
  doc["device"]["ledOutputReady"] = outputA.ready() && outputB.ready();
  doc["device"]["ledFramesA"] = outputA.frames();
  doc["device"]["ledFramesB"] = outputB.frames();
  doc["device"]["ledErrorsA"] = outputA.errors();
  doc["device"]["ledErrorsB"] = outputB.errors();
  doc["device"]["secondStripReversed"] = kReverseSecondStrip;
  doc["device"]["effectBpm"] = kEffectBpm;
  sendJson(200, doc);
}

void handleCommand() {
  String body = server.arg("plain");
  if (body.length() > 512) { sendError(413, "body too large"); return; }
  JsonDocument doc;
  if (deserializeJson(doc, body)) { sendError(400, "invalid JSON"); return; }
  SelectionView selected = currentSelection();
  if (!parseMode(doc["mode"].as<const char *>(), selected.mode)) {
    sendError(400, "invalid mode"); return;
  }
  if (!doc["colorA"].isNull() && !parseColor(doc["colorA"].as<const char *>(), selected.a)) {
    sendError(400, "invalid colorA"); return;
  }
  if (!doc["colorB"].isNull() && !parseColor(doc["colorB"].as<const char *>(), selected.b)) {
    sendError(400, "invalid colorB"); return;
  }
  if (!doc["brightness"].isNull()) {
    JsonVariant value = doc["brightness"];
    if (!value.is<float>() && !value.is<double>() && !value.is<int>()) {
      sendError(400, "invalid brightness"); return;
    }
    selected.level = value.as<float>();
    if (!isfinite(selected.level) || selected.level < 0 || selected.level > kBrightnessMax) {
      sendError(400, "brightness out of range"); return;
    }
  }
  snprintf(selected.id, sizeof(selected.id), "web-%08lx-%08lx",
           static_cast<unsigned long>(millis()), static_cast<unsigned long>(esp_random()));
  xSemaphoreTake(mailboxMutex, portMAX_DELAY);
  strlcpy(mailbox.commandId, selected.id, sizeof(mailbox.commandId));
  mailbox.mode = selected.mode;
  mailbox.colorA = selected.a;
  mailbox.colorB = selected.b;
  mailbox.brightness = selected.level;
  xSemaphoreGive(mailboxMutex);
  JsonDocument result;
  fillCommandJson(result["command"].to<JsonObject>(), selected);
  sendJson(202, result);
}

void handleTestCounts() {
  String body = server.arg("plain");
  if (body.length() > 256) { sendError(413, "body too large"); return; }
  JsonDocument doc;
  if (deserializeJson(doc, body)) { sendError(400, "invalid JSON"); return; }
  JsonVariant h = doc["human"], b = doc["bot"];
  if (!h.is<uint16_t>() || !b.is<uint16_t>() || h.as<uint16_t>() > 2000 || b.as<uint16_t>() > 2000) {
    sendError(400, "counts must be integers from 0 to 2000"); return;
  }
  xSemaphoreTake(mailboxMutex, portMAX_DELAY);
  testState = {true, millis(), h.as<uint16_t>(), b.as<uint16_t>()};
  xSemaphoreGive(mailboxMutex);
  JsonDocument result;
  result["testing"]["active"] = true;
  result["testing"]["durationMs"] = kTestMs;
  sendJson(200, result);
}

void configureSite() {
  server.on("/", HTTP_GET, []() { server.send_P(200, "text/html; charset=utf-8", WEB_HTML); });
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/command", HTTP_POST, handleCommand);
  server.on("/api/test/counts", HTTP_POST, handleTestCounts);
  server.onNotFound([]() { sendError(404, "not found"); });
}

void webTask(void *) {
  xSemaphoreTake(wifiReady, portMAX_DELAY);
  server.begin();
  for (;;) {
    server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

uint16_t countWindow(Bucket *series, uint32_t now) {
  uint32_t currentSlot = now / 100;
  uint32_t total = 0;
  for (Bucket *p = series; p < series + 50; ++p) {
    if (currentSlot - p->slot < 50) total += p->count;
  }
  return min(total, uint32_t(65535));
}

void addCount(uint8_t kind, uint32_t now) {
  uint32_t slot = now / 100;
  Bucket &bucket = buckets[kind][slot % 50];
  if (bucket.slot != slot) { bucket.slot = slot; bucket.count = 0; }
  if (bucket.count < 65535) ++bucket.count;
}

bool newEventId(const char *id) {
  if (!id || !id[0]) return false;
  uint32_t hash = 2166136261u;
  for (const unsigned char *p = reinterpret_cast<const unsigned char *>(id); *p; ++p)
    hash = (hash ^ *p) * 16777619u;
  if (!hash) hash = 1;
  for (uint32_t seen : seenHashes) if (seen == hash) return false;
  seenHashes[seenNext++ % 128] = hash;
  return true;
}

bool wikipediaHost(const char *host) {
  if (!host) return false;
  size_t n = strlen(host);
  const char suffix[] = ".wikipedia.org";
  size_t m = strlen(suffix);
  return n > m && n < 80 && !strcmp(host + n - m, suffix) &&
         strcmp(host, "test.wikipedia.org") && strcmp(host, "test2.wikipedia.org") &&
         strcmp(host, "www.wikipedia.org");
}

void buildArticleUrl(const char *host, const char *title, const char *uri, char out[257]) {
  String prefix = String("https://") + host + "/";
  if (uri && !strncmp(uri, prefix.c_str(), prefix.length()) && strlen(uri) < 257) {
    strlcpy(out, uri, 257);
    return;
  }
  String built = prefix + "wiki/";
  for (const uint8_t *p = reinterpret_cast<const uint8_t *>(title); *p; ++p) {
    uint8_t c = *p;
    if (c == ' ') built += '_';
    else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
             (c >= '0' && c <= '9') || c == '-' || c == '_' ||
             c == '.' || c == '~') built += char(c);
    else {
      char hex[4];
      snprintf(hex, sizeof(hex), "%%%02X", c);
      built += hex;
    }
    if (built.length() >= 257) { out[0] = 0; return; }
  }
  strlcpy(out, built.c_str(), 257);
}

void consumeEvent(const char *json, PollData &state) {
  JsonDocument doc;
  if (deserializeJson(doc, json, DeserializationOption::NestingLimit(8))) {
    ++state.parseErrors;
    return;
  }
  ++state.eventsReceived;
  uint64_t wallNow = wallTimeMs();
  if (doc["timestamp"].is<uint32_t>()) {
    uint64_t sourceTime = uint64_t(doc["timestamp"].as<uint32_t>()) * 1000;
    if (sourceTime <= wallNow + 1000 && sourceTime > state.newestSourceTimeMs)
      state.newestSourceTimeMs = sourceTime;
  }
  const char *host = doc["server_name"].as<const char *>();
  const char *domain = doc["meta"]["domain"].as<const char *>();
  JsonVariant ns = doc["namespace"];
  if (!wikipediaHost(host) || !domain || strcmp(host, domain) ||
      !ns.is<int>() || ns.as<int>() != 0 ||
      strcmp(doc["type"] | "", "edit")) return;
  JsonVariant bot = doc["bot"];
  if (!bot.isNull() && !bot.is<bool>()) return;
  JsonVariant timestamp = doc["timestamp"];
  if (!timestamp.is<uint32_t>()) return;
  uint32_t seconds = timestamp.as<uint32_t>();
  int64_t age = int64_t(time(nullptr)) - seconds;
  if (age < -1 || age >= int64_t(kMaxSourceAgeMs / 1000)) { ++state.staleEdits; return; }
  const char *title = doc["title"].as<const char *>();
  if (!title || !title[0]) return;
  if (!newEventId(doc["meta"]["id"].as<const char *>())) return;
  uint8_t kind = bot.is<bool>() && bot.as<bool>() ? 1 : 0;
  uint32_t now = millis();
  // Count fresh arrivals over five seconds; transport latency is not the window.
  // Preserve the original event timestamp for the displayed article.
  addCount(kind, now);
  ++state.qualifyingEvents;
  const char *uri = doc["meta"]["uri"].as<const char *>();
  char *destTitle = kind ? state.botTitle : state.humanTitle;
  char *destUrl = kind ? state.botUrl : state.humanUrl;
  size_t n = strlen(title);
  if (n >= 257) {
    n = 256;
    while (n > 0 && (uint8_t(title[n]) & 0xC0) == 0x80) --n;
  }
  memcpy(destTitle, title, n);
  destTitle[n] = 0;
  buildArticleUrl(host, title, uri, destUrl);
  if (kind) state.botTimeMs = uint64_t(seconds) * 1000;
  else state.humanTimeMs = uint64_t(seconds) * 1000;
}

// The Wikimedia SSE endpoint currently responds to HTTP/1.0 without chunked
// transfer encoding. Reject an unsupported response instead of parsing chunks
// as events if that changes.
bool readSseHeaders(WiFiClientSecure &stream, int &httpStatus) {
  char line[512];
  size_t used = 0;
  bool statusOk = false, first = true, sseType = false, chunked = false;
  uint32_t deadline = millis() + 8000;
  while (int32_t(millis() - deadline) < 0) {
    if (!stream.available()) {
      if (!stream.connected()) return false;
      vTaskDelay(pdMS_TO_TICKS(2));
      continue;
    }
    char c = char(stream.read());
    if (c == '\r') continue;
    if (c != '\n') {
      if (used + 1 >= sizeof(line)) return false;
      line[used++] = c;
      continue;
    }
    line[used] = 0;
    if (first) {
      sscanf(line, "HTTP/%*s %d", &httpStatus);
      statusOk = httpStatus == 200;
      first = false;
    }
    else if (!used) return statusOk && sseType && !chunked;
    else {
      if (!strncasecmp(line, "Content-Type:", 13) && strstr(line, "text/event-stream")) sseType = true;
      if (!strncasecmp(line, "Transfer-Encoding:", 18) && strstr(line, "chunked")) chunked = true;
    }
    used = 0;
  }
  return false;
}

void publishFeed(PollData &state, bool connected) {
  uint32_t now = millis();
  state.valid = true;
  state.feedLive = connected;
  state.receivedAt = now;
  state.human = countWindow(buckets[0], now);
  state.bot = countWindow(buckets[1], now);
  xSemaphoreTake(mailboxMutex, portMAX_DELAY);
  // Preserve the latest site command, which the renderer applies by revision.
  strlcpy(state.commandId, mailbox.commandId, sizeof(state.commandId));
  state.mode = mailbox.mode;
  state.colorA = mailbox.colorA;
  state.colorB = mailbox.colorB;
  state.brightness = mailbox.brightness;
  mailbox = state;
  xSemaphoreGive(mailboxMutex);
}

void networkTask(void *) {
  Preferences netPrefs;
  netPrefs.begin("spiderlamp", false);
  const char *ssid[2] = {WIFI_HOME_SSID, WIFI_BERKELEY_SSID};
  const char *password[2] = {WIFI_HOME_PASSWORD, WIFI_BERKELEY_PASSWORD};
  uint8_t profile = netPrefs.getUChar("network", 0) % 2;
  uint32_t attemptAt = 0, retryAt = 0, lastPublish = 0, lastLog = 0;
  bool connecting = false, wasConnected = false, mdnsStarted = false;
  bool hotspot = CONTROL_AP_ENABLED && strlen(CONTROL_AP_PASSWORD) >= 12;
  WiFi.mode(hotspot ? WIFI_AP_STA : WIFI_STA);
  if (hotspot) {
    WiFi.softAP(CONTROL_AP_SSID, CONTROL_AP_PASSWORD);
    Serial.printf("Control hotspot: %s at %s\n", CONTROL_AP_SSID,
                  WiFi.softAPIP().toString().c_str());
  }
  WiFi.setHostname("SpiderLamp");
  WiFi.setAutoReconnect(false);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  xSemaphoreGive(wifiReady);
  WiFiClientSecure stream;
  stream.setCACert(WIKIMEDIA_ROOT_CA);
  stream.setTimeout(2000);
  stream.setHandshakeTimeout(8);
  bool sseOpen = false, eventOverflow = false;
  uint32_t lastByte = 0, nextSseAttempt = 0, behindSince = 0;
  static char line[kMaxEvent], event[kMaxEvent];
  static uint8_t incoming[2048];
  size_t lineUsed = 0, eventUsed = 0;
  PollData state;
  for (;;) {
    uint32_t now = millis();
    bool wifi = WiFi.status() == WL_CONNECTED;
    if (wifi && !wasConnected) {
      wasConnected = true; connecting = false;
      nextSseAttempt = now;
      netPrefs.putUChar("network", profile);
      Serial.printf("Wi-Fi connected: %s; IP %s; RSSI %d\n", ssid[profile],
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
      if (!mdnsStarted) mdnsStarted = MDNS.begin("spiderlamp");
    }
    if (!wifi && wasConnected) {
      wasConnected = false; retryAt = now; nextSseAttempt = now;
      stream.stop(); sseOpen = false;
      Serial.println("Wi-Fi disconnected");
    }
    if (!wifi) {
      if (connecting && now - attemptAt >= kConnectMs) {
        WiFi.disconnect(false); connecting = false; profile = 1 - profile;
        retryAt = now + (profile == netPrefs.getUChar("network", 0) % 2 ? kReconnectMs : 0);
      }
      if (!connecting && int32_t(now - retryAt) >= 0) {
        if (ssid[profile][0] && password[profile][0]) {
          WiFi.begin(ssid[profile], password[profile]);
          connecting = true; attemptAt = now;
          Serial.printf("Wi-Fi trying: %s\n", ssid[profile]);
        } else { profile = 1 - profile; retryAt = now + kReconnectMs; }
      }
    } else if (clockReady()) {
      if (!sseOpen && int32_t(now - nextSseAttempt) >= 0) {
        stream.stop();
        ++state.connectionAttempts;
        state.httpStatus = 0;
        state.wifiConnected = true;
        state.clockSynchronized = true;
        state.streamConnected = false;
        strlcpy(state.status, "connecting", sizeof(state.status));
        publishFeed(state, false);
        if (stream.connect("stream.wikimedia.org", 443, 3000)) {
          stream.print("GET /v2/stream/recentchange HTTP/1.0\r\n"
                       "Host: stream.wikimedia.org\r\n"
                       "Accept: text/event-stream\r\n"
                       "Accept-Encoding: identity\r\n"
                       "User-Agent: SpiderLamp/1.0 (https://github.com/OhR4tz/SpiderLamp)\r\n"
                       "Connection: close\r\n\r\n");
          sseOpen = readSseHeaders(stream, state.httpStatus);
        }
        if (sseOpen) {
          lastByte = millis(); lineUsed = eventUsed = 0; eventOverflow = false;
          state.newestSourceTimeMs = 0;
          behindSince = 0;
          Serial.println("Wikimedia stream connected");
        } else {
          stream.stop(); nextSseAttempt = millis() + kReconnectMs;
          strlcpy(state.lastError, state.httpStatus ? "Stream HTTP response rejected" : "TLS/connection failed or headers timed out", sizeof(state.lastError));
          Serial.println("Wikimedia stream retrying");
        }
      }
      if (sseOpen) {
        // Drain TLS in blocks rather than doing an available/read pair for
        // every byte. Bound each pass so HTTP and the network idle task run.
        size_t processed = 0;
        uint32_t drainStarted = millis();
        while (processed < 16384 && millis() - drainStarted < 15) {
          int available = stream.available();
          if (available <= 0) break;
          size_t wanted = min(size_t(available), sizeof(incoming));
          int received = stream.read(incoming, wanted);
          if (received <= 0) break;
          lastByte = millis();
          processed += size_t(received);
          for (int byte = 0; byte < received; ++byte) {
            char c = char(incoming[byte]);
            if (c == '\r') continue;
            if (c != '\n') {
              if (lineUsed + 1 < sizeof(line)) line[lineUsed++] = c;
              else eventOverflow = true;
              continue;
            }
            line[lineUsed] = 0;
            if (lineUsed && (line[0] == ':' || !strncmp(line, "data:", 5)))
              state.lastEventAt = wallTimeMs();
            if (!lineUsed) {
              if (!eventOverflow && eventUsed) {
                event[eventUsed] = 0;
                consumeEvent(event, state);
              }
              if (eventOverflow) ++state.parseErrors;
              eventUsed = 0; eventOverflow = false;
            } else if (!eventOverflow && !strncmp(line, "data:", 5)) {
              const char *part = line + 5;
              if (*part == ' ') ++part;
              size_t n = strlen(part);
              if (eventUsed + n + 1 < sizeof(event)) {
                memcpy(event + eventUsed, part, n); eventUsed += n;
                event[eventUsed++] = '\n';
              } else eventOverflow = true;
            }
            lineUsed = 0;
          }
        }
        uint64_t sourceNow = wallTimeMs();
        bool tooFarBehind = state.newestSourceTimeMs && sourceNow &&
            sourceNow >= state.newestSourceTimeMs + kMaxSourceAgeMs;
        if (tooFarBehind) {
          if (!behindSince) behindSince = millis();
        } else behindSince = 0;
        if (behindSince && millis() - behindSince >= 10000) {
          strlcpy(state.lastError, "Source events too old; reconnecting", sizeof(state.lastError));
          stream.stop(); sseOpen = false; nextSseAttempt = millis() + kReconnectMs;
          behindSince = 0;
          Serial.println("Wikimedia stream lagged; reconnecting for fresh events");
        } else if (!stream.connected() || millis() - lastByte > kStreamIdleMs) {
          strlcpy(state.lastError, stream.connected() ? "No stream data within timeout" : "Stream closed; reconnecting", sizeof(state.lastError));
          stream.stop(); sseOpen = false; nextSseAttempt = millis() + kReconnectMs;
          Serial.println("Wikimedia stream ended; reconnecting");
        }
      }
    }
    now = millis();
    if (now - lastPublish >= 100) {
      lastPublish = now;
      state.wifiConnected = wifi;
      state.clockSynchronized = clockReady();
      state.streamConnected = wifi && sseOpen;
      state.lastByteAt = lastByte;
      uint64_t wallNow = wallTimeMs();
      bool sourceFresh = state.newestSourceTimeMs && wallNow &&
          state.newestSourceTimeMs <= wallNow + 1000 &&
          wallNow < state.newestSourceTimeMs + kMaxSourceAgeMs;
      bool sourceDelayed = sourceFresh && wallNow >= state.newestSourceTimeMs + 5000;
      const char *status = !wifi ? "wifi-offline" : !state.clockSynchronized ? "waiting-for-time" :
          sseOpen ? (now - lastByte >= kStreamIdleMs ? "stale" : !sourceFresh ? "catching-up" : sourceDelayed ? "delayed" : "live") : "reconnecting";
      strlcpy(state.status, status, sizeof(state.status));
      publishFeed(state, wifi && sseOpen && now - lastByte < kStreamIdleMs && sourceFresh);
    }
    if (now - lastLog >= 10000) {
      lastLog = now;
      Serial.printf("Feed %s; human %u bot %u; RSSI %d\n", sseOpen ? "live" : "stale",
                    state.human, state.bot, wifi ? WiFi.RSSI() : 0);
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}
