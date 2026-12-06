# Testing SpiderLamp

These checks cover the local UI, firmware behavior, and operator controls. They are manual acceptance checks unless noted otherwise; no physical hardware verification is implied by the repository tests.

## Automated

From the repository root, with Node 24 or newer:

```text
npm test
```

This validates that the generated page is self-contained, JavaScript references actual HTML element IDs, all effect modes can be selected, count polling sends no mode commands, and physical-button mode changes are detected even with the same website command ID. It also checks HTTP/Wi-Fi/event diagnostics, stale streams, lost controller access, and brightness feedback. Operator tokens stay in request headers rather than URLs. `npm run embed:web` regenerates `firmware/SpiderLamp/web_assets.h` from `public/` when the web assets change.

## First lamp check

After upload, watch Serial at 115200 and confirm Wi‑Fi profile attempts, an IP, and eventual Wikimedia stream status. Identify the strips first: strip A should be red and strip B blue, then each should show a moving pixel in its configured direction. Select Live Wiki in the local page and confirm the two activity counts and latest titles update independently.

For hardware validation after the wiring is repaired, confirm that all 134 pixels in each lamp are addressed and both 67-pixel sides match physically. The data path must be controller → first DIN → first DOUT → second DIN; the final DOUT stays disconnected. Power and ground stay parallel. If the second side runs backward physically, change `kReverseSecondStrip` rather than joining outputs together.

The onboard NeoPixel should cycle dim colors from firmware startup even without Wi-Fi or when lamp brightness is zero. Reboot from any mode and confirm Wikipedia is selected. Check the full button cycle: Wikipedia → Stack → Ratchet → Redline → Acid Scan → Color Cycle → Wikipedia. Ratchet and Acid Scan use an internal 132 BPM clock. Standalone patterns should continue with the network disconnected; returning to Wikipedia should use fresh activity. Solid, Fade, and Identify remain website-only options, with a button press returning to Wikipedia.

Also check that a short tap advances exactly once on release, while a hold of at least 0.6 seconds changes brightness without changing mode. Keep holding through the 1% and 25% limits to check smooth reversal, then release and reboot to check that brightness is retained while the mode resets to Wikipedia. The website should report the new brightness without creating a mode command, and the onboard indicator should keep its independent dim rainbow.

Use the built-in test controls to inject `human: 20, bot: 0`, then `human: 0, bot: 20`; each test lasts 20 seconds. The higher-count channel should visibly move faster; the zero-count channel can retain sparse idle motion and existing comet tails. The renderer works during the test even without a live feed. Select a live mode, hold/release the physical button through subsequent state polls, and confirm each debounced press cycles modes. Send a new web command and verify its command ID changes and the lamp reports it applied. Disconnect the feed (or wait for a stale stream) and confirm comets fade while the button and local controls still work. Finally power-cycle on each configured network and confirm the serial status and reconnect behavior.

In the connection panel, verify HTTP 200 and a recent stream signal during live operation. Received-event totals should advance; qualifying totals count only the selected Wikipedia edits. A lost controller connection must show unavailable values, not old live counts. Last stream error is historical and can remain visible after a successful reconnect.

Random wrong-color flashes or whole-strip glitches are not the comet effect. Correct DIN/DOUT routing first, then check common ground, supply voltage at the strips, and 5V data level shifting for the seven-foot runs. Software and browser tests cannot certify electrical signal integrity. Hardware observations after rewiring must be recorded separately.

For a signal-path comparison, power down before temporarily shortening the controller-to-first-DIN data and ground connection, then compare a steady Solid color at modest brightness. If glitches disappear on the short connection, investigate the long cable and logic levels. A 5V-powered 74AHCT125 at the controller and a 300–500 ohm series resistor near the first DIN are the recommended starting point. Redline deliberately transmits no green or blue, so random non-red flashes in that mode are not part of its animation.

Color Cycle is available on the page and through the physical button. It holds a uniform red, green or blue on every pixel of both lamps for eight seconds, then crossfades over two seconds. Look for unexpected flashes or mismatched pixels during the steady eight-second sections; those are not part of the effect. Do not confuse the deliberate two-second color transitions with glitches. Nominal brightness remains fixed, although perceived brightness can differ by color.
