# SpiderLamp

SpiderLamp drives two lamps from an Adafruit Feather ESP32 V2. Each lamp has two daisy-chained 67-pixel strips: 134 physical pixels displaying 67 mirrored positions. The Feather connects directly to Wi‑Fi, reads Wikimedia’s recent-change SSE stream over verified TLS, and serves its controls locally. There is no required server, cloud host, or Node runtime on the lamp or on the operator’s computer.

## Hardware and behavior

- Strip A uses GPIO 27 and amber; strip B uses GPIO 33 and violet. Strip B is rendered in the opposite direction. GPIO 32 is an active-low `INPUT_PULLUP` button.
- In Wikipedia mode, namespace-0 edits from real `*.wikipedia.org` hosts are counted in independent five-second windows. `bot: true` is the bot channel; false or missing is the human channel. This is an edit classification, not proof of human identity.
- Every boot starts in Wikipedia mode. A short button tap cycles Wikipedia ? Stack ? Ratchet ? Acid Scan ? Broken Signal ? Warehouse Sparks ? Wikipedia. Counts cannot override a local selection; only a new website command can.
- Hold the button for 0.6 seconds to adjust lamp brightness. It moves smoothly between 1% and 25%, reversing at the limits (about four seconds end to end). Release to keep and save that level; holding never cycles the effect. The onboard NeoPixel stays at its own fixed dim brightness. The website displays the current lamp level.
- Each lamp maps its own last-five-second count to an eased logarithmic activity level, capped at 150 edits per window. Activity increases head speed from 12 to 33 pixels/second and spawn rate from 0.035 to 1.685 comets/second. New comets also receive higher intensity (0.65 to 1.0), within the configured brightness cap. Colors remain amber for human edits and violet for bots.
- Counts drive moving comets with eased speed, soft entrances and long tails. The last valid activity snapshot is retained during concurrent updates to avoid one-frame fades. Brightness is intentionally limited to 12% by default and 25% maximum.
- The standalone patterns work without Wi-Fi. Stack builds blocks on the beat and drains them in a cascade. Ratchet runs interlocking sixteenth-note chases; Acid Scan uses narrow beams with pale cores and colored trails. Broken Signal crossfades fractured cyan, magenta, amber, violet, and mint blocks with ghost trails. Warehouse Sparks trades scattered neon clusters between lamps with soft attacks and fading tails. These patterns use a free-running 132 BPM internal clock, not audio or beat detection. Busy patterns may make existing electrical glitches less conspicuous, but do not correct them.
- The onboard NeoPixel stays lit and cycles through a rainbow every 16 seconds at about 6% brightness, independently of connectivity, lamp brightness, and the selected effect. Its power-enable pin is asserted at startup.
- The dashboard shows the latest title and link for each class. Events are deduplicated, oversized events (over 6 KiB) are discarded, and displayed titles are bounded. A feed outage leaves the lamp fading out while local controls remain available.
- The local page also shows the EventStreams endpoint, current connection stage, last HTTP response, last signal age, reconnects, received/qualifying event totals, parse errors, Wi-Fi network/signal, controller IP, clock synchronization, and last stream error. Controller poll failures clear the displayed live values rather than leaving them looking connected.
- The website also retains `fade` (30-second color crossfade) and `identify` (red/blue identification animation). Pressing the button from either returns to Wikipedia. User colors apply to Wikipedia and Fade; standalone patterns use their own colors. Redline, Solid, and Color Cycle have been removed.
- Adjust `kLedCount` in `firmware/SpiderLamp/hardware_config.h` if the strip length changes; the physical frame is twice that value. `kReverseSecondStrip` defaults to true for a U-shaped installation; set it false if the second strip's pixel order runs in the same physical direction as the first. Tempo and the onboard indicator are configured there too. The API mode IDs `elevator` and `bloom` select Ratchet and Acid Scan.

## Firmware setup and upload

1. In `firmware/SpiderLamp`, copy `secrets.example.h` to `secrets.h` only if `secrets.h` does not already exist, then configure the profiles you intend to use and a long random `OPERATOR_TOKEN`. The home profile may remain blank until needed. The Berkeley-IoT profile uses its per-device PSK and no username. Keep `secrets.h` uncommitted. Optionally enable the control AP with a 12–63 character password.
2. In Arduino IDE select **Adafruit Feather ESP32 V2** (Espressif `esp32` core; tested with core 4.0.0). Install **Adafruit NeoPixel** and **ArduinoJson 7.4.3**. Open `SpiderLamp.ino` and upload.
3. Open Serial Monitor at 115200. The lamp tries the last successful profile and the alternate profile, with bounded attempts. It needs NTP time before TLS; the Wikimedia CA root is bundled and certificate verification remains enabled.

