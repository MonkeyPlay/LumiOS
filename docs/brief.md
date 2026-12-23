# Electronic Pet | Coding agent brief

Build a palm-sized electronic companion for a child. Its round screen is the character's face. It should feel alive when left on a desk, react immediately to touch or movement, recognise physical stickers and answer spoken questions in character.

**Start with one working capybara.** Pip is a working name. The cinnamon capybara, sage turtle and lavender axolotl are design concepts. Use a shared firmware base so changing the artwork, voice settings and personality can create another character.

## What a successful interaction feels like

Pip dozes and breathes slowly. A tap on the nose wakes one eye. A longer press opens both eyes and shows that the microphone is active. The child says “I made you a sticker” and releases the screen. Pip looks up while it works, then smiles and says “For me? What did you draw?” When the child answers “A strawberry,” Pip remembers the previous turn and replies “Then I’ll wear it on my tummy.”

Later, touching a strawberry sticker to the reader makes a strawberry bounce onto the screen with a happy squeak. That reaction works with Wi-Fi switched off.

## Architecture the owner wants

| Responsibility | Where it belongs |
|---|---|
| Microphone capture, English speech-to-text and text-to-speech | Inside the toy on the ESP32-S3 |
| Touch, tilt, idle behaviour, animation, sound effects and sticker actions | Inside the toy, available offline |
| Conversational writing | DeepSeek receives text and returns text through a small authenticated relay |
| Character artwork, sound clips and supported model assets | Local flash or microSD, according to each engine's storage requirements |

Keep microphone audio on the toy. Only the transcript, selected recent text context and personality instructions are needed for a conversation. Keep the DeepSeek key on the relay. A phone can provide a 2.4 GHz Wi-Fi hotspot. Bluetooth LE is optional for setup. The child should be able to play without a phone app.

## Hardware and development baseline

- Primary target already purchased — Waveshare ESP32-S3-Touch-AMOLED-1.75, bare board without case or GPS. Round 466 × 466 AMOLED touchscreen, dual microphones, motion sensor, 8 MB PSRAM, 16 MB flash, onboard TF/microSD slot and speaker connector.
- Also available — XIAO ESP32-S3 1.47-inch touch board, Arduino Uno and Mega kits, and NTAG213 stickers. Start on the Waveshare. Verify which speaker, battery, microSD card and NFC reader are physically available before assuming they are fitted.
- Start from the matching Waveshare ESP-IDF examples. Confirm board revision, display controller, audio path, power enables, pin assignments and SD bus against the schematic and working examples. Record the tested ESP-IDF version and pin map. Preserve USB flashing and debugging access when choosing an NFC interface.
- Design around a soft character casing with covered controls. Keep the active screen, microphone openings, speaker outlet and charging access usable. Prototype with a touchscreen nose before relying on physical paw switches.

## First assignment — prove local speech on the actual board

Inspect the repository and any project instructions first. Reuse existing working code. Build the smallest vertical slice that can **repeat a newly spoken sentence with Wi-Fi disabled**.

