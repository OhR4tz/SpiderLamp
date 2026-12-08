# Testing SpiderLamp

These checks cover the local UI, firmware behavior, and operator controls. They are manual acceptance checks unless noted otherwise; no physical hardware verification is implied by the repository tests.

## SPI/DMA output with networking restored

Normal builds use SPI2/SPI3 DMA on the original GPIO 27/33 outputs. `spi_led_output.h` checks known encoded waveforms at compile time, allocates an internal DMA buffer once per output, and sends every 135-pixel frame in one descriptor with over 300 microseconds of low reset padding before and after the data. Adafruit NeoPixel is used for the GRB buffers only; its RMT-based `show()` is not called. No SPI clock or chip-select wire is required.

After flashing a normal build, verify the API/page reports `spi-dma`, both outputs ready, increasing frame totals on both outputs, and zero output errors. Confirm Wikipedia connects and counts advance. Compare Broken Signal at the same brightness and wiring as the successful offline run, for several minutes with the page both open and closed. Frame/error counters confirm software transmission, not the electrical waveform at the strip; visual flicker must still be observed. Check that each sacrificial pixel matches its lamp's first visible pixel, and the onboard NeoPixel remains off. Verify button effect selection, double-press brightness adjustment, Fade, and the final LED on both mirrored sides. Keep the offline binary as a comparison fallback.

## Automated

For live-stream validation, compare source-event age with incoming-byte age; an open TCP/TLS stream alone must not be treated as proof of current edit activity. Poll long enough to see qualifying edit totals and article titles advance over several minutes. The rolling count is based on arrivals over five seconds. A source event exactly 15 seconds old, older, or more than one second in the future is rejected. Delivery delay from 5 to under 15 seconds shows a warning while counts still animate. Persistent source lag of 15 seconds or more must cause a reconnect after ten seconds. Include a busy stream, split TLS chunks, oversized events, and a quiet/disconnected stream in hardware acceptance checks. Do not widen the acceptance limit indefinitely or relabel old article timestamps as current.

From the repository root, with Node 24 or newer:

```text
npm test
```

This validates that the generated page is self-contained, JavaScript references actual HTML element IDs, all effect modes can be selected, count polling sends no mode commands, and physical-button mode changes are detected even with the same website command ID. It also checks HTTP/Wi-Fi/event diagnostics, stale streams, lost controller access, and brightness feedback. `npm run embed:web` regenerates `firmware/SpiderLamp/web_assets.h` from `public/` when the web assets change.

## First lamp check

### Optional offline flicker comparison

The opt-in build flag `SPIDERLAMP_OFFLINE_DIAGNOSTIC=1` starts Broken Signal with the saved brightness, disables Wi-Fi, and does not start the web, Wikimedia, or time-sync tasks. The button still selects standalone effects and adjusts brightness; its cycle skips Wikipedia in this build. The onboard NeoPixel remains off; both leading sacrificial pixels mirror their lamp effects. Serial at 115200 prints the diagnostic configuration and a five-second uptime heartbeat. A missing website is expected.

Build with Arduino CLI using `--build-property compiler.cpp.extra_flags=-DSPIDERLAMP_OFFLINE_DIAGNOSTIC=1 --build-path build/offline-diagnostic`, then upload that directory. For the normal firmware, omit the flag and use `build/arduino`. Keep the wiring, power source, effect, and brightness the same when comparing; run long enough to exceed the previously observed 30-second clean interval. This comparison separates networking-related effects from faults that also occur offline; it does not by itself establish a particular hardware or driver cause. No visual result is claimed until the lamps are observed.

After upload, watch Serial at 115200 and confirm Wi‑Fi profile attempts, an IP, and eventual Wikimedia stream status. Identify the strips first: strip A should be red and strip B blue, then each should show a moving pixel in its configured direction. Select Live Wiki in the local page and confirm the two activity counts and latest titles update independently.

For hardware validation after the wiring is repaired, confirm that all 134 pixels in each lamp are addressed after an effect-mirroring sacrificial pixel (135 per output) and both 67-pixel sides match physically. The data path must be controller -> sacrificial DIN -> sacrificial DOUT -> first DIN -> first DOUT -> second DIN; the final DOUT stays disconnected. Power and ground stay parallel. If the second side runs backward physically, change `kReverseSecondStrip` rather than joining outputs together.

The onboard NeoPixel must stay off from firmware startup. Each sacrificial pixel must match the first visible pixel of its own lamp in every mode while forwarding data. Confirm both 67-pixel lamp sides align, including the final pixel, in Wikipedia, Fade, Identify, and each standalone effect. Reboot from any mode and confirm Wikipedia is selected. Check the full button cycle: Wikipedia -> Stack -> Ratchet -> Acid Scan -> Broken Signal -> Warehouse Sparks -> Fade -> Wikipedia. Ratchet, Acid Scan, Broken Signal, and Warehouse Sparks use an internal 132 BPM clock. Broken Signal should blend colored blocks continuously; Warehouse Sparks should trade fading clusters between lamps. Both sides of each lamp should mirror the same pattern. Standalone effects should continue without Wi-Fi. Returning to Wikipedia should use fresh activity. Identify remains a website service check; a button tap from Identify returns to Wikipedia.

Check single presses after the 350 ms double-press window: in effect selection, one press advances exactly one effect. A double press enters brightness adjustment without advancing effects or changing brightness. Each subsequent isolated press adds 10 percentage points, capped at 100%; the next wraps to 10%. Test an arbitrary website level such as 75%: 85%, 95%, 100%, 10%. A second double press exits adjustment without another increment, and the next single press advances the effect. Holding the button must not repeatedly adjust brightness. Confirm button bounce creates no extra actions, brightness persists after reboot, adjustment state resets to effect selection, and the website reports the current state and level without issuing a mode command.

Use the built-in test controls to inject `human: 20, bot: 0`, then `human: 0, bot: 20`; each test lasts 20 seconds. The higher-count channel should visibly move faster; the zero-count channel can retain sparse idle motion and existing comet tails. The renderer works during the test even without a live feed. Select a live mode, tap the physical button through subsequent state polls, and confirm each debounced press cycles modes. Send a new web command and verify its command ID changes and the lamp reports it applied. Disconnect the feed (or wait for a stale stream) and confirm comets fade while the button and local controls still work. Finally power-cycle on each configured network and confirm the serial status and reconnect behavior.

In the connection panel, verify HTTP 200 and a recent stream signal during live operation. Received-event totals should advance; qualifying totals count only the selected Wikipedia edits. A lost controller connection must show unavailable values, not old live counts. Last stream error is historical and can remain visible after a successful reconnect.

Random wrong-color flashes or whole-strip glitches are not the comet effect. Correct DIN/DOUT routing first, then check common ground, supply voltage at the strips, and 5V data level shifting for the seven-foot runs. Software and browser tests cannot certify electrical signal integrity. Hardware observations after rewiring must be recorded separately.
