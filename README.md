# Pulse

Pulse drives two lamps from an Adafruit Feather ESP32 V2. Each lamp has two daisy-chained 67-pixel strips: 134 lamp pixels displaying 67 mirrored positions, preceded by one effect-mirroring sacrificial pixel (135 pixels per output). The Feather connects directly to Wi‑Fi, reads Wikimedia’s recent-change SSE stream over verified TLS, and serves its controls locally. There is no required server, cloud host, or Node runtime on the lamp or on the operator’s computer.

## Hardware and behavior

- Strip A uses GPIO 27 and amber; strip B uses GPIO 33 and violet. Strip B is rendered in the opposite direction. GPIO 32 is an active-low `INPUT_PULLUP` button.
- In Wikipedia mode, namespace-0 edits from real `*.wikipedia.org` hosts are counted in independent five-second windows by arrival time. Source events must be less than 15 seconds old; their original timestamps are preserved. `bot: true` is the bot channel; false or missing is the human channel. This is an edit classification, not proof of human identity.
- Every boot starts in Wikipedia mode. A short button tap cycles through lighting effects. Counts cannot override a local selection; only a new website command can.
- Double-press the button to enter brightness adjustment, then single-press to add 10 percentage points per press, capped at 100%; the following press wraps to 10%. Double-press again to exit and resume effect selection. Single presses wait about 350 ms to distinguish double presses. Double presses do not change effects or brightness, and holding no longer ramps brightness. Brightness saves after each adjustment; the adjustment state resets to effect selection on boot. The page shows the active button state, and the onboard NeoPixel is disabled.
- Each lamp maps its own last-five-second count to an eased logarithmic activity level, capped at 150 edits per window. Activity increases head speed from 12 to 33 pixels/second and spawn rate from 0.035 to 1.685 comets/second. New comets also receive higher intensity (0.65 to 1.0), within the configured brightness cap. Colors remain amber for human edits and violet for bots.
- Counts drive moving comets with eased speed, soft entrances and long tails. The last valid activity snapshot is retained during concurrent updates to avoid one-frame fades. Brightness is intentionally limited to 12% by default and 100% maximum.
- The standalone patterns work without Wi-Fi. Stack builds blocks on the beat and drains them in a cascade. Ratchet runs interlocking sixteenth-note chases; Acid Scan uses narrow beams with pale cores and colored trails. Broken Signal crossfades fractured cyan, magenta, amber, violet, and mint blocks with ghost trails. Warehouse Sparks trades scattered neon clusters between lamps with soft attacks and fading tails. These patterns use a free-running 132 BPM internal clock, not audio or beat detection. Busy patterns may make existing electrical glitches less conspicuous, but do not correct them.
- The dashboard shows the latest title and link for each class. Events are deduplicated, oversized events (over 6 KiB) are discarded, and displayed titles are bounded. A feed outage leaves the lamp fading out while local controls remain available.
- The local page also shows the EventStreams endpoint, current connection stage, last HTTP response, last signal age, reconnects, received/qualifying event totals, parse errors, Wi-Fi network/signal, controller IP, clock synchronization, and last stream error. Controller poll failures clear the displayed live values rather than leaving them looking connected.

The LED output uses dedicated SPI2/SPI3 peripherals with DMA on GPIO 27 and GPIO 33. Each complete GRB frame is encoded before transmission, with reset padding at both ends, and fits within one DMA descriptor. This avoids the interrupt-driven RMT refill path implicated by the offline comparison. Adafruit NeoPixel remains a color-buffer dependency; its `show()` function is not used. No clock or chip-select wiring is required. The local connection log reports driver readiness, transmitted frame totals, and errors for each output.

The Wikimedia connection is drained in buffered TLS reads with bounded work per pass. The page distinguishes recent incoming bytes from the age of source events: `Source event age` reports the newest received event timestamp, and `Old edits discarded` counts qualifying edits rejected by the 15-second source-age limit. Events delayed by 5-15 seconds produce a visible `delayed` warning and still drive the five-second arrival window. Events 15 seconds old or older are rejected; the connection is marked `catching-up` and comets fade. If excessive source lag persists for ten seconds, the firmware reconnects rather than draining an indefinitely old stream. Old edits are not relabeled as new activity.

## Wiring and power

Each lamp uses this data path:

```text
Feather GPIO 27 (A) or GPIO 33 (B) -> sacrificial pixel DIN
sacrificial pixel DOUT -> first strip DIN
first strip DOUT -> second strip DIN
second strip DOUT -> disconnected
```


