#include "Synth/AmbientEnsembleRack.h"

#include <algorithm>
#include <cmath>

namespace aether_ambient {
namespace {

float softCeiling (float x) noexcept
{
    constexpr float knee = 0.90f;
    constexpr float ceil = 0.985f;
    constexpr float span = ceil - knee;
    const float ax = std::fabs (x);
    if (ax <= knee) return x;
    const float y = knee + span * std::tanh ((ax - knee) / span);
    return x < 0.0f ? -y : y;
}

// 12 Radically Distinct, Alive, Non-Dark Ambient Worlds tapping the full Pianobook + 6AM + Jikasei + ModernPad palette!
const std::array<AmbientWorldPreset, kNumWorldPresets> kWorldPresets {{
    // 0: Music for Airports (Eno — phasing felt piano & choir tape loops, crisp & immediate!)
    { "01 - Airports (Tape Loops)", AmbientProfile::Eno, AmbientMood::Calm, 1, OrbitMode::Figure8, 0.36f,
      0.56f, 0.44f, 0.24f, 0.54f,
      {{
          { BayEngine::ModernPad,  0, "", 0.72f,  0.00f, 0.32f, 37, 56, false, 0.28f, 5.5f, 0.93f, false, 0.22f, 8.0f, 0.45f, 0, false, 0.25f, 0, true,  7800.0f, 30.0f },
          { BayEngine::Pianobook,  2, "Micah's Choir", 0.84f, -0.22f, 0.50f, 52, 66, true, 0.34f, 6.0f, 0.94f, false, 0.26f, 9.0f, 0.48f, 0, false, 0.25f, 0, true, 13500.0f, 60.0f },
          { BayEngine::Pianobook,  6, "Claustrophobic Piano (M149)", 0.90f, 0.22f, 0.52f, 64, 79, true, 0.36f, 5.65f, 0.94f, true, 0.30f, 7.5f, 0.48f, 0, false, 0.20f, 0, true, 16500.0f, 70.0f },
          { BayEngine::SixAM,      8, "", 0.62f, -0.28f, 0.56f, 74, 92, false, 0.30f, 7.5f, 0.94f, true, 0.42f, 10.0f, 0.54f, 0, true, 0.28f, 0, true, 15000.0f, 140.0f }
      }}, 1, 0.80f, 0.22f, 0.52f, 0xE10A1979ULL },

    // 1: Plateaux of Mirror (Harold Budd / Nils Frahm — singing emotional piano + strings + choir shimmer!)
    { "02 - Plateaux of Mirror (Budd)", AmbientProfile::Budd, AmbientMood::Calm, 5, OrbitMode::Circle, 0.34f,
      0.58f, 0.46f, 0.18f, 0.64f,
      {{
          { BayEngine::Pianobook,  7, "NFO ISO - Celli Swells", 0.78f, 0.00f, 0.38f, 36, 53, false, 0.24f, 6.0f, 0.93f, false, 0.24f, 9.0f, 0.46f, 0, false, 0.22f, 0, true,  8500.0f, 30.0f },
          { BayEngine::Pianobook,  2, "Ice Choir - Ice Pack 01", 0.76f, -0.24f, 0.54f, 52, 66, false, 0.26f, 6.5f, 0.94f, true, 0.36f, 11.0f, 0.54f, 0, false, 0.26f, 0, true, 13000.0f, 80.0f },
          { BayEngine::Pianobook,  6, "Winter Piano", 0.94f, 0.16f, 0.54f, 62, 81, false, 0.28f, 5.0f, 0.92f, true, 0.40f, 9.5f, 0.56f, 0, false, 0.20f, 0, true, 17500.0f, 65.0f },
          { BayEngine::ModernPad,  5, "", 0.60f, -0.24f, 0.60f, 74, 92, false, 0.24f, 7.0f, 0.93f, true, 0.46f, 12.0f, 0.60f, 1, true, 0.26f, 1, true, 14500.0f, 150.0f }
      }}, 0, 0.84f, 0.32f, 0.56f, 0xB0DD1980ULL },

    // 2: Nine Post Cards (Hiroshi Yoshimura Kankyo — crisp rolled Rhodes, playful Marimba, bright Spring Chimes!)
    { "03 - Nine Post Cards (Kankyo)", AmbientProfile::Kankyo, AmbientMood::Bright, 2, OrbitMode::Pendulum, 0.32f,
      0.62f, 0.44f, 0.12f, 0.48f,
      {{
          { BayEngine::ModernPad,  3, "", 0.68f,  0.00f, 0.26f, 38, 55, false, 0.20f, 4.5f, 0.90f, false, 0.18f, 6.0f, 0.35f, 0, false, 0.20f, 0, true,  7200.0f, 35.0f },
          { BayEngine::Pianobook,  6, "mRhodes", 0.88f, -0.24f, 0.42f, 52, 66, true, 0.24f, 4.2f, 0.90f, false, 0.22f, 6.5f, 0.38f, 0, false, 0.18f, 0, true, 16000.0f, 60.0f },
          { BayEngine::Pianobook,  5, "K4-Marimba", 0.92f, 0.24f, 0.46f, 62, 81, false, 0.22f, 4.8f, 0.91f, true, 0.24f, 6.5f, 0.38f, 0, false, 0.18f, 0, true, 17500.0f, 75.0f },
          { BayEngine::Pianobook,  8, "03 Half Section Bright", 0.68f, -0.18f, 0.54f, 74, 91, false, 0.20f, 5.5f, 0.92f, true, 0.34f, 8.0f, 0.44f, 0, true, 0.24f, 0, true, 17500.0f, 140.0f }
      }}, 4, 0.72f, 0.18f, 0.44f, 0x8A181982ULL },

    // 3: Rhubarb Cassette Haze (Aphex Twin SAW II / Boards of Canada — warm reel-to-reel piano + CS-80 tape chords!)
    { "04 - Rhubarb Cassette Haze", AmbientProfile::Budd, AmbientMood::Contemplative, 7, OrbitMode::Pendulum, 0.36f,
      0.56f, 0.48f, 0.56f, 0.54f,
      {{
          { BayEngine::SixAM,      7, "", 0.76f,  0.00f, 0.30f, 36, 53, true, 0.40f, 4.5f, 0.93f, false, 0.20f, 8.0f, 0.42f, 0, false, 0.22f, 0, true,  6800.0f, 30.0f },
          { BayEngine::Pianobook,  6, "LD CS80-Ish", 0.80f, -0.22f, 0.46f, 50, 65, true, 0.46f, 5.2f, 0.94f, false, 0.24f, 8.5f, 0.44f, 0, false, 0.22f, 0, true, 11500.0f, 65.0f },
          { BayEngine::Pianobook,  6, "Reel to Reel Tape Piano", 0.92f, 0.20f, 0.48f, 62, 79, true, 0.42f, 4.2f, 0.93f, true, 0.26f, 7.5f, 0.44f, 0, false, 0.22f, 0, true, 13500.0f, 75.0f },
          { BayEngine::Pianobook,  9, "Ash Clouds", 0.64f, -0.24f, 0.52f, 70, 86, true, 0.38f, 6.2f, 0.94f, false, 0.28f, 9.0f, 0.46f, 0, true, 0.30f, 0, true, 11000.0f, 140.0f }
      }}, 6, 0.78f, 0.18f, 0.50f, 0x5A111994ULL },

    // 4: Blade Runner Rain (Vangelis CS-80 brass swells + Tear in Rain + living Jikasei Washi Rain!)
    { "05 - Blade Runner Rain (CS-80)", AmbientProfile::Radigue, AmbientMood::Bright, 0, OrbitMode::Figure8, 0.38f,
      0.56f, 0.52f, 0.26f, 0.68f,
      {{
          { BayEngine::ModernPad,  6, "", 0.76f,  0.00f, 0.38f, 36, 53, false, 0.24f, 6.0f, 0.93f, false, 0.22f, 10.0f, 0.44f, 3, false, 0.22f, 0, true,  8400.0f, 30.0f },
          { BayEngine::Pianobook,  0, "K4-VangelsisA", 0.86f, -0.22f, 0.54f, 48, 65, true, 0.30f, 6.5f, 0.94f, true, 0.34f, 11.0f, 0.52f, 0, false, 0.24f, 0, true, 14500.0f, 60.0f },
          { BayEngine::Pianobook,  8, "K4-TearInRain", 0.88f, 0.22f, 0.56f, 60, 77, false, 0.28f, 6.0f, 0.93f, true, 0.40f, 11.0f, 0.56f, 0, false, 0.22f, 0, true, 15500.0f, 80.0f },
          { BayEngine::Jikasei,    3, "", 0.74f,  0.00f, 0.58f, 67, 86, false, 0.24f, 7.5f, 0.93f, false, 0.30f, 10.0f, 0.48f, 0, true, 0.36f, 0, true, 14000.0f, 140.0f }
      }}, 3, 0.86f, 0.28f, 0.60f, 0xB1AD1982ULL },

    // 5: Kyoto Acoustic Harmonics (Tactile plucked Steel String Guitar Harmonics + Flute/Violin + Glockenspiel!)
    { "06 - Kyoto Acoustic Harmonics", AmbientProfile::Kankyo, AmbientMood::Calm, 9, OrbitMode::DrunkWalk, 0.34f,
      0.60f, 0.46f, 0.14f, 0.52f,
      {{
          { BayEngine::Pianobook,  7, "NFO ISO - Celli Swells", 0.72f, 0.00f, 0.34f, 38, 55, false, 0.20f, 5.0f, 0.91f, false, 0.20f, 7.0f, 0.40f, 0, false, 0.24f, 0, true,  8600.0f, 35.0f },
          { BayEngine::Pianobook,  2, "Flute+violin Sustain", 0.80f, -0.24f, 0.48f, 54, 68, false, 0.24f, 5.2f, 0.92f, true, 0.28f, 8.0f, 0.44f, 0, false, 0.22f, 0, true, 14500.0f, 85.0f },
          { BayEngine::Pianobook,  5, "MG Steel String Harmonics", 0.96f, 0.20f, 0.50f, 62, 81, true, 0.24f, 4.4f, 0.91f, true, 0.30f, 7.5f, 0.44f, 0, false, 0.20f, 0, true, 17800.0f, 75.0f },
          { BayEngine::Pianobook,  8, "K4-GlockClock", 0.66f, -0.26f, 0.56f, 74, 92, false, 0.22f, 6.0f, 0.92f, true, 0.36f, 9.0f, 0.48f, 0, true, 0.26f, 0, true, 17500.0f, 160.0f }
      }}, 3, 0.76f, 0.20f, 0.48f, 0x47070198ULL },

    // 6: Disintegration Loops (William Basinski — repeating Reel-to-Reel Piano & String loops aging on tape!)
    { "07 - Disintegration Loops", AmbientProfile::Eno, AmbientMood::Contemplative, 5, OrbitMode::Circle, 0.34f,
      0.54f, 0.44f, 0.66f, 0.56f,
      {{
          { BayEngine::Pianobook,  7, "NFO ISO - Celli Swells", 0.78f, 0.00f, 0.38f, 36, 53, true, 0.50f, 7.2f, 0.96f, false, 0.22f, 9.0f, 0.42f, 0, false, 0.20f, 0, true,  7400.0f, 40.0f },
          { BayEngine::Pianobook,  2, "NFO ISO - Viola Swells", 0.82f, -0.22f, 0.48f, 52, 66, true, 0.56f, 6.4f, 0.965f, false, 0.24f, 8.5f, 0.42f, 0, false, 0.20f, 0, true, 11500.0f, 75.0f },
          { BayEngine::Pianobook,  6, "Reel to Reel Tape Piano", 0.90f, 0.20f, 0.52f, 62, 78, true, 0.54f, 7.8f, 0.965f, true, 0.26f, 9.5f, 0.46f, 0, false, 0.22f, 0, true, 12800.0f, 85.0f },
          { BayEngine::Pianobook,  2, "RJS Vocal Pads", 0.64f, -0.20f, 0.54f, 70, 86, true, 0.48f, 8.6f, 0.96f, false, 0.28f, 9.0f, 0.44f, 0, true, 0.28f, 0, true, 10800.0f, 130.0f }
      }}, 6, 0.82f, 0.16f, 0.52f, 0xBA512001ULL },

    // 7: Stars of the Lid (Monumental Orchestral Strings, Aleatory Textures & Wind Swells!)
    { "08 - Stars of the Lid (Strings)", AmbientProfile::Radigue, AmbientMood::Contemplative, 9, OrbitMode::Lissajous, 0.40f,
      0.56f, 0.44f, 0.28f, 0.68f,
      {{
          { BayEngine::Pianobook,  7, "NFO ISO - Celli Swells", 0.84f, 0.00f, 0.46f, 33, 52, false, 0.26f, 8.5f, 0.94f, false, 0.24f, 11.0f, 0.45f, 3, false, 0.24f, 0, true,  7800.0f, 30.0f },
          { BayEngine::Pianobook,  2, "NFO ISO - Violin Swells", 0.84f, -0.24f, 0.56f, 52, 68, true, 0.30f, 7.5f, 0.94f, true, 0.36f, 13.0f, 0.52f, 1, false, 0.26f, 0, true, 13500.0f, 70.0f },
          { BayEngine::Pianobook,  2, "Aleatory Strings", 0.82f, 0.24f, 0.58f, 62, 78, true, 0.32f, 6.5f, 0.94f, true, 0.32f, 11.0f, 0.50f, 0, false, 0.26f, 0, true, 14500.0f, 90.0f },
          { BayEngine::Pianobook,  9, "NFO ISO - Wind Swells", 0.68f, -0.14f, 0.60f, 69, 86, false, 0.28f, 8.0f, 0.94f, true, 0.38f, 12.0f, 0.50f, 0, true, 0.34f, 0, true, 12500.0f, 130.0f }
      }}, 3, 0.88f, 0.26f, 0.62f, 0x50712007ULL },

    // 8: Homemade Bio-Field (Jikasei household recordings + Ampex Droplets + Shivering Keys!)
    { "09 - Homemade Bio-Field", AmbientProfile::Eno, AmbientMood::Calm, 2, OrbitMode::DrunkWalk, 0.42f,
      0.58f, 0.52f, 0.24f, 0.56f,
      {{
          { BayEngine::Jikasei,    0, "", 0.84f,  0.00f, 0.36f, 38, 55, false, 0.24f, 6.0f, 0.93f, false, 0.24f, 8.5f, 0.44f, 0, false, 0.26f, 0, true, 10500.0f, 35.0f },
          { BayEngine::Jikasei,    2, "", 0.80f, -0.24f, 0.48f, 52, 66, true, 0.30f, 6.5f, 0.93f, false, 0.28f, 9.5f, 0.48f, 0, true, 0.32f, 0, true, 13500.0f, 70.0f },
          { BayEngine::Pianobook,  6, "Shivering Keys", 0.88f, 0.22f, 0.54f, 62, 78, false, 0.28f, 5.5f, 0.93f, true, 0.36f, 9.5f, 0.52f, 0, false, 0.22f, 0, true, 16500.0f, 80.0f },
          { BayEngine::Pianobook,  8, "Droplets", 0.74f, -0.24f, 0.56f, 70, 88, false, 0.26f, 7.5f, 0.94f, true, 0.34f, 10.5f, 0.48f, 0, true, 0.36f, 0, true, 16000.0f, 140.0f }
      }}, 1, 0.82f, 0.24f, 0.54f, 0xB10F1E1DULL },

    // 9: Neon Tokyo DX & Glass (1980s Yoshimura FM DX E-Piano + Rhodes + Spring Rainfall + 6AM Glass!)
    { "10 - Neon Tokyo DX & Glass", AmbientProfile::Kankyo, AmbientMood::Bright, 4, OrbitMode::Circle, 0.34f,
      0.64f, 0.48f, 0.14f, 0.52f,
      {{
          { BayEngine::SixAM,      1, "", 0.72f,  0.00f, 0.30f, 40, 56, false, 0.20f, 4.5f, 0.91f, false, 0.20f, 7.0f, 0.40f, 0, false, 0.22f, 0, true,  8600.0f, 35.0f },
          { BayEngine::Pianobook,  6, "KB Rhode Less Traveled", 0.86f, -0.24f, 0.44f, 52, 67, true, 0.24f, 4.8f, 0.91f, false, 0.24f, 7.5f, 0.42f, 0, false, 0.20f, 0, true, 15500.0f, 65.0f },
          { BayEngine::Pianobook,  5, "KB DX Epiano", 0.92f, 0.24f, 0.48f, 64, 82, false, 0.22f, 4.2f, 0.91f, true, 0.28f, 7.5f, 0.44f, 0, false, 0.20f, 0, true, 17800.0f, 75.0f },
          { BayEngine::Pianobook,  8, "05 Rainfall", 0.70f, -0.26f, 0.56f, 74, 92, false, 0.22f, 5.5f, 0.92f, true, 0.36f, 9.0f, 0.48f, 0, true, 0.28f, 0, true, 17500.0f, 150.0f }
      }}, 4, 0.76f, 0.24f, 0.48f, 0x70E70198ULL },

    // 10: Celtic Hurdy & Ocean (Galician Hurdy-Gurdy + Poseidon's Pull + Flute/Violin Waves + Ice Birds!)
    { "11 - Celtic Hurdy & Ocean", AmbientProfile::Radigue, AmbientMood::Calm, 2, OrbitMode::DrunkWalk, 0.42f,
      0.56f, 0.50f, 0.24f, 0.64f,
      {{
          { BayEngine::Pianobook,  1, "Galician_hurdy-gurdy", 0.82f, 0.00f, 0.44f, 38, 55, false, 0.26f, 7.5f, 0.94f, false, 0.24f, 10.5f, 0.44f, 3, false, 0.24f, 0, true,  9200.0f, 30.0f },
          { BayEngine::Pianobook,  9, "Poseidon's Pull", 0.84f, -0.22f, 0.54f, 50, 66, true, 0.30f, 8.0f, 0.94f, true, 0.32f, 11.5f, 0.50f, 0, false, 0.26f, 0, true, 13000.0f, 65.0f },
          { BayEngine::Pianobook,  2, "Flute+violin waves", 0.86f, 0.22f, 0.56f, 62, 78, false, 0.26f, 7.0f, 0.93f, true, 0.36f, 11.0f, 0.52f, 0, false, 0.24f, 0, true, 15500.0f, 90.0f },
          { BayEngine::Pianobook,  0, "Ice Pack Birds", 0.70f, -0.18f, 0.58f, 72, 90, false, 0.24f, 8.0f, 0.94f, false, 0.32f, 11.0f, 0.48f, 0, true, 0.36f, 0, true, 16500.0f, 150.0f }
      }}, 1, 0.86f, 0.24f, 0.58f, 0xCE171C00ULL },

    // 11: Interstellar Orbital (Soaring Interstellar Organ/Keys + Orion Belt + AirVoice + 6AM Grain Tide!)
    { "12 - Interstellar Orbital", AmbientProfile::Budd, AmbientMood::Bright, 4, OrbitMode::Lissajous, 0.44f,
      0.60f, 0.54f, 0.16f, 0.70f,
      {{
          { BayEngine::Pianobook,  7, "PD Orion Belt", 0.82f, 0.00f, 0.42f, 38, 55, false, 0.24f, 6.0f, 0.93f, true, 0.28f, 11.0f, 0.50f, 3, true, 0.28f, 2, true,  9800.0f, 30.0f },
          { BayEngine::Pianobook,  2, "K4-AirVoice", 0.82f, -0.24f, 0.54f, 52, 67, false, 0.28f, 6.5f, 0.94f, true, 0.38f, 11.0f, 0.56f, 0, true, 0.34f, 0, true, 15500.0f, 80.0f },
          { BayEngine::Pianobook,  6, "KB Interstellar On A Budget", 0.90f, 0.24f, 0.56f, 62, 80, true, 0.28f, 5.8f, 0.93f, true, 0.42f, 12.0f, 0.58f, 1, true, 0.32f, 1, true, 17500.0f, 90.0f },
          { BayEngine::SixAM,      3, "", 0.66f, -0.28f, 0.62f, 74, 92, false, 0.26f, 7.0f, 0.94f, true, 0.48f, 13.0f, 0.62f, 0, true, 0.40f, 1, true, 16500.0f, 160.0f }
      }}, 7, 0.86f, 0.36f, 0.62f, 0x02B12026ULL }
}};

} // namespace

const AmbientWorldPreset& getWorldPreset (int index) noexcept
{
    return kWorldPresets[static_cast<size_t> (std::clamp (index, 0, kNumWorldPresets - 1))];
}

int defaultWorldIndexForProfile (AmbientProfile profile) noexcept
{
    switch (profile) {
        case AmbientProfile::Eno:     return 0; // 01 - Airports (Tape Loops)
        case AmbientProfile::Kankyo:  return 2; // 03 - Nine Post Cards (Kankyo)
        case AmbientProfile::Budd:    return 1; // 02 - Plateaux of Mirror (Budd)
        case AmbientProfile::Radigue: return 4; // 05 - Blade Runner Rain (CS-80)
    }
    return 0;
}

//==============================================================================
AmbientEnsembleRack::AmbientEnsembleRack()
    : Thread ("AetherPianobookLoader"),
      libraryFolder (defaultPianobookFolder())
{
    // Zero disk I/O and zero background threads during AU instantiation!
}

AmbientEnsembleRack::~AmbientEnsembleRack()
{
    cancelRequested.store (true, std::memory_order_release);
    signalThreadShouldExit();
    notify();
    if (isThreadRunning())
        stopThread (5000);
}

void AmbientEnsembleRack::ensureBackgroundReady (bool autoLoadDefaultWorld)
{
    if (cancelRequested.load (std::memory_order_acquire))
        return;

    bool shouldStart = false;
    {
        std::lock_guard lock (startMutex);
        if (! workerStarted.load (std::memory_order_relaxed)) {
            workerStarted.store (true, std::memory_order_release);
            scanRequested.store (true, std::memory_order_release);
            shouldStart = true;
        }
    }

    if (autoLoadDefaultWorld && ! defaultWorldQueued.exchange (true, std::memory_order_acq_rel))
        queueWorldPianobooks (0); // Music for Airports default

    if (shouldStart)
        startThread (juce::Thread::Priority::low);
    else
        notify();
}

void AmbientEnsembleRack::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    const size_t cap = static_cast<size_t> (std::max (512, maxBlockSize));
    for (size_t i = 0; i < 4; ++i) {
        bays[i].prepare (sr, maxBlockSize);
        bayBufL[i].assign (cap, 0.0f);
        bayBufR[i].assign (cap, 0.0f);
    }
    sendBufL.assign (cap, 0.0f);
    sendBufR.assign (cap, 0.0f);
    firmament.prepare (sr);
    reset();
}

