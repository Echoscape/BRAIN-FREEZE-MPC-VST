# Brain Freeze (ECHOSCAPE): infinite-sustain texturizer for MPC standalone

Freezes a voice or instrument into an evolving pad.

- **Freeze:** the master knob. It sets how much frozen sound replaces the dry signal.
- **Trigger:**
  - **Auto** re-captures continuously, every **Gap**.
  - **Hold** captures when the Hold switch turns on, then one more buffer per Gap, up to **Buffers** (1–4). Each buffer is a snapshot from a different moment.
- **Rotate:** cycles through the buffers (Immediate, Morph or Linear crossfades). **Scatter** sets how much the phases drift, from glassy to washy. **Width** decorrelates left and right.
- **COLOR page:**
  - **Crystal:** sharpens spectral peaks into clear tones.
  - **Robot:** a harmonic comb at Robot Note.
  - **Shift:** frequency shift, ±1 kHz.
  - **Filter:** 10 types: LP4 LP2 BP4 BP2 HP4 HP2 N4 N2 N2X Peak.
  - **LFO:** on level and cutoff.
- **Post effects:** Phaser, Chop (synced gate) and Space (reverb or synced delay).

Engine: a 2048-point FFT at 4× overlap. Both output channels are made from one inverse FFT, and the analysis FFT only runs when capturing.

Tested: the frozen sound holds a steady level indefinitely after the input stops, in both Auto and Hold, with and without effects.

CPU: about 1.1% of a desktop core, the heaviest of the four. If it stutters on the MPC, raise the MPC's audio buffer size.
