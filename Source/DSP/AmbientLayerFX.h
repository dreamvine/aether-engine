#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace aether_ambient {

//==============================================================================
// Section 5 & 7: Frippertronics + Basinski Tape Disintegration Engine
// in -> Pre-emphasis -> Gain-compensated saturation -> Feedback loop:
//   [Delay 2.5-16s, 4-pt Hermite, Wow + Flutter + Drift] -> De-emphasis
//   -> 1-pole HP (20-60 Hz) -> 1-pole LP (4-18 kHz) -> Soft clip
//   -> Oxide dropout VCA + permanent wear map + splice -> Azimuth R micro-delay
//   -> x feedback (0.88-1.0) + pink-shaped hiss -> equal-power Dry/Wet
//==============================================================================
struct TapeFXParams {
    bool enabled          = false;
    float mix             = 0.35f;    // 0..1 equal-power
    float delayTimeSec    = 6.0f;     // 2.5..16.0 s (Discreet Music ~6s)
    float feedback        = 0.94f;    // 0.88..0.992 disint, 0.993..0.999 hold, 1.0 freeze
    float preEmphasisDb   = 4.0f;     // 0..9 dB @ 3 kHz
    float driveDb         = 4.0f;     // 0..18 dB gain-compensated
    float perPassHighCut  = 12000.0f; // 4000..18000 Hz (swept 16->4 kHz by Tape Age)
    float perPassLowCut   = 30.0f;    // 20..60 Hz
    float wowRateHz       = 0.45f;    // 0.15..0.8 Hz
    float wowDepthCents   = 6.0f;     // 0..18 cents
    float flutterRateHz   = 7.0f;     // 4..12 Hz
    float flutterDepthCts = 1.5f;     // 0..5 cents
    float dropoutPmax     = 0.18f;    // 0.05..0.60
    float dropoutDepthDb  = -9.0f;    // -24..-3 dB
    float hissDb          = -74.0f;   // -84..-54 dBFS
    float tapeAgeMacro    = 0.25f;    // 0..1 master Tape Age macro modulation
};

class TapeDisintegrationFX {
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* left, float* right, int numSamples, const TapeFXParams& params) noexcept;

private:
    float readHermite (const std::vector<float>& buf, double readPos) const noexcept;
    float nextNoise() noexcept;
    float nextPinkHiss() noexcept;

    double sr = 48000.0;
    int maxDelaySamples = 0;
    std::vector<float> bufL, bufR;
    int writePos = 0;

    // Permanent oxide wear damage map at ~10 ms resolution (1600 slots for 16 s loop)
    static constexpr int kWearSlots = 1600;
    std::array<float, kWearSlots> wearGain {};
    int passCounter = 0;
    double samplesInPass = 0.0;

    // Dropout VCA envelope state
    enum class DropStage : uint8_t { Idle, Attack, Hold, Release };
    DropStage dropStage = DropStage::Idle;
    float dropEnv = 0.0f;
    float dropTargetGain = 1.0f;
    float dropAtkInc = 0.001f;
    float dropRelInc = 0.0005f;
    int dropHoldLeft = 0;
    int dropCheckCounter = 0;

    // Modulation oscillators (Wow 2-sine + rate walk, Flutter + noise, Azimuth walk)
    double wowPhase1 = 0.0, wowPhase2 = 1.13, wowWalkPhase = 0.0;
    double flutterPhase = 0.0;
    float flutterNoiseLp = 0.0f;
    double azimuthWalkPhase = 0.37;
    float smoothDelaySamples = 288000.0f;

    // Pre/de-emphasis & per-pass 1-pole filters + azimuth R-only LP
    float preLpL = 0.0f, preLpR = 0.0f;
    float deLpL  = 0.0f, deLpR  = 0.0f;
    float hpL    = 0.0f, hpR    = 0.0f;
    float lpL    = 0.0f, lpR    = 0.0f;
    float azLpR  = 0.0f;
    std::array<float, 32> azBufR {};
    int azWrite = 0;

    // Pink noise + shelf state
    uint32_t rng = 0x5A17F3B1u;
    float pk0 = 0.0f, pk1 = 0.0f, pk2 = 0.0f, pkShelfLp = 0.0f;
};

//==============================================================================
// Section 6 & 7: Eno / Lanois Shimmer Engine
// in -> HP (120-250 Hz) -> Pre-delay (20-90 ms) -> 4-stage Input Diffusion AP
//   -> 8-line Hadamard FDN Tank (30-180 ms, irrational mod rates, in-tank AP + damping LP/HP)
//   -> Dual-Grain OLA Hann Pitch Shifter (+12st / Dual +12&-12 / +7 / -12, +/-5c L/R detune)
//   -> Anti-ice LP (4-8 kHz) -> Soft limiter (-1 dBFS) -> x shimmer feedback (0-0.88)
//   -> Sidechain Ducker (dry -> 0..-12 dB) -> equal-power Dry/Wet
//==============================================================================
enum class ShimmerShiftMode : int {
    OctaveUp   = 0, // +12 st classic Eno/Lanois
    DualOctave = 1, // +12 st & -12 st
    FifthUp    = 2, // +7 st
    OctaveDown = 3  // -12 st warm sub-shimmer
};