Im using the existing Mean Well LRS-100-5 supply for both lamps, with a common ground; each lamp is fed directly from the supply. The supply also feeds the Feather USB pin through a 1N5817 diode with its stripe toward the Feather. For USB programming, I disconnect the LRS wall input before connecting USB-C and also disconnect USB before restoring wall power. This diode arrangement is not a guarantee of power isolation, but it has been working without issue. 

## Flicker troubleshooting history

The following is the order of the troubleshooting in this project. Results described as reported were observed by the lamp builder; software/API checks alone cannot verify the light output. Suggested tests without a reported result are identified explicitly.

1. **Distinguished electrical-looking glitches from intentional animation.** The initial report was random flashes, wrong colors, and whole-strip glitches, especially on a uniform color effect. This was different from the intended comet tails and fading patterns. Both lamps were affected, although one side could look worse.

2. **Corrected DIN/DOUT wiring and the strip layout.** Initially only one side of each lamp lit. Factory wires from opposite ends of cut strips had been combined, including a DOUT connection. The lamps were rewired as first-strip DOUT to second-strip DIN, with power and ground in parallel and the final DOUT disconnected. Removing damaged/end pixels during this work left two 67-pixel strips per lamp. Firmware was updated for 134 physical lamp LEDs and 67 mirrored positions. Both sides worked afterward, but random flashing remained. This fixed a separate wiring/addressing problem, not the persistent flicker.

3. **Removed possible animation discontinuities.** The comet renderer received softer entrances/fronts, fading tails, smoother overlap, and eased motion. The last valid activity snapshot was retained when a concurrent update temporarily held the mailbox mutex, avoiding a single-frame fade caused by a missed read. These changes improved intended animation behavior; they did not eliminate the reported wrong-color flashes.

4. **Added a uniform color-cycle diagnostic effect.** A solid field that slowly changed color made unexpected flashes easier to distinguish from pattern motion. The builder reported that glitches were particularly obvious on this effect. The diagnostic solid/color-cycle modes were later removed at the builder's request.

5. **Investigated the original long, direct 3.3 V data connections.** Each lamp had roughly a seven-foot cable carrying 5 V, ground, and its own data signal, driven directly by the Feather. A short data-and-ground comparison was recommended. I tried shorter cut wires pushed into sockets and still saw problems; loose contacts and the unchanged 3.3 V interface meant this did not conclusively clear the data path.

6. **Investigated supply voltage and adjustment.** Turning the Mean Well adjustment up did not solve the flashing, but i confirmed that I was actually getting 5v at the end of my cable runs.

7. **Tried visually busier patterns as a temporary workaround.** Mostly red and uniform-field effects were removed, while Broken Signal and Warehouse Sparks were added to make random flashes less conspicuous. Ratchet and Acid Scan were retained. This was an attempt to mask the symptoms, not a repair of the underlying output problem.

8. **Explored brightness-dependent behavior and dark periods.** Raising brightness reportedly produced about 20 seconds without flashing on one occasion, followed by the return of symptoms. The original 25% software ceiling was raised to 75%, then 100%. Freezes/blackouts were also reported on standalone effects, so Wikipedia inactivity could not explain all dark periods. A status capture briefly showed only about 4–7 seconds of uptime and intermittent reachability, which raised the possibility of a restart; it did not establish a brownout, watchdog, or software-crash cause. Serial capture was attempted, but USB serial was unavailable at that point. Later, a stable run was reported, and the onboard rainbow indicator was reported normal during flickering. No reset cause was confirmed.

9. **Checked supply capacity versus voltage delivery.** The LRS-100-5 is rated at 5 V, 18 A / 90 W total. A conservative 60 mA-per-pixel estimate for 268 lamp LEDs gives about 16.1 A at full white; the colored patterns generally demand less. The nameplate capacity therefore did not establish that a larger supply was needed. Voltage drop through wiring/connectors and brief transients remained possible, even with adequate rated current.

10. **Reviewed the duplicate strip power and ground wires.** I had joined the two positive wires together and the two ground wires together when replacing the factory connectors. Since they came from the same pads, I ruled this out quickly, but also checked for loose joints, stray strands, and accidental contact with data wires.

11. **Installed a 74AHCT125 level shifter at the controller end.** One SN74AHCT125N was wired to handle both lamp data lines, powered from the supply's 5 V before the Feather diode, with a shared ground. Two 100-ohm resistors were placed on the outputs near the controller. A 0.1 uF bypass capacitor was specified across the chip's power and ground pins. I actually found that the installed level shifter made flickering worse, despite checking the pins and insulating the joints with heat shrink.