void AmbientEnsembleRack::reset() noexcept
{
    for (auto& b : bays)
        b.reset();
    firmament.clear();
    meterPeakL.store (0.0f, std::memory_order_relaxed);
    meterPeakR.store (0.0f, std::memory_order_relaxed);
}

void AmbientEnsembleRack::setPianobookFolder (const juce::File& folder)
{
    {
        std::lock_guard lock (catalogMutex);
        libraryFolder = folder;
    }
    scanRequested.store (true, std::memory_order_release);
    ensureBackgroundReady (false);
    notify();
}

juce::File AmbientEnsembleRack::getPianobookFolder() const
{
    std::lock_guard lock (catalogMutex);
    return libraryFolder;
}

std::vector<PianobookEntry> AmbientEnsembleRack::getCatalogSnapshot() const
{
    std::lock_guard lock (catalogMutex);
    return catalog;
}

int AmbientEnsembleRack::findCatalogIndexByHint (const juce::String& hint) const
{
    if (hint.isEmpty())
        return -1;
    std::lock_guard lock (catalogMutex);
    for (size_t i = 0; i < catalog.size(); ++i)
        if (catalog[i].displayName.containsIgnoreCase (hint))
            return static_cast<int> (i);
    for (size_t i = 0; i < catalog.size(); ++i)
        if (catalog[i].filePath.containsIgnoreCase (hint))
            return static_cast<int> (i);
    return -1;
}

