# Testing SpiderLamp

These checks cover the local UI, firmware behavior, and operator controls. They are manual acceptance checks unless noted otherwise; no physical hardware verification is implied by the repository tests.

## Automated

From the repository root, with Node 24 or newer:

```text
npm test
```

This validates that the generated firmware page is self-contained, all effect modes can be selected, count polling sends no mode commands, and the dashboard detects physical-button mode changes even when the website command ID stays the same. Operator tokens stay in request headers rather than URLs. `npm run embed:web` regenerates `firmware/SpiderLamp/web_assets.h` from `public/` when the web assets change.

## First lamp check

After upload, watch Serial at 115200 and confirm Wi‑Fi profile attempts, an IP, and eventual Wikimedia stream status. Identify the strips first: strip A should be red and strip B blue, then each should show a moving pixel in its configured direction. Select Live Wiki in the local page and confirm the two activity counts and latest titles update independently.

For later hardware validation, confirm that both 68-pixel sides of each lamp match. The onboard NeoPixel should cycle dim colors from firmware startup even without Wi-Fi or when lamp brightness is zero. Reboot from any mode and confirm Wikipedia is selected. Check the full button cycle: Wikipedia → Color Stack → Neon Elevator → Liquid Aurora → Center Bloom → Wikipedia. Standalone patterns should continue with the network disconnected; returning to Wikipedia should use fresh activity. Solid, Fade, and Identify remain website-only options, with a button press returning to Wikipedia.

Also check that a short tap advances exactly once on release, while a hold of at least 0.6 seconds changes brightness without changing mode. Keep holding through the 1% and 25% limits to check smooth reversal, then release and reboot to check that brightness is retained while the mode resets to Wikipedia. The website should report the new brightness without creating a mode command, and the onboard indicator should keep its independent dim rainbow.

Use the built-in test controls to inject `human: 20, bot: 0`, then `human: 0, bot: 20`; each test lasts 20 seconds. The higher-count channel should visibly move faster; the zero-count channel can retain sparse idle motion and existing comet tails. The renderer works during the test even without a live feed. Select a live mode, hold/release the physical button through subsequent state polls, and confirm each debounced press cycles modes. Send a new web command and verify its command ID changes and the lamp reports it applied. Disconnect the feed (or wait for a stale stream) and confirm comets fade while the button and local controls still work. Finally power-cycle on each configured network and confirm the serial status and reconnect behavior.

These LED, button, feed, power-cycle, and home-Wi‑Fi checks remain deferred until explicitly requested; this guide is for later use. Do not treat a successful UI test as proof of electrical safety, power isolation, long-run 3.3 V signal integrity, or correct strip polarity. Inspect those items separately before unattended operation.