12. **Checked the powered shifter and compared both lamps.** I made sure I was getting 5 V at the chip, confirmed the ceramic capacitor, but still saw that both lamps were now worse while the Feather's onboard LED continued normally. These observations made a data-path problem worth investigating, but did not prove the shifter assembly or power waveform was fault-free.

13. **Considered output-resistor/cable matching.** I thought about using lower value resistors on the data lines, but due to them being a pain to get to I decided that was probably not the issue and not worth the time.

14. **Bulk capacitor consideration** I saw online that 1000 uF bulk capacitors were often recommended across LED power near the strip input. However, I didn't have one on hand so this was skipped.

15. **Removed the level shifter and added sacrificial pixels.** I took out the level shifter and instead added one neopixel to each output data line in the control box, powered at 5 V, with separate power/ground feeds back to the same supply. I had read online that this could act as a repeater almost for the data signal and eliminated the issues of a long cable distance between the first pixel and the microcontroller. Flickering returned to roughly the original level: better than with the added shifter, but still present. The sacrificial LEDs themselves appeared clean while the lamps flickered. This strengthened suspicion of the downstream data path, but a correct-looking first pixel does not verify all later data bits or the waveform reaching the lamps.

16. **Corrected firmware for the added pixels and disabled the onboard indicator.** Each output was updated to 135 pixels: one reserved sacrificial pixel followed by 134 lamp LEDs. All renderers and the mirrored second side were offset accordingly. The first pixels were initially kept dark, and the Feather's onboard NeoPixel was disabled. The updated firmware was flashed and its reported geometry verified. I again saw about 30 seconds of clean output after startup before flashing gradually returned.

17. **Investigated networking and the original LED driver.** The delayed onset prompted a software investigation. Status showed a standalone effect running while Wikimedia streaming continued in the background. The installed Adafruit NeoPixel 1.15.4 ESP32 path used RMT with an interrupt-serviced buffer; Espressif documents that Wi-Fi activity can interfere with RMT LED transfers. This provided a plausible alternative to the earlier focus on electrical wiring. The startup delay was a clue, not proof that a specific network event caused the flashes.

18. **Ran an offline firmware comparison.** An opt-in diagnostic build booted into Broken Signal, retained the saved 100% brightness, disabled Wi-Fi, and did not start the web, Wikipedia, or time-sync tasks. The wiring and lamp geometry were retained. Serial confirmed advancing uptime through 30 seconds with Broken Signal at 100%. After restoring normal lamp power, the flickering finally stopped!!! This was the decisive comparison implicating networking-related workload or its interaction with LED transmission. It did not isolate Wi-Fi interrupts from every other change in the offline workload.

19. **Replaced RMT transmission with SPI/DMA and restored networking.** A dedicated SPI/DMA output was implemented for each original GPIO, using SPI2 and SPI3. Complete GRB frames are encoded before transmission and fit in one DMA descriptor, with more than 300 microseconds of reset padding at each end. The Adafruit library remains a pixel/color buffer, but its RMT-based `show()` is no longer called. Wi-Fi, live Wikipedia, and the website were restored. The sacrificial pixels were changed to mirror their lamp's first visible pixel, illuminating the control box; the onboard NeoPixel stayed off. Compile-time waveform checks and dashboard tests passed before flashing.

20. **Verified the new driver online and confirmed the visual result.** After flashing, the API reported both DMA outputs ready, increasing frame counts, zero reported output errors, and live Wikipedia events through and beyond the earlier startup interval. This was the successful practical resolution. The offline diagnostic build remains available for comparison.

The observed resolution strongly implicates the old RMT/networking interaction in the persistent flicker. It does not mean every earlier electrical concern was disproved, or that DMA error counters measure signal integrity at the lamps. The final working setup used SPI/DMA, the original GPIOs, one effect-mirroring sacrificial pixel per output, and no added 74AHCT125. See [Espressif's RMT/Wi-Fi FAQ](https://docs.espressif.com/projects/esp-faq/en/latest/software-framework/peripherals/rmt.html) and the [Mean Well supply specification](https://www.meanwell.com/Upload/PDF/LRS-100/LRS-100-SPEC.PDF) for the technical references discussed during troubleshooting.

## Local Website

The website is running on the Feather's IP, using `npm start -- http://_______` with its current address. 