void AmbientEnsembleRack::queueWorldPianobooks (int worldIndex)
{
    const auto& w = getWorldPreset (worldIndex);
    bool anyQueued = false;
    {
        std::lock_guard lock (queueMutex);
        for (int i = 0; i < 4; ++i) {
            const auto& sl = w.layers[static_cast<size_t> (i)];
            if (sl.engine == BayEngine::Pianobook && sl.pianobookHint[0] != '\0') {
                // If switching to a different Pianobook instrument, clear stale instrument immediately
                if (! loadedNames[static_cast<size_t> (i)].containsIgnoreCase (sl.pianobookHint)) {
                    bays[static_cast<size_t> (i)].publishPianobookInstrument ({});
                    loadedNames[static_cast<size_t> (i)] = {};
                    loadedPaths[static_cast<size_t> (i)] = {};
                }
                loadQueue.erase (std::remove_if (loadQueue.begin(), loadQueue.end(),
                                                 [i] (const LoadRequest& r) { return r.bay == i; }),
                                 loadQueue.end());
                loadQueue.push_back ({ i, juce::File(), juce::String (sl.pianobookHint) });
                loadingFlags[static_cast<size_t> (i)].store (true, std::memory_order_relaxed);
                anyQueued = true;
            }
        }
    }
    if (anyQueued)
        ensureBackgroundReady (false);
}

