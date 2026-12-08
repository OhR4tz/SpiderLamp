# SpiderLamp

SpiderLamp drives two lamps from an Adafruit Feather ESP32 V2. Each lamp has two daisy-chained 67-pixel strips: 134 lamp pixels displaying 67 mirrored positions, preceded by one effect-mirroring sacrificial pixel (135 pixels per output). The Feather connects directly to Wi‑Fi, reads Wikimedia’s recent-change SSE stream over verified TLS, and serves its controls locally. There is no required server, cloud host, or Node runtime on the lamp or on the operator’s computer.

## Hardware and behavior

- Strip A uses GPIO 27 and amber; strip B uses GPIO 33 and violet. Strip B is rendered in the opposite direction. GPIO 32 is an active-low `INPUT_PULLUP` button.
- In Wikipedia mode, namespace-0 edits from real `*.wikipedia.org` hosts are counted in independent five-second windows. `bot: true` is the bot channel; false or missing is the human channel. This is an edit classification, not proof of human identity.
- Every boot starts in Wikipedia mode. A short button tap cycles Wikipedia -> Stack -> Ratchet -> Acid Scan -> Broken Signal -> Warehouse Sparks -> Fade -> Wikipedia. Counts cannot override a local selection; only a new website command can.
- Double-press the button to enter brightness adjustment, then single-press to add 10 percentage points per press, capped at 100%; the following press wraps to 10%. Double-press again to exit and resume effect selection. Single presses wait about 350 ms to distinguish double presses. Double presses do not change effects or brightness, and holding no longer ramps brightness. Brightness saves after each adjustment; the adjustment state resets to effect selection on boot. The page shows the active button state, and the onboard NeoPixel is disabled.
- Each lamp maps its own last-five-second count to an eased logarithmic activity level, capped at 150 edits per window. Activity increases head speed from 12 to 33 pixels/second and spawn rate from 0.035 to 1.685 comets/second. New comets also receive higher intensity (0.65 to 1.0), within the configured brightness cap. Colors remain amber for human edits and violet for bots.
- Counts drive moving comets with eased speed, soft entrances and long tails. The last valid activity snapshot is retained during concurrent updates to avoid one-frame fades. Brightness is intentionally limited to 12% by default and 100% maximum.
- The standalone patterns work without Wi-Fi. Stack builds blocks on the beat and drains them in a cascade. Ratchet runs interlocking sixteenth-note chases; Acid Scan uses narrow beams with pale cores and colored trails. Broken Signal crossfades fractured cyan, magenta, amber, violet, and mint blocks with ghost trails. Warehouse Sparks trades scattered neon clusters between lamps with soft attacks and fading tails. These patterns use a free-running 132 BPM internal clock, not audio or beat detection. Busy patterns may make existing electrical glitches less conspicuous, but do not correct them.
- The onboard NeoPixel is disabled: its data pin stays low and its power-enable pin is held low. Each external sacrificial pixel copies the first visible pixel of its lamp, with the same brightness and effect timing.
- The dashboard shows the latest title and link for each class. Events are deduplicated, oversized events (over 6 KiB) are discarded, and displayed titles are bounded. A feed outage leaves the lamp fading out while local controls remain available.
- The local page also shows the EventStreams endpoint, current connection stage, last HTTP response, last signal age, reconnects, received/qualifying event totals, parse errors, Wi-Fi network/signal, controller IP, clock synchronization, and last stream error. Controller poll failures clear the displayed live values rather than leaving them looking connected.
- The website also retains `fade` (30-second color crossfade) and `identify` (red/blue identification animation). Fade is included in the button cycle; pressing the button from Fade or Identify returns to Wikipedia. User colors apply to Wikipedia and Fade; standalone patterns use their own colors. Redline, Solid, and Color Cycle have been removed.
- Adjust `kLedCount` in `firmware/SpiderLamp/hardware_config.h` if the strip length changes; the lamp frame is twice that value; each output adds `kLeadingPixelCount` sacrificial pixels (currently one). `kReverseSecondStrip` defaults to true for a U-shaped installation; set it false if the second strip's pixel order runs in the same physical direction as the first. Tempo is configured there too. The API mode IDs `elevator` and `bloom` select Ratchet and Acid Scan.

