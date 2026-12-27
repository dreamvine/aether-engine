#pragma once

#include "Capture/MidiCaptureBuffer.h"
#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace aether_ambient {

// 4 Core Generative Ambient Profiles from Section 4 of the Blueprint
enum class AmbientProfile : int {
    Eno     = 0, // Coprime tape loops (23.5 / 25.9 / 29.9 / 31.8 s), Music for Airports / Discreet Music
    Kankyo  = 1, // Japanese environmental music (Yoshimura / Ashikawa), deep Ma stillness
    Budd    = 2, // Soft-pedal yearning piano + shimmer (Harold Budd / Nils Frahm / The Pearl)
    Radigue = 3  // Near-static just-intonation beating drones + field swells (Radigue / Stars of the Lid / Roden)
};

// 3 Non-dark Musical Mood Filters (zero dark/unsettling horror)
enum class AmbientMood : int {
    Calm          = 0, // Warm consonant maj7/add9 / pentatonic
    Bright        = 1, // Open Lydian / airy major
    Contemplative = 2  // Bittersweet Dorian / suspended minor-9th
};

enum class OrbitMode : int {
    Circle     = 0,
    Figure8    = 1,
    Lissajous  = 2, // 2:3
    DrunkWalk  = 3, // sigma 0.01-0.05/s
    Pendulum   = 4,
    Drawn      = 5  // User-drawn Catmull-Rom path (<= 256 points)
};

enum class ArcMode : int {
    AutoArc = 0, // Intro -> Bloom -> Drift -> Decay over arcMinutes (3..60 min)
    Endless = 1, // Continuous installation loop oscillating gently in Bloom/Drift
    DayMode = 2, // Reflection-inspired wall-clock circadian density curve
    Manual  = 3  // User scrubs arcProgress directly (0..1)
};

enum class ArcStage : int {
    Intro = 0, // 0..15%
    Bloom = 1, // 15..45%
    Drift = 2, // 45..80%
    Decay = 3  // 80..100%
};

struct LayerRegister {
    int loNote = 37;
    int hiNote = 56;
};

struct GenerativeParams {
    AmbientProfile profile = AmbientProfile::Eno;
    AmbientMood    mood    = AmbientMood::Calm;
    int rootPc             = 1;     // 0=C, 1=Db (Music for Airports default!), ..., 11=B
    bool freeRun           = false; // true = generate continuously even when DAW transport stopped
    bool usePrimeLoops     = false; // false = 23.5/25.9/29.9/31.8 s; true = 17.3/22.9/29.3/37.9 s

    // 5 Master Macros (0..1)
    float maDensity     = 0.45f; // Note prob x0.25..1.5, rests x2.0..0.6 (higher = denser, lower = more Ma)
    float drift         = 0.42f; // Orbit speed, pool rotation, humanize x0.5..2
    float tapeAge       = 0.25f; // Passed to Tape FX + subtle analog pitch drift
    float spaceShimmer  = 0.55f; // Passed to Shimmer & Firmament
    float manualArc     = 0.25f; // 0..1 when ArcMode::Manual

    ArcMode arcMode     = ArcMode::AutoArc;
    float arcMinutes    = 12.0f; // 3..60 min (default 12 min)

    OrbitMode orbitMode = OrbitMode::Figure8;
    float orbitDepth    = 0.58f; // 0 = unity on all 4 corners, 1 = full sqrt(w_i) corner morph
    bool manualOrbit    = false; // true while user is dragging node directly on canvas
    float manualOrbitX  = 0.5f;
    float manualOrbitY  = 0.5f;

    std::array<bool, 4> layerEnabled {{ true, true, true, true }};
    std::array<LayerRegister, 4> registers {{
        { 37, 56 }, // L1 Db2-Ab3
        { 53, 65 }, // L2 F3-F4
        { 68, 75 }, // L3 Ab4-Eb5
        { 72, 92 }  // L4 C5-Ab6
    }};
};

struct GenerativeTelemetry {
    std::atomic<bool>  isRunning      { false };
    std::atomic<float> orbitX         { 0.5f };
    std::atomic<float> orbitY         { 0.5f };
    std::atomic<float> arcProgress    { 0.0f };
    std::atomic<float> arcDensity     { 0.45f };
    std::atomic<int>   arcStage       { 0 };
    std::atomic<float> tapeAgeBonus   { 0.0f };
    std::atomic<uint64_t> activeSeed  { 0xE10A1979ULL };

    std::array<std::atomic<float>, 4> cornerGain {};
    std::array<std::atomic<float>, 4> arcLayerGate {};
    std::array<std::atomic<int>, 4>   lastNote {};
    std::array<std::atomic<float>, 4> lastVel {};
    std::array<std::atomic<uint32_t>, 4> noteTriggerSerial {};
    std::atomic<uint16_t> pitchPoolMask { 0 };
};

// Thread-safe drawn orbit path storage (<= 256 points, Catmull-Rom sampled on audio thread)
class DrawnOrbitPath {
public:
    struct Pt { float x = 0.5f, y = 0.5f; };
    static constexpr int kMaxPoints = 256;

    void setPoints (const std::vector<Pt>& pts);
    void sample (float t01, float& outX, float& outY) const noexcept;
    bool hasPath() const noexcept { return count.load (std::memory_order_acquire) >= 3; }

private:
    std::array<Pt, kMaxPoints> points {};
    std::atomic<int> count { 0 };
};