void AmbientEnsembleRack::requestPianobookLoad (int bayIndex, const juce::File& file)
{
    if (bayIndex < 0 || bayIndex >= 4 || ! file.existsAsFile())
        return;
    {
        std::lock_guard lock (queueMutex);
        loadQueue.erase (std::remove_if (loadQueue.begin(), loadQueue.end(),
                                         [bayIndex] (const LoadRequest& r) { return r.bay == bayIndex; }),
                         loadQueue.end());
        loadQueue.push_back ({ bayIndex, file, {} });
        loadedPaths[static_cast<size_t> (bayIndex)] = file.getFullPathName();
        loadingFlags[static_cast<size_t> (bayIndex)].store (true, std::memory_order_relaxed);
    }
    ensureBackgroundReady (false);
    notify();
}

void AmbientEnsembleRack::requestPianobookCatalogIndex (int bayIndex, int catalogIndex)
{
    juce::File target;
    {
        std::lock_guard lock (catalogMutex);
        if (catalogIndex >= 0 && catalogIndex < static_cast<int> (catalog.size()))
            target = juce::File (catalog[static_cast<size_t> (catalogIndex)].filePath);
    }
    if (target.existsAsFile())
        requestPianobookLoad (bayIndex, target);
}

void AmbientEnsembleRack::setJikaseiPreset (int bayIndex, int presetIndex)
{
    if (bayIndex >= 0 && bayIndex < 4)
        bays[static_cast<size_t> (bayIndex)].prepareJikaseiPreset (presetIndex);
}

