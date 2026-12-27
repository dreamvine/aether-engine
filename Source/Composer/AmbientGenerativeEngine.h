#pragma once

#include "Capture/MidiCaptureBuffer.h"
#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace aether_ambient {

// 4 Core Generative Ambient Profiles
enum class AmbientProfile : int {
    Eno     = 0, // Phasing coprime tape-loop motifs (Airports / Discreet / Disintegration)
    Kankyo  = 1, // Tactile Japanese melodic minimalism (Yoshimura / Takada / Sakamoto)
    Budd    = 2, // Emotional chord progressions & singing melodies (Budd / Frahm / Rhubarb)
    Radigue = 3  // Cinematic orchestral swells, brass/strings & living field soundscapes
};

// 3 Non-dark Musical Mood Filters (zero dark/unsettling horror)
enum class AmbientMood : int {
    Calm          = 0, // Warm consonant maj9 / add9 / lush modal
    Bright        = 1, // Open Lydian / airy major 13
    Contemplative = 2  // Bittersweet Dorian / cinematic suspended minor-9th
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
    AutoArc = 0, // Intro -> Bloom -> Drift -> Decay over arcMinutes (immediate presence, gentle evolution!)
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
    int rootPc             = 1;     // 0=C, 1=Db, ..., 11=B
    bool freeRun           = false; // true = generate continuously even when DAW transport stopped
    bool usePrimeLoops     = false; // alternate prime-ratio tape loop timings

    // 5 Master Macros (0..1)
    float maDensity     = 0.56f; // Note density & phrasing activity (lower = more spacious Ma, higher = richer)
    float drift         = 0.45f; // Harmonic pace, orbit speed, humanize & expressive drift
    float tapeAge       = 0.25f; // Passed to Tape FX + subtle analog pitch drift
    float spaceShimmer  = 0.55f; // Passed to Shimmer & Firmament
    float manualArc     = 0.35f; // 0..1 when ArcMode::Manual

    ArcMode arcMode     = ArcMode::AutoArc;
    float arcMinutes    = 12.0f; // 3..60 min (default 12 min)

    OrbitMode orbitMode = OrbitMode::Figure8;
    float orbitDepth    = 0.42f; // 0 = unity on all 4 corners, 1 = full sqrt(w_i) corner morph
    bool manualOrbit    = false; // true while user is dragging node directly on canvas
    float manualOrbitX  = 0.5f;
    float manualOrbitY  = 0.5f;

    std::array<bool, 4> layerEnabled {{ true, true, true, true }};
    std::array<LayerRegister, 4> registers {{
        { 37, 56 }, // L1 Bass/Bed
        { 50, 66 }, // L2 Harmony
        { 62, 79 }, // L3 Motif/Voice
        { 72, 91 }  // L4 Halo/Air
    }};
};

struct GenerativeTelemetry {
    std::atomic<bool>  isRunning      { false };
    std::atomic<float> orbitX         { 0.5f };
    std::atomic<float> orbitY         { 0.5f };
    std::atomic<float> arcProgress    { 0.0f };
    std::atomic<float> arcDensity     { 0.65f };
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
// Expressive 4-Profile Ambient Generative Engine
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

    // Stored musical phrase for authentic Eno/Basinski repeating & phasing tape loops
    struct TapeLoopMotif {
        int count = 0;
        std::array<int, 4> degrees {{ 0, 2, 4, 3 }};     // Index into active chord/scale
        std::array<double, 4> offsets {{ 0.0, 1.2, 2.6, 4.1 }};
        std::array<double, 4> durs {{ 2.8, 2.4, 3.2, 3.6 }};
        std::array<int, 4> vels {{ 68, 60, 74, 58 }};
    };

    static constexpr int kMaxPending = 192;
    static constexpr int kMaxActive  = 64;

    uint64_t nextRand64() noexcept;
    double rand01() noexcept;
    double randRange (double lo, double hi) noexcept;
    double randGaussian() noexcept;
    int randInt (int lo, int hi) noexcept;

    void rebuildHarmony (const GenerativeParams& params) noexcept;
    void advanceChordProgression (double nowSec, const GenerativeParams& params) noexcept;
    void buildEnoMotifs() noexcept;
    bool violatesHarmonyGuard (int candidateNote, int layer, double nowSec) const noexcept;
    int pickNoteFromPool (int layer, const int* pool, int poolLen, int preferredPitch,
                          const GenerativeParams& params, double nowSec) noexcept;
    int pickChordNote (int layer, int preferredPitch, const GenerativeParams& params, double nowSec) noexcept;
    int pickScaleNote (int layer, int preferredPitch, const GenerativeParams& params, double nowSec) noexcept;
    int pickBassRoot (int layer, const GenerativeParams& params) const noexcept;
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

    // Living harmonic progression state (active chord + parent scale)
    std::array<int, 7> scalePool {{ 1, 3, 5, 6, 8, 10, 0 }};
    int scalePoolSize = 7;
    std::array<int, 5> activeChord {{ 1, 5, 8, 0, 3 }};
    int activeChordSize = 5;
    int chordRootPc = 1;
    int chordStepIndex = 0;
    double nextChordSec = 10.0;

    int lastProfile = -1;
    int lastMood = -1;
    int lastRootPc = -1;

    double lastSemitoneClashSec = -120.0;

    // Per-layer scheduling clocks & state (starts IMMEDIATELY!)
    std::array<double, 4> nextLayerSec {{ 0.02, 0.18, 0.50, 1.25 }};
    std::array<int, 4>    layerCycleCount {{ 0, 0, 0, 0 }};
    std::array<int, 4>    layerLastNote {{ 49, 60, 72, 80 }};
    std::array<TapeLoopMotif, 4> enoMotifs {};

    // Lyrical phrase state (Budd & Kankyo singing contours)
    int buddPhraseRemaining = 0;
    int buddLastMotifNote = 70;
    int buddContourDir = 1;

    // Continuous CC1 / CC11 / CC74 & expressive pitch drift clocks
    double nextCcSec = 0.0;
    std::array<double, 4> ccPhases {{ 0.0, 1.7, 3.4, 5.1 }};

    // Orbit engine state
    double orbitPhase = 0.0;
    float drunkX = 0.5f, drunkY = 0.5f;
    float drunkVx = 0.014f, drunkVy = -0.011f;
    DrawnOrbitPath drawnOrbit;

    std::array<PendingEvent, kMaxPending> pending {};
    std::array<ActiveNote, kMaxActive> activeNotes {};
    std::atomic<bool> panicPending { false };
    std::atomic<bool> restartArcPending { false };
};

} // namespace aether_ambient