//==============================================================================
// Authentic Ambient Generative Engine (Free-Seconds Clock, 4 Profiles, Arc, Orbit)
//==============================================================================
class AmbientGenerativeEngine {
public:
    AmbientGenerativeEngine();

    void prepare (double sampleRate);
    void resetPlayback() noexcept;
    void reseed (uint64_t newSeed) noexcept;
    void requestPanic() noexcept { panicPending.store (true, std::memory_order_release); }
    void restartArc() noexcept   { restartArcPending.store (true, std::memory_order_release); }

    DrawnOrbitPath& getDrawnOrbit() noexcept { return drawnOrbit; }
    const DrawnOrbitPath& getDrawnOrbit() const noexcept { return drawnOrbit; }

    // Generates per-layer MIDI buffers (channels 1..4), computes smooth per-layer corner+arc gains,
    // and mirrors events into rolling MIDI capture + optional live CoreMIDI router FIFO!
    void processBlock (std::array<juce::MidiBuffer, 4>& outPartMidi,
                       std::array<float, 4>& outLayerMixGain,
                       const juce::MidiBuffer& incomingHostMidi,
                       int numSamples,
                       bool hostPlaying,
                       double hostBpm,
                       const GenerativeParams& params,
                       GenerativeTelemetry& telemetry,
                       aether::MidiCaptureFifo& captureFifo,
                       aether::MidiCaptureFifo* liveRouterFifo) noexcept;

private:
    struct ActiveNote {
        bool active = false;
        int layer = 0;
        int note = 60;
        double offTimeSec = 0.0;
    };

    struct PendingEvent {
        bool used = false;
        double timeSec = 0.0;
        int layer = 0;
        uint8_t status = 0;
        uint8_t d1 = 0;
        uint8_t d2 = 0;
    };

    static constexpr int kMaxPending = 128;
    static constexpr int kMaxActive  = 64;

    uint64_t nextRand64() noexcept;
    double rand01() noexcept;
    double randRange (double lo, double hi) noexcept;
    double randGaussian() noexcept;
    int randInt (int lo, int hi) noexcept;

    void rebuildPitchPool (const GenerativeParams& params) noexcept;
    void mutatePitchPool (const GenerativeParams& params) noexcept;
    bool violatesHarmonyGuard (int candidateNote, int layer, double nowSec) const noexcept;
    int pickSafeNoteInRegister (int layer, int preferredPitch, const GenerativeParams& params, double nowSec) noexcept;
    void scheduleNote (int layer, int note, int velocity, double onTimeSec, double durationSec) noexcept;
    void scheduleCC (int layer, int ccNum, int ccVal, double timeSec) noexcept;
    void schedulePitchBend (int layer, int pb14, double timeSec) noexcept;

    void tickEnoLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept;
    void tickKankyoLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept;
    void tickBuddLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept;
    void tickRadigueLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept;
    void tickBreathingCCs (double nowSec, float arcA, const GenerativeParams& params) noexcept;
    void updateOrbit (double dtSec, const GenerativeParams& params, float& outX, float& outY) noexcept;
    float computeArcDensity (double arcP, ArcMode mode, ArcStage& outStage,
                             std::array<float, 4>& outLayerGates, float& outTapeAgeBonus) const noexcept;

    double sr = 48000.0;
    double clockSec = 0.0;
    double arcElapsedSec = 0.0;
    bool wasRunning = false;

    uint64_t rngState = 0xE10A19792026ULL;
    uint64_t currentSeed = 0xE10A1979ULL;

    // Active pitch pool (up to 7 pitch classes in 0..11)
    std::array<int, 7> pitchPool {{ 1, 5, 8, 0, 3, 1, 8 }};
    int pitchPoolSize = 5;
    int lastProfile = -1;
    int lastMood = -1;
    int lastRootPc = -1;

    // Semitone clash limiter (C/Db max once per 60 s per Section 4!)
    double lastSemitoneClashSec = -120.0;

    // Per-layer scheduling clocks & state
    std::array<double, 4> nextLayerSec {{ 0.2, 2.4, 5.8, 9.2 }};
    std::array<int, 4>    layerCycleCount {{ 0, 0, 0, 0 }};
    std::array<int, 4>    layerLastNote {{ 49, 60, 72, 80 }};
    std::array<int, 4>    layerNoteChoice {{ 0, 1, 2, 3 }};

    // Budd lyrical phrase state (3-5 slow singing notes with generous rest)
    int buddPhraseRemaining = 0;
    int buddLastMotifNote = 70;
    int buddContourDir = 1;

    // Continuous CC1 / CC11 / CC74 & Radigue beating pitch-bend clocks
    double nextCcSec = 0.0;
    std::array<double, 4> ccPhases {{ 0.0, 1.7, 3.4, 5.1 }};

    // Orbit engine state
    double orbitPhase = 0.0;
    float drunkX = 0.5f, drunkY = 0.5f;
    float drunkVx = 0.012f, drunkVy = -0.009f;
    DrawnOrbitPath drawnOrbit;

    // Queues & active notes
    std::array<PendingEvent, kMaxPending> pending {};
    std::array<ActiveNote, kMaxActive> activeNotes {};
    std::atomic<bool> panicPending { false };
    std::atomic<bool> restartArcPending { false };
};

} // namespace aether_ambient