juce::String AmbientEnsembleRack::getBayPianobookName (int bayIndex) const
{
    if (bayIndex < 0 || bayIndex >= 4) return {};
    std::lock_guard lock (queueMutex);
    return loadedNames[static_cast<size_t> (bayIndex)];
}

juce::String AmbientEnsembleRack::getBayPianobookPath (int bayIndex) const
{
    if (bayIndex < 0 || bayIndex >= 4) return {};
    std::lock_guard lock (queueMutex);
    return loadedPaths[static_cast<size_t> (bayIndex)];
}

bool AmbientEnsembleRack::isBayLoading (int bayIndex) const noexcept
{
    if (bayIndex < 0 || bayIndex >= 4) return false;
    return loadingFlags[static_cast<size_t> (bayIndex)].load (std::memory_order_relaxed);
}

void AmbientEnsembleRack::run()
{
    while (! threadShouldExit() && ! cancelRequested.load (std::memory_order_acquire)) {
        if (scanRequested.exchange (false, std::memory_order_acq_rel)) {
            juce::File dir;
            {
                std::lock_guard lock (catalogMutex);
                dir = libraryFolder;
            }
            if (dir.isDirectory()) {
                auto scanned = scanPianobookFolder (dir, &cancelRequested);
                if (cancelRequested.load (std::memory_order_acquire) || threadShouldExit())
                    break;
                {
                    std::lock_guard lock (catalogMutex);
                    catalog = std::move (scanned);
                }
                catalogVersion.fetch_add (1, std::memory_order_release);
            }
        }

        LoadRequest req;
        bool hasReq = false;
        {
            std::lock_guard lock (queueMutex);
            if (! loadQueue.empty()) {
                req = loadQueue.front();
                loadQueue.erase (loadQueue.begin());
                hasReq = true;
            }
        }
        if (! hasReq) {
            wait (200);
            continue;
        }

        juce::File targetFile = req.file;
        if (! targetFile.existsAsFile() && req.hint.isNotEmpty()) {
            const int idx = findCatalogIndexByHint (req.hint);
            if (idx >= 0) {
                std::lock_guard lock (catalogMutex);
                if (idx < static_cast<int> (catalog.size()))
                    targetFile = juce::File (catalog[static_cast<size_t> (idx)].filePath);
            }
        }

        if (targetFile.existsAsFile() && ! cancelRequested.load (std::memory_order_acquire)) {
            auto loaded = loadPianobookInstrument (targetFile, &cancelRequested);
            if (! cancelRequested.load (std::memory_order_acquire) && loaded && loaded->valid()) {
                bays[static_cast<size_t> (req.bay)].publishPianobookInstrument (loaded);
                std::lock_guard lock (queueMutex);
                loadedNames[static_cast<size_t> (req.bay)] = loaded->name;
                loadedPaths[static_cast<size_t> (req.bay)] = targetFile.getFullPathName();
            }
        }
        loadingFlags[static_cast<size_t> (req.bay)].store (false, std::memory_order_relaxed);
    }
}