The firmware starts its local site when networking is initialized and advertises `http://spiderlamp.local` after a station connection; use the printed IP if mDNS is unavailable. If client isolation prevents access, enable the optional AP, join `SpiderLamp-Control`, and open `http://192.168.4.1` (the AP can serve the site even while the station is not connected). The AP is only a local control path; the station connection still supplies the Wikimedia stream.

The site is intended for the local LAN. Do not expose it through port forwarding or a WAN proxy. `GET /api/state` is public on that LAN; `POST /api/command`, `POST /api/audio`, and `POST /api/test/counts` require `X-Operator-Token`. Test counts are bounded and expire after 20 seconds; no telemetry or external device polling is implemented.

## Browser music mode

After uploading this firmware, connect the computer and Feather to the same Wi-Fi. From this folder with Node 24 or newer, run:

```text
npm run music
```

Open **http://localhost:4174**, unlock with your existing operator token, select **Music**, click **LOAD EFFECT**, then **START MIC** and allow microphone access. Play music near the computer microphone and adjust Sensitivity. The input is the browser's default microphone, not automatic access to system playback or DJ software. For another Feather address, run `npm run music -- --device 10.0.0.129` using its current IP.

Browsers require a secure context for microphone capture; localhost qualifies, while the Feather's HTTP IP or mDNS address does not. This optional loopback-only bridge serves the same Pulse page and forwards API requests over Wi-Fi. It does not consume Wikipedia, store credentials, or upload audio. Stop it with Ctrl+C when finished. Wikipedia and standalone effects still work directly on the Feather without this process.

Music is a website-only mode: bass (40–220 Hz) fills opposing cyan/magenta blocks, mids (220–2500 Hz) drive violet bands, and highs (2500–10000 Hz) add lime accents. This is frequency-energy response, not tempo detection. Only normalized bass/mid/high levels are sent, with one request at a time and at most 12.5 updates per second. The Feather smooths levels locally at its usual frame rate and preserves the brightness cap and mirrored sides. Missing updates for 600 ms make the pattern fade out. Keep the browser tab visible; hiding it, stopping the mic, locking controls, or selecting another mode releases the microphone. A button tap from Music returns to Wikipedia, and audio packets cannot select modes or override the button. Boot still starts Wikipedia.

## Wiring and power

Each lamp uses this data path:

```text
Feather GPIO 27 (A) or GPIO 33 (B) -> first strip DIN
first strip DOUT -> second strip DIN
second strip DOUT -> disconnected
```

Both strips' +5V and ground remain connected directly to the common supply. Factory wires at opposite ends of a strip are not interchangeable: one end is DIN and the other is DOUT. Never tie DOUT into the controller's shared input wire. A half connected through DOUT cannot be fixed by changing the pixel count in software. Disconnect wall power and USB before soldering.

Use the existing Mean Well LRS-100-5 supply for both lamps, with a common ground; each lamp is fed directly from the supply. The supply also feeds the Feather USB pin through a 1N5817 diode with its stripe toward the Feather. For USB programming, disconnect the LRS wall input before connecting USB-C; disconnect USB before restoring wall power. This diode arrangement is not a guarantee of power isolation. A direct 3.3 V data line over a long run may flicker; Adafruit recommends a 74AHCT125 level shifter, a 300–500 Ω resistor near each strip’s data input, and a 500–1000 µF capacitor if those protections are absent.

## Local development checks

Node is only needed for browser music mode, optional dashboard checks, or regenerating the embedded page (`npm run embed:web`); `web_assets.h` is committed for Arduino IDE-only uploads. With Node 24 or newer, run:

```text
npm test
```

The tests exercise real page element IDs, effect commands, same-revision local mode changes, live brightness, connection diagnostics, stale-feed status, and controller disconnects. Desktop and phone layout checks use a temporary local preview with sample data, not the lamp. Hardware verification is separate: smoother animation cannot repair wrong-end wiring or electrical signal glitches.

Further manual checks are in [docs/testing.md](docs/testing.md). Wikimedia’s stream protocol is documented in the [EventStreams HTTP Service documentation](https://wikitech.wikimedia.org/wiki/Event_Platform/EventStreams_HTTP_Service); Wi‑Fi onboarding details are in [Berkeley’s service article](https://berkeley.service-now.com/kb_view.do?sysparm_article=KB0014403), and NeoPixel electrical guidance is in [Adafruit’s guide](https://learn.adafruit.com/adafruit-neopixel-uberguide/best-practices).