The LED output uses dedicated SPI2/SPI3 peripherals with DMA on GPIO 27 and GPIO 33. Each complete GRB frame is encoded before transmission, with reset padding at both ends, and fits within one DMA descriptor. This avoids the interrupt-driven RMT refill path implicated by the offline comparison. Adafruit NeoPixel remains a color-buffer dependency; its `show()` function is not used. No clock or chip-select wiring is required. The local connection log reports driver readiness, transmitted frame totals, and errors for each output.

## Firmware setup and upload

1. In `firmware/SpiderLamp`, copy `secrets.example.h` to `secrets.h` only if `secrets.h` does not already exist, then configure the profiles you intend to use. The home profile may remain blank until needed. The Berkeley-IoT profile uses its per-device PSK and no username. Keep `secrets.h` uncommitted. Optionally enable the control AP with a 12–63 character password.
2. In Arduino IDE select **Adafruit Feather ESP32 V2** (Espressif `esp32` core; tested with core 4.0.0). Install **Adafruit NeoPixel** and **ArduinoJson 7.4.3**. Open `SpiderLamp.ino` and upload.
3. Open Serial Monitor at 115200. The lamp tries the last successful profile and the alternate profile, with bounded attempts. It needs NTP time before TLS; the Wikimedia CA root is bundled and certificate verification remains enabled.

The firmware starts its local site when networking is initialized and advertises `http://spiderlamp.local` after a station connection; use the printed IP if mDNS is unavailable. If client isolation prevents access, enable the optional AP, join `SpiderLamp-Control`, and open `http://192.168.4.1` (the AP can serve the site even while the station is not connected). The AP is only a local control path; the station connection still supplies the Wikimedia stream.

The site is intended for the local LAN. Do not expose it through port forwarding or a WAN proxy. `GET /api/state` is public on that LAN; `POST /api/command` and `POST /api/test/counts` are also open to devices on the local network; there is no operator-token lock. Test counts are bounded and expire after 20 seconds; no telemetry or external device polling is implemented.

## Wiring and power

Each lamp uses this data path:

```text
Feather GPIO 27 (A) or GPIO 33 (B) -> sacrificial pixel DIN
sacrificial pixel DOUT -> first strip DIN
first strip DOUT -> second strip DIN
second strip DOUT -> disconnected
```

Both strips' +5V and ground remain connected directly to the common supply. Factory wires at opposite ends of a strip are not interchangeable: one end is DIN and the other is DOUT. Never tie DOUT into the controller's shared input wire. A half connected through DOUT cannot be fixed by changing the pixel count in software. Disconnect wall power and USB before soldering.

Use the existing Mean Well LRS-100-5 supply for both lamps, with a common ground; each lamp is fed directly from the supply. The supply also feeds the Feather USB pin through a 1N5817 diode with its stripe toward the Feather. For USB programming, disconnect the LRS wall input before connecting USB-C; disconnect USB before restoring wall power. This diode arrangement is not a guarantee of power isolation. A direct 3.3 V data line over a long run may flicker; Adafruit recommends a 74AHCT125 level shifter, a 300–500 Ω resistor near each strip’s data input, and a 500–1000 µF capacitor if those protections are absent.

## Local development checks

For controls at **http://localhost:4173**, run `npm start` from this folder while the computer and Feather are on the same Wi-Fi. This optional loopback-only server serves Pulse and forwards its API requests to `http://spiderlamp.local`; the Feather still consumes Wikipedia and animates independently. To use the Feather's IP instead, run `npm start -- http://10.0.0.129` with its current address. Ctrl+C stops the local server. The page remains directly available on the Feather without this process.

Node is only needed for optional dashboard checks, or regenerating the embedded page (`npm run embed:web`); `web_assets.h` is committed for Arduino IDE-only uploads. With Node 24 or newer, run:

```text
npm test
```

The tests exercise real page element IDs, effect commands, same-revision local mode changes, live brightness, connection diagnostics, stale-feed status, and controller disconnects. Desktop and phone layout checks use a temporary local preview with sample data, not the lamp. Hardware verification is separate: smoother animation cannot repair wrong-end wiring or electrical signal glitches.

Further manual checks are in [docs/testing.md](docs/testing.md). Wikimedia’s stream protocol is documented in the [EventStreams HTTP Service documentation](https://wikitech.wikimedia.org/wiki/Event_Platform/EventStreams_HTTP_Service); Wi‑Fi onboarding details are in [Berkeley’s service article](https://berkeley.service-now.com/kb_view.do?sysparm_article=KB0014403), and NeoPixel electrical guidance is in [Adafruit’s guide](https://learn.adafruit.com/adafruit-neopixel-uberguide/best-practices).