float AmbientEnsembleRack::bayPeak (int bayIndex) const noexcept
{
    if (bayIndex < 0 || bayIndex >= 4) return 0.0f;
    return bays[static_cast<size_t> (bayIndex)].lastPeak();
}

void AmbientEnsembleRack::render (float* mainL, float* mainR,
                                  const std::array<float*, 4>& stemL,
                                  const std::array<float*, 4>& stemR,
                                  const std::array<juce::MidiBuffer, 4>& partMidi,
                                  int numSamples, double bpm,
                                  const RackParams& params) noexcept
{
    if (mainL == nullptr || mainR == nullptr || numSamples <= 0)
        return;

    if (static_cast<int> (sendBufL.size()) < numSamples) {
        sendBufL.resize (static_cast<size_t> (numSamples), 0.0f);
        sendBufR.resize (static_cast<size_t> (numSamples), 0.0f);
        for (size_t b = 0; b < 4; ++b) {
            bayBufL[b].resize (static_cast<size_t> (numSamples), 0.0f);
            bayBufR[b].resize (static_cast<size_t> (numSamples), 0.0f);
        }
    }

    std::fill_n (mainL, numSamples, 0.0f);
    std::fill_n (mainR, numSamples, 0.0f);
    std::fill_n (sendBufL.data(), numSamples, 0.0f);
    std::fill_n (sendBufR.data(), numSamples, 0.0f);

    for (size_t b = 0; b < 4; ++b) {
        std::fill_n (bayBufL[b].data(), numSamples, 0.0f);
        std::fill_n (bayBufR[b].data(), numSamples, 0.0f);
        bays[b].render (bayBufL[b].data(), bayBufR[b].data(),
                        sendBufL.data(), sendBufR.data(),
                        partMidi[b], numSamples, bpm, params.bays[b]);

        const bool hasStem = (stemL[b] != nullptr && stemR[b] != nullptr);
        if (hasStem) {
            std::copy_n (bayBufL[b].data(), numSamples, stemL[b]);
            std::copy_n (bayBufR[b].data(), numSamples, stemR[b]);
        }

        // Split Stems: if enabled and this Multi-Output stem bus is active, don't double it into Main!
        if (! (params.splitStems && hasStem)) {
            for (int i = 0; i < numSamples; ++i) {
                mainL[i] += bayBufL[b][static_cast<size_t> (i)];
                mainR[i] += bayBufR[b][static_cast<size_t> (i)];
            }
        }
    }

    // Shared Firmament v2.0 Master Space Bus (100% wet send return)
    firmament::Targets ft;
    ft.mode = std::clamp (params.firmament.mode, 0, firmament::modeCount - 1);
    ft.delayMs = std::clamp (params.firmament.delayMs, 20.0f, 1200.0f);
    ft.warp = std::clamp (params.firmament.warp, 0.0f, 1.0f);
    ft.feedback = std::clamp (params.firmament.feedback, 0.0f, 0.96f);
    ft.density = std::clamp (params.firmament.density, 0.0f, 1.0f);
    ft.modRateHz = 0.22f;
    ft.modDepth = 0.34f;
    ft.lowCutHz = std::clamp (params.firmament.lowCutHz, 20.0f, 600.0f);
    ft.highCutHz = std::clamp (params.firmament.highCutHz, 1200.0f, 18000.0f);
    ft.width = 0.94f;
    ft.predelayMs = 18.0f;
    ft.vintage = 0.22f;
    ft.shimmer = std::clamp (params.firmament.shimmer, 0.0f, 1.0f);
    ft.mix = 1.0f;
    ft.freeze = params.firmament.freeze ? 1.0f : 0.0f;

    float* revPtrs[2] = { sendBufL.data(), sendBufR.data() };
    firmament.process (revPtrs, 2, numSamples, ft);

    const float targetGain = std::pow (10.0f, std::clamp (params.masterGainDb, -24.0f, 12.0f) / 20.0f) * 1.18f;
    const float targetRet = std::clamp (params.firmament.returnLevel, 0.0f, 1.0f);
    const float alpha = 1.0f - std::exp (-1.0f / (0.020f * static_cast<float> (sr)));

    float pkL = 0.0f, pkR = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        smoothMasterGain += alpha * (targetGain - smoothMasterGain);
        smoothReturn     += alpha * (targetRet  - smoothReturn);

        float l = (mainL[i] + sendBufL[static_cast<size_t> (i)] * smoothReturn * 0.85f) * smoothMasterGain;
        float r = (mainR[i] + sendBufR[static_cast<size_t> (i)] * smoothReturn * 0.85f) * smoothMasterGain;
        if (! std::isfinite (l)) l = 0.0f;
        if (! std::isfinite (r)) r = 0.0f;
        l = softCeiling (l);
        r = softCeiling (r);
        mainL[i] = l;
        mainR[i] = r;
        pkL = std::max (pkL, std::fabs (l));
        pkR = std::max (pkR, std::fabs (r));
    }

    meterPeakL.store (pkL, std::memory_order_relaxed);
    meterPeakR.store (pkR, std::memory_order_relaxed);
}

} // namespace aether_ambient
