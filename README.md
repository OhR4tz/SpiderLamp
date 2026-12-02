# SpiderLamp

SpiderLamp drives two 72-pixel NeoPixel strips from an Adafruit Feather ESP32 V2. The Feather connects directly to Wi‑Fi, reads Wikimedia’s recent-change SSE stream over verified TLS, and serves the dashboard locally. There is no required server, backend, cloud host, or Node runtime on the lamp or on the operator’s computer.

## Hardware and behavior

- Strip A uses GPIO 27 and amber; strip B uses GPIO 33 and violet. Strip B is rendered in the opposite direction. GPIO 32 is an active-low `INPUT_PULLUP` button.
- In Wikipedia mode, namespace-0 edits from real `*.wikipedia.org` hosts are counted in independent five-second windows. `bot: true` is the bot channel; false or missing is the human channel. This is an edit classification, not proof of human identity.
- Counts drive moving comets (up to 12 per strip); brightness is intentionally limited to 12% by default and 25% maximum. Fade is a 30-second crossfade. One debounced button press cycles Wikipedia → Solid → Fade → Wikipedia.
- The dashboard shows the latest title and link for each class. Events are deduplicated, oversized events (over 6 KiB) are discarded, and displayed titles are bounded. A feed outage leaves the lamp fading out while local controls remain available.
- Modes are `wikipedia`, `solid`, `fade`, and `identify` (red/blue identification animation).

## Firmware setup and upload

1. In `firmware/SpiderLamp`, copy `secrets.example.h` to `secrets.h` only if `secrets.h` does not already exist, then configure the profiles you intend to use and a long random `OPERATOR_TOKEN`. The home profile may remain blank until needed. The Berkeley-IoT profile uses its per-device PSK and no username. Keep `secrets.h` uncommitted. Optionally enable the control AP with a 12–63 character password.
2. In Arduino IDE select **Adafruit Feather ESP32 V2** (Espressif `esp32` core; tested with core 4.0.0). Install **Adafruit NeoPixel** and **ArduinoJson 7.4.3**. Open `SpiderLamp.ino` and upload.
3. Open Serial Monitor at 115200. The lamp tries the last successful profile and the alternate profile, with bounded attempts. It needs NTP time before TLS; the Wikimedia CA root is bundled and certificate verification remains enabled.

The firmware starts its local site when networking is initialized and advertises `http://spiderlamp.local` after a station connection; use the printed IP if mDNS is unavailable. If client isolation prevents access, enable the optional AP, join `SpiderLamp-Control`, and open `http://192.168.4.1` (the AP can serve the site even while the station is not connected). The AP is only a local control path; the station connection still supplies the Wikimedia stream.

The site is intended for the local LAN. Do not expose it through port forwarding or a WAN proxy. `GET /api/state` is public on that LAN; `POST /api/command` and `POST /api/test/counts` require `X-Operator-Token`. Test counts are bounded and expire after 20 seconds; no telemetry or external device polling is implemented.

## Wiring and power

Use the existing Mean Well LRS-100-5 supply for both lamps, with a common ground; each lamp is fed directly from the supply. The supply also feeds the Feather USB pin through a 1N5817 diode with its stripe toward the Feather. For USB programming, disconnect the LRS wall input before connecting USB-C; disconnect USB before restoring wall power. This diode arrangement is not a guarantee of power isolation. A direct 3.3 V data line over a long run may flicker; Adafruit recommends a 74AHCT125 level shifter, a 300–500 Ω resistor near each strip’s data input, and a 500–1000 µF capacitor if those protections are absent.

## Local development checks

Node is only needed for optional dashboard checks or regenerating the embedded page (`npm run embed:web`); `web_assets.h` is committed for Arduino IDE-only uploads. With Node 24 or newer, run:

```text
npm test
```

The tests exercise the generated inline page and its public-state/operator-write behavior. They do not replace a hardware test or verify the physical power/data wiring. LED tests and home Wi‑Fi setup are deferred until hardware is available.

Further manual checks are in [docs/testing.md](docs/testing.md). Wikimedia’s stream protocol is documented in the [EventStreams HTTP Service documentation](https://wikitech.wikimedia.org/wiki/Event_Platform/EventStreams_HTTP_Service); Wi‑Fi onboarding details are in [Berkeley’s service article](https://berkeley.service-now.com/kb_view.do?sysparm_article=KB0014403), and NeoPixel electrical guidance is in [Adafruit’s guide](https://learn.adafruit.com/adafruit-neopixel-uberguide/best-practices).