1. Bring up the round screen and touch. Show a sleeping face and give immediate visual feedback on press. Test speaker playback, microphone capture and microSD access independently. Verify recorded audio by local playback before debugging transcription.
2. Port speech recognition and synthesis separately. Start with the Conformer recogniser and SVOX Pico approach used by [esp_ai](https://github.com/iamankushpandit/esp_ai). Its reference board is a Freenove. Adapt its audio and storage interfaces to the Waveshare. Check licences before incorporating code or weights.
3. Connect hold-to-talk, local transcription and local synthesis. Repeat the recognised text aloud. A recording played back verbatim does not pass this test. Include a developer-only mode that displays the transcript temporarily for comparison.
4. Keep the face moving during processing. Run listening and speaking sequentially, release temporary buffers between phases, and render only changed facial regions. Use bounded audio queues and small display buffers. A full RGB565 frame takes 434,312 bytes. Budget for Wi-Fi and TLS before declaring the design viable.
5. Measure time from release to final transcript, time to first audible speech, minimum free internal RAM, largest free block, PSRAM use, dropped audio and display stalls. Repeat with Wi-Fi connected. Record results for short and longer sentences, quiet rooms and background noise.

**Decision point.** If recognition is slow, benchmark [Oído v2 A](https://github.com/lokutor-ai/oido). If the voice sounds too synthetic, audition [Ito](https://huggingface.co/lokutor-ai/ito) through the same speaker. Measure each change independently. Check model partitions and loader support before placing weights on microSD. A card adds storage capacity. The 8 MB PSRAM budget still applies. Report any shortfall with measurements before changing hardware or moving speech processing off-device.

## Add conversation after the echo works

Use a small HTTPS endpoint, initially on an existing computer or server. It authenticates the toy, limits request size and rate, owns the system prompt, calls DeepSeek and validates the reply. Use a mock endpoint during development. Keep model selection configurable.

Example request from the toy

```json
{"turn_id":"42","character":"pip","text":"I made you a sticker.","history":[]}
```

Example validated reply to the toy

```json
{"turn_id":"42","text":"For me? What did you draw?","mood":"curious"}
```

Suggested system prompt

> You are Pip, a gentle, sleepy capybara who loves puddles and stickers. Answer in one or two short sentences that sound natural aloud. Respond to what the child just said. Ask a question only when it helps the conversation. Use familiar words. Never request personal details or secrets. If a child describes danger, encourage them to get a trusted adult. Return JSON with text and one mood from calm, sleepy, happy, curious or surprised.

Keep a few recent turns in volatile memory and clear them when the session ends. Make online conversation an adult-enabled feature. Show when recording is active, stop on release or timeout, and discard audio after transcription. Keep raw audio and transcripts out of persistent logs. Explain to the adult that spoken words are transmitted as text. Validate length and mood, reject control markup, and ignore stale replies. The model can select an expression only from the local allowlist. Firmware owns all device actions.

## Face, voice and autonomous behaviour

| State | Behaviour |
|---|---|
| Idle or asleep | Vary blinks, glances and breathing. Drift to sleep after inactivity. Keep idle sounds occasional and respect mute. |
| Tapped or tilted | Blink, peek, smile or glance towards the tilt. Distinguish a tap from a hold so one gesture triggers one action. |
| Listening | Show a clear listening expression. Suppress playback while capturing speech. |
| Transcribing or waiting | Stop the recording indicator. Let Pip glance up or twitch its nose while awaiting the result. |
| Speaking | Choose the expression from the mood. Drive mouth opening from playback amplitude and close it during pauses. |
| Offline or uncertain | Use a local reaction or ask the child to repeat the phrase. Return to idle after a timeout. Never queue recordings for later upload. |

Author faces on a 466 × 466 canvas with a circular crop guide. Keep the muzzle anchored and separate eyes, pupils, eyelids, mouth and cheeks. Use LVGL or the existing display renderer. Start with three mouth shapes and a blink. Keep the physical ears and paws in the enclosure design.

Give each character a local profile with a voice identifier, supported pitch and speed settings, volume limit, expressions and sound cues. For Pip, compare normal speed with 90% speed using the same sentence at equal loudness. Confirm control support in the actual port. Ito uses fixed on-chip styles. Add recorded yawns, giggles and squeaks for expressive moments. Include mute and a parent-adjustable volume cap.

## NFC stickers and interchangeable content

Use the NTAG213 sticker as a short identifier. Map the tag ID to a local action in a manifest, for example `strawberry → happy face + strawberry animation + squeak`. Keep artwork and sound on the card. Suppress repeated reads while a sticker is held in place. Unknown tags should trigger a gentle fallback. Never run arbitrary commands or open URLs from tags.

Prototype the action using a simulated tag ID until a compact compatible reader and spare bus pins are confirmed. Test the reader with the screen, audio and SD card active. Keep a small built-in face and sound available if the card is missing or corrupt.

## What to deliver and verify

| Milestone | Evidence required |
|---|---|
| 1. Offline echo | A reproducible firmware build, wiring notes, card layout and measured results for ten varied phrases. Include “I made you a strawberry sticker” and “I was just resting my whiskers.” |
| 2. Talking Pip | Two related turns with context. Inspect the outbound payload to confirm text-only traffic. Test silence, a lost connection, invalid replies and cancellation. |
| 3. Character and stickers | Working idle, touch, tilt and speech animation. One physical sticker triggers one offline reaction. Show recovery from a missing card and unknown tag. |
| 4. Reliability | Run 20 consecutive interactions and report typical and worst response times, recognition errors, memory trends, glitches and resets. Compare the candidate voices through the actual speaker. |

For each milestone, provide build and flash commands, asset preparation steps, test results and remaining hardware dependencies. Label simulated results separately from measurements on the Waveshare. If hardware is unavailable, implement and test the host-side state transitions, mock responses and asset checks, then document the exact board checks still pending.

## Primary references

- [Waveshare board, schematics and examples](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.75)
- [ESP32-S3 speech pipeline with microSD assets](https://github.com/iamankushpandit/esp_ai)
- [Oído recognition firmware and benchmarks](https://github.com/lokutor-ai/oido)
- [Ito voice models and limitations](https://huggingface.co/lokutor-ai/ito) · [Audio samples](https://lokutor-ai.github.io/ito/)
- [DeepSeek chat API](https://api-docs.deepseek.com/api/create-chat-completion/)
