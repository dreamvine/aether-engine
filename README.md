# Aether Ambient v2.0.0

All-in-one generative ambient Audio Unit (AUv2 Multi-Output 5×Stereo) and Standalone macOS instrument for Logic Pro, combining a 4-profile ambient generative composer, 4 multi-engine instrument layers, independent per-layer studio FX, a 2D spatial Orbit mixer, and a shared Firmament bloom reverb bus.

## Highlights

- **4 Ambient Generative Profiles** (`Source/Composer/AmbientGenerativeEngine.*`):
  - **Eno**: Pairwise-coprime tape loops (`23.5 / 25.9 / 29.9 / 31.8 s` or prime alternative `17.3 / 22.9 / 29.3 / 37.9 s`), *Music for Airports* `Dbmaj7(add9)` pitch pool, semitone-clash rate limiting, and Drift-only pool mutation.
  - **Kankyō**: Japanese environmental music phrasing with generous *ma* stillness.
  - **Budd**: Soft-pedal lyrical piano motifs with wide overlapping sustain and sparse shimmer halos.
  - **Radigue**: Near-static pure-interval overlapping drones with continuous slow pitch-bend beating and field swells.
  - **Ensemble Harmony Guard**: Prevents unison collisions across layers and avoids semitone clashes below C4 (`MIDI 60`).
  - **Automatic Piece Arc**: `Intro → Bloom → Drift → Decay` (`3–60 min`, default `12 min`), plus **Endless**, **Day Mode**, and **Manual Scrub**.

- **4 Multi-Engine Instrument Layers** (`Source/Synth/`):
  - Native **Pianobook** Decent Sampler (`.dspreset` / `.dslibrary` / `.zip`) multisampler with abortable background scanning & loading.
  - Adapters for **Modern Pad**, **6AM**, **自家製 (Jikasei)**, or **MIDI Only**.
  - **5×Stereo Multi-Output AU** (`Main`, `L1 Bed`, `L2 Harmony`, `L3 Motif`, `L4 Halo`) with optional **Split Stems** routing.

- **Independent Per-Layer FX Chains** (`Source/DSP/AmbientLayerFX.*`):
  - **Tape Disintegration**: Pre/de-emphasis, gain-compensated saturation, `2.5–16 s` Hermite fractional tape loop, dual-sine Wow + Flutter, compounding per-pass LP/HP, oxide dropout VCA + permanent wear map + splice dip, azimuth drift, pink-shaped hiss, and Freeze.
  - **Eno/Lanois Shimmer**: Input HP, pre-delay, 4-stage input diffusion, 8-line Hadamard FDN tank (`2–20 s` RT60), dual-grain Hann OLA pitch shifter (`+12 st`, `Dual ±12`, `+7`, `-12`), anti-ice LP, `-1 dBFS` soft limiter, and dry sidechain ducking.
  - **Granular / Spectral Cloud**: 8-grain stereo cloud with pitch modes and Freeze.
  - **Distance Filter**: Per-layer Butterworth LP/HP and stereo width.

- **One-Screen Studio UI** (`Source/PluginEditor.*`):
  - Interactive **2D Orbit Canvas** (`Circle`, `Fig-8`, `Lissajous 2:3`, `Drift`, `Pendulum`, and custom **`Draw`** Catmull-Rom path), 8-second trail, velocity-scaled corner note rings, and scrubbable Arc Ribbon.
  - 12 curated non-dark ambient worlds, 5 lockable Master Macros, per-layer and per-FX locks, Valhalla-style lockable Master Mix, `Mutate ±15%`, domain-scoped `Randomize` (`Sources / Motion / FX`), 64-step `Undo`, Virtual CoreMIDI 4-port output, and 4-track MIDI drag-and-drop to Logic Pro.

## Build (macOS Universal `arm64;x86_64`)

```sh
cmake -S . -B build -G Xcode
cmake --build build --config Release --target AetherAmbient_AU AetherAmbient_Standalone AetherAmbientTests -j 8
./build/AetherAmbientTests_artefacts/Release/AetherAmbientTests
```