struct ShimmerFXParams {
    bool enabled            = false;
    float mix               = 0.32f;   // 0..1 equal-power
    float decaySec          = 8.0f;    // RT60 2..20 s
    float shimmerFeedback   = 0.55f;   // 0..0.88 (sweet spot 0.45..0.75)
    float preDelayMs        = 45.0f;   // 20..90 ms
    float diffusion         = 0.76f;   // 0.65..0.88
    float dampingLpHz       = 4500.0f; // 2500..6500 Hz
    float postShiftLpHz     = 6000.0f; // 4000..8000 Hz (anti-ice)
    float duckAmount        = 0.35f;   // 0..1 -> 0..-12 dB
    ShimmerShiftMode mode   = ShimmerShiftMode::OctaveUp;
};

class ShimmerFX {
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* left, float* right, int numSamples, const ShimmerFXParams& params) noexcept;

private:
    struct Allpass {
        std::vector<float> buf;
        int write = 0;
        void allocate (int len);
        void clear() noexcept;
        float process (float x, float g) noexcept;
    };

    // Dual-grain Hann OLA pitch shifter (40-90 ms grains, 0-8 ms start jitter to kill metallic comb artifacts)
    struct GrainShifter {
        std::vector<float> buf;
        int mask = 0;
        int write = 0;
        double phaseA = 0.0;
        double phaseB = 0.5;
        double readA = 0.0;
        double readB = 0.0;
        double grainLenSamples = 3072.0;
        uint32_t rng = 0x314159u;

        void allocate (double sampleRate, uint32_t seed);
        void clear() noexcept;
        float process (float in, double pitchRatio) noexcept;
    };

    double sr = 48000.0;

    // Input HP + Pre-delay + 4 Input Diffusion Allpasses (L & R)
    float inHpL = 0.0f, inHpR = 0.0f;
    std::vector<float> preL, preR;
    int preWrite = 0;
    std::array<Allpass, 4> inDiffL, inDiffR;

    // 8-line Hadamard FDN Tank
    static constexpr int kLines = 8;
    std::array<std::vector<float>, kLines> tankBuf;
    std::array<int, kLines> tankWrite {};
    std::array<float, kLines> tankBaseMs { { 37.3f, 53.9f, 71.1f, 89.7f, 109.3f, 131.7f, 151.1f, 173.9f } };
    std::array<float, kLines> tankModHz  { { 0.17f, 0.23f, 0.31f, 0.41f, 0.53f, 0.67f, 0.83f, 1.01f } };
    std::array<double, kLines> tankModPh {};
    std::array<Allpass, kLines> decayDiff;
    std::array<float, kLines> tankLp {};
    std::array<float, kLines> tankHp {};

    // Shifter feedback path (L/R detuned +-5c)
    GrainShifter shiftAL, shiftAR;
    GrainShifter shiftBL, shiftBR;
    float postLpL = 0.0f, postLpR = 0.0f;
    float fbStateL = 0.0f, fbStateR = 0.0f;

    // Dry sidechain ducker envelope
    float dryEnv = 0.0f;
};

//==============================================================================
// Per-Layer Granular / Spectral Smear Cloud FX (8 overlapping Hann micro-grains)
//==============================================================================
struct GrainCloudFXParams {
    bool enabled   = false;
    float mix      = 0.30f; // 0..1 equal-power
    float sizeMs   = 150.0f;// 50..280 ms
    float spray    = 0.55f; // 0..1 scatter
    int pitchMode  = 0;     // 0 = Unison, 1 = +12st Air, 2 = -12st Sub, 3 = Fifth +7st
    bool freeze    = false;
};

class GrainCloudFX {
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* left, float* right, int numSamples, const GrainCloudFXParams& params) noexcept;

private:
    struct Grain {
        bool active = false;
        double readPos = 0.0;
        double step = 1.0;
        float phase = 0.0f;
        float phaseInc = 0.0005f;
        float panL = 0.707f, panR = 0.707f;
    };

    double sr = 48000.0;
    std::vector<float> capL, capR;
    int capMask = 0;
    int capWrite = 0;
    static constexpr int kGrains = 8;
    std::array<Grain, kGrains> grains {};
    float spawnTimer = 0.0f;
    uint32_t rng = 0x7712345u;
};

//==============================================================================
// Per-Layer Distance Low-Pass / High-Pass / Stereo Width Filter
// ("Remove highs so a sound reads as far away" — Section 13)
//==============================================================================
struct DistanceFilterParams {
    bool enabled  = true;
    float lowPassHz  = 14000.0f; // 400..18000 Hz
    float highPassHz = 35.0f;    // 20..500 Hz
    float width      = 1.0f;     // 0..1.5 stereo width
};

class DistanceFilterFX {
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* left, float* right, int numSamples, const DistanceFilterParams& params) noexcept;

private:
    double sr = 48000.0;
    float lpIc1L = 0.0f, lpIc2L = 0.0f;
    float lpIc1R = 0.0f, lpIc2R = 0.0f;
    float hpL = 0.0f, hpR = 0.0f;
};

//==============================================================================
// Combined Per-Layer FX Strip (order: Filter -> GrainCloud -> Tape -> Shimmer)
//==============================================================================
struct LayerFXChainParams {
    TapeFXParams         tape;
    ShimmerFXParams      shimmer;
    GrainCloudFXParams   cloud;
    DistanceFilterParams filter;
};

class AmbientLayerFXChain {
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* left, float* right, int numSamples, const LayerFXChainParams& p) noexcept;

private:
    DistanceFilterFX     filter;
    GrainCloudFX         cloud;
    TapeDisintegrationFX tape;
    ShimmerFX            shimmer;
};

} // namespace aether_ambient
