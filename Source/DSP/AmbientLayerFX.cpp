#include "DSP/AmbientLayerFX.h"

#include <algorithm>
#include <cmath>

namespace aether_ambient {
namespace {

constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kHalfPi = 1.57079632679489661923f;

inline float onePoleCoeff (float cutoffHz, double sr) noexcept
{
    const float fc = std::clamp (cutoffHz, 5.0f, static_cast<float> (sr) * 0.45f);
    return 1.0f - std::exp (-kTwoPi * fc / static_cast<float> (sr));
}

inline float randUnit (uint32_t& state) noexcept
{
    state = state * 1664525u + 1013904223u;
    return static_cast<float> (state >> 8) * (1.0f / 16777216.0f);
}

} // namespace

//==============================================================================
// TapeDisintegrationFX
//==============================================================================
void TapeDisintegrationFX::prepare (double sampleRate)
{
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    // Allocate 16.5 seconds max delay buffer so full 16.0 s Discreet/Basinski loops fit cleanly
    maxDelaySamples = static_cast<int> (std::ceil (sr * 16.5)) + 64;
    bufL.assign (static_cast<size_t> (maxDelaySamples), 0.0f);
    bufR.assign (static_cast<size_t> (maxDelaySamples), 0.0f);
    reset();
}

void TapeDisintegrationFX::reset() noexcept
{
    std::fill (bufL.begin(), bufL.end(), 0.0f);
    std::fill (bufR.begin(), bufR.end(), 0.0f);
    wearGain.fill (1.0f);
    azBufR.fill (0.0f);
    writePos = 0;
    passCounter = 0;
    samplesInPass = 0.0;
    dropStage = DropStage::Idle;
    dropEnv = 0.0f;
    dropTargetGain = 1.0f;
    dropHoldLeft = 0;
    dropCheckCounter = 0;
    wowPhase1 = 0.0;
    wowPhase2 = 1.13;
    wowWalkPhase = 0.0;
    flutterPhase = 0.0;
    flutterNoiseLp = 0.0f;
    azimuthWalkPhase = 0.37;
    smoothDelaySamples = static_cast<float> (std::clamp (6.0 * sr, 1024.0, static_cast<double> (maxDelaySamples - 32)));
    preLpL = preLpR = deLpL = deLpR = hpL = hpR = lpL = lpR = azLpR = 0.0f;
    azWrite = 0;
    pk0 = pk1 = pk2 = pkShelfLp = 0.0f;
}

float TapeDisintegrationFX::readHermite (const std::vector<float>& buf, double readPos) const noexcept
{
    const int sz = static_cast<int> (buf.size());
    if (sz < 8) return 0.0f;
    while (readPos < 0.0) readPos += static_cast<double> (sz);
    while (readPos >= static_cast<double> (sz)) readPos -= static_cast<double> (sz);

    const int i0 = static_cast<int> (readPos);
    const float f = static_cast<float> (readPos - static_cast<double> (i0));
    const int im1 = (i0 - 1 + sz) % sz;
    const int i1  = (i0 + 1) % sz;
    const int i2  = (i0 + 2) % sz;

    const float xm1 = buf[static_cast<size_t> (im1)];
    const float x0  = buf[static_cast<size_t> (i0)];
    const float x1  = buf[static_cast<size_t> (i1)];
    const float x2  = buf[static_cast<size_t> (i2)];

    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

float TapeDisintegrationFX::nextNoise() noexcept
{
    return randUnit (rng) * 2.0f - 1.0f;
}

float TapeDisintegrationFX::nextPinkHiss() noexcept
{
    const float w = nextNoise();
    pk0 = 0.99765f * pk0 + w * 0.0990460f;
    pk1 = 0.96300f * pk1 + w * 0.2965164f;
    pk2 = 0.57000f * pk2 + w * 1.0526913f;
    const float pink = (pk0 + pk1 + pk2 + w * 0.1848f) * 0.18f;
    // +6 dB shelf above 4 kHz
    const float a = onePoleCoeff (4000.0f, sr);
    pkShelfLp += a * (pink - pkShelfLp);
    return pink + (pink - pkShelfLp) * 1.0f;
}

void TapeDisintegrationFX::process (float* left, float* right, int numSamples, const TapeFXParams& p) noexcept
{
    if (! p.enabled || p.mix <= 0.001f || maxDelaySamples < 1024 || numSamples <= 0)
        return;

    const float srF = static_cast<float> (sr);
    const float age = std::clamp (p.tapeAgeMacro, 0.0f, 1.0f);

    // Apply Tape Age macro cleanly on top of base tape parameters (per Section 3 & 5)
    const float effHighCut = std::clamp (p.perPassHighCut * std::pow (4000.0f / 16000.0f, age * 0.72f), 4000.0f, 18000.0f);
    const float effLowCut  = std::clamp (p.perPassLowCut, 20.0f, 60.0f);
    const float effWowCents = std::clamp (p.wowDepthCents + age * 8.0f, 0.0f, 18.0f);
    const float effFlutCents = std::clamp (p.flutterDepthCts + age * 2.0f, 0.0f, 5.0f);
    const float effFeedback = std::clamp (p.feedback, 0.88f, 1.0f);
    const bool  isFrozen = (effFeedback >= 0.9995f);
    const float effHissDb = std::clamp (p.hissDb + age * 14.0f, -84.0f, -54.0f);
    const float hissAmp   = std::pow (10.0f, effHissDb / 20.0f);

    // Pre-emphasis & inverse de-emphasis @ 3 kHz
    const float preCoeff = onePoleCoeff (3000.0f, sr);
    const float preBoost = std::pow (10.0f, std::clamp (p.preEmphasisDb, 0.0f, 9.0f) / 20.0f) - 1.0f;
    const float deCutScale = 1.0f / (1.0f + preBoost);

    // Passive drive saturation: tanh(k*x) / k has exact unit slope (1.0) at x=0 so it NEVER boosts small signals!
    const float kDrive = 1.0f + (std::clamp (p.driveDb, 0.0f, 18.0f) / 18.0f) * 2.0f;
    const float invK = 1.0f / kDrive;

    const float lpAlpha = onePoleCoeff (effHighCut, sr);
    const float hpAlpha = onePoleCoeff (effLowCut, sr);

    // Map feedback smoothly so 0.88..0.992 gives lush long loops without runaway on continuous audio
    // At 1.0 (Freeze), input is gated and loop retains energy with passive decay 0.996
    const float loopFb = isFrozen ? 0.996f : std::clamp (0.55f + (effFeedback - 0.88f) * (0.37f / 0.12f), 0.55f, 0.92f);
    const float inputTrim = 0.58f; // -4.7 dB record-head headroom for lush overlapping passes

    // Wow & Flutter modulation depths using exact formula A = (2^(c/1200) - 1) / (2*pi*f)
    const float wowHz = std::clamp (p.wowRateHz, 0.15f, 0.8f);
    const float flutHz = std::clamp (p.flutterRateHz, 4.0f, 12.0f);
    const double wowDepthSec  = (std::exp2 (static_cast<double> (effWowCents) / 1200.0) - 1.0) / (kTwoPi * wowHz);
    const double flutDepthSec = (std::exp2 (static_cast<double> (effFlutCents) / 1200.0) - 1.0) / (kTwoPi * flutHz);
    const double wowDepthSamp  = std::min (wowDepthSec * sr, 0.025 * sr);
    const double flutDepthSamp = std::min (flutDepthSec * sr, 0.004 * sr);

    const float targetDelaySamples = static_cast<float> (std::clamp (
        static_cast<double> (std::clamp (p.delayTimeSec, 2.5f, 16.0f)) * sr,
        2.5 * sr, static_cast<double> (maxDelaySamples - 512)));
    const float delaySmooth = 1.0f - std::exp (-1.0f / (0.12f * srF));

    // Equal-power dry/wet mix
    const float mixClamped = std::clamp (p.mix, 0.0f, 1.0f);
    const float dryGain = std::cos (mixClamped * kHalfPi);
    const float wetGain = std::sin (mixClamped * kHalfPi);

    const float flutNoiseAlpha = onePoleCoeff (18.0f, sr);
    const float p0 = 0.005f;
    const float pMax = std::clamp (p.dropoutPmax + age * 0.22f, 0.02f, 0.60f);
    constexpr float tauPasses = 35.0f;
    const float dropProbPerSec = (p0 + (pMax - p0) * (1.0f - std::exp (-static_cast<float> (passCounter) / tauPasses)))
                               * (0.15f + 0.85f * age);

    const int bufSize = static_cast<int> (bufL.size());

    for (int i = 0; i < numSamples; ++i) {
        const float inL = left[i];
        const float inR = right[i];

        // 1. Pre-emphasis shelf (+0..9 dB @ 3 kHz) & passive soft saturation on input (unit small-signal gain!)
        preLpL += preCoeff * (inL - preLpL);
        preLpR += preCoeff * (inR - preLpR);
        const float empL = inL + (inL - preLpL) * preBoost * 0.5f;
        const float empR = inR + (inR - preLpR) * preBoost * 0.5f;
        const float satInL = isFrozen ? 0.0f : (std::tanh (kDrive * empL) * invK * inputTrim);
        const float satInR = isFrozen ? 0.0f : (std::tanh (kDrive * empR) * invK * inputTrim);

        // 2. Smooth delay time + Wow (2 sines + 0.05 Hz walk) + Flutter (+ 30% band-limited noise)
        smoothDelaySamples += delaySmooth * (targetDelaySamples - smoothDelaySamples);
        wowWalkPhase += kTwoPi * 0.05 / sr;
        if (wowWalkPhase >= kTwoPi) wowWalkPhase -= kTwoPi;
        const double rateMod = 1.0 + 0.14 * std::sin (wowWalkPhase);

        wowPhase1 += (kTwoPi * wowHz * rateMod) / sr;
        wowPhase2 += (kTwoPi * wowHz * 1.37 * rateMod) / sr;
        flutterPhase += (kTwoPi * flutHz) / sr;
        if (wowPhase1 >= kTwoPi) wowPhase1 -= kTwoPi;
        if (wowPhase2 >= kTwoPi) wowPhase2 -= kTwoPi;
        if (flutterPhase >= kTwoPi) flutterPhase -= kTwoPi;

        flutterNoiseLp += flutNoiseAlpha * (nextNoise() - flutterNoiseLp);
        const double wowMod  = (0.68 * std::sin (wowPhase1) + 0.32 * std::sin (wowPhase2)) * wowDepthSamp;
        const double flutMod = (0.70 * std::sin (flutterPhase) + 0.30 * static_cast<double> (flutterNoiseLp)) * flutDepthSamp;

        const double totalDelay = std::clamp (static_cast<double> (smoothDelaySamples) + wowMod + flutMod,
                                              256.0, static_cast<double> (bufSize - 16));
        double readPos = static_cast<double> (writePos) - totalDelay;

        // Track loop passes for Basinski progressive disintegration & splice dip
        samplesInPass += 1.0;
        const double loopFrac = samplesInPass / std::max (1024.0, static_cast<double> (smoothDelaySamples));
        if (samplesInPass >= static_cast<double> (smoothDelaySamples)) {
            samplesInPass -= static_cast<double> (smoothDelaySamples);
            ++passCounter;
        }

        // Fixed splice point per loop (2-6 ms subtle dip of -1..-4 dB at start of loop when Age > 0.2)
        float spliceGain = 1.0f;
        if (age > 0.18f && samplesInPass < 0.004 * sr) {
            const float u = static_cast<float> (samplesInPass / (0.004 * sr));
            const float dip = (1.0f - std::sin (u * kPi)) * 0.35f + 0.65f;
            spliceGain = 1.0f - age * 0.45f * (1.0f - dip);
        }

        float tapL = readHermite (bufL, readPos);
        float tapR = readHermite (bufR, readPos);

        // 3. De-emphasis + per-pass 1-pole HP & LP (compounding organically per pass!)
        deLpL += preCoeff * (tapL - deLpL);
        deLpR += preCoeff * (tapR - deLpR);
        tapL = deLpL + (tapL - deLpL) * deCutScale;
        tapR = deLpR + (tapR - deLpR) * deCutScale;

        hpL += hpAlpha * (tapL - hpL);
        hpR += hpAlpha * (tapR - hpR);
        tapL -= hpL;
        tapR -= hpR;

        lpL += lpAlpha * (tapL - lpL);
        lpR += lpAlpha * (tapR - lpR);
        tapL = lpL;
        tapR = lpR;

        // Strictly passive tape saturation inside loop: slope <= 1.0 everywhere so loop NEVER runs away!
        tapL = std::tanh (tapL);
        tapR = std::tanh (tapR);

        // 4. Oxide Dropout VCA + Permanent 10 ms Wear Map
        const int wearSlot = std::clamp (static_cast<int> (loopFrac * static_cast<double> (kWearSlots)), 0, kWearSlots - 1);
        if (++dropCheckCounter >= 512) {
            dropCheckCounter = 0;
            if (dropStage == DropStage::Idle && dropProbPerSec > 0.002f) {
                const float probChunk = dropProbPerSec * (512.0f / srF);
                if (randUnit (rng) < probChunk) {
                    const float depthDb = std::clamp (p.dropoutDepthDb - age * 8.0f, -24.0f, -3.0f);
                    dropTargetGain = std::pow (10.0f, depthDb / 20.0f);
                    const float atkSec = 0.008f + randUnit (rng) * 0.022f;
                    const float relSec = std::max (0.025f, (0.040f + randUnit (rng) * 0.210f) * std::pow (0.97f, static_cast<float> (std::min (passCounter, 60))));
                    dropAtkInc = 1.0f / std::max (32.0f, atkSec * srF);
                    dropRelInc = 1.0f / std::max (64.0f, relSec * srF);
                    dropHoldLeft = static_cast<int> ((0.020f + randUnit (rng) * 0.240f) * srF);
                    dropStage = DropStage::Attack;
                    // Permanently etch slight oxide loss into this tape position
                    wearGain[static_cast<size_t> (wearSlot)] = std::max (0.35f,
                        wearGain[static_cast<size_t> (wearSlot)] * (1.0f - (0.04f + 0.14f * age)));
                }
            }
        }

        switch (dropStage) {
            case DropStage::Idle:
                dropEnv = 0.0f;
                break;
            case DropStage::Attack:
                dropEnv += dropAtkInc;
                if (dropEnv >= 1.0f) { dropEnv = 1.0f; dropStage = DropStage::Hold; }
                break;
            case DropStage::Hold:
                if (--dropHoldLeft <= 0) dropStage = DropStage::Release;
                break;
            case DropStage::Release:
                dropEnv -= dropRelInc;
                if (dropEnv <= 0.0f) { dropEnv = 0.0f; dropStage = DropStage::Idle; }
                break;
        }

        const float dropVca = (1.0f - dropEnv) + dropEnv * dropTargetGain;
        const float slotWear = 1.0f - age * (1.0f - wearGain[static_cast<size_t> (wearSlot)]);
        const float tapeModGain = dropVca * slotWear * spliceGain;

        tapL *= tapeModGain;
        tapR *= tapeModGain;

        // 5. Azimuth R micro-delay (0..0.25 ms random walk 20..90s) + R-only LP (8..14 kHz)
        azimuthWalkPhase += (kTwoPi / (45.0 * sr));
        if (azimuthWalkPhase >= kTwoPi) azimuthWalkPhase -= kTwoPi;
        const float azNorm = 0.5f + 0.5f * std::sin (static_cast<float> (azimuthWalkPhase));
        const float azSamples = azNorm * (0.00025f * srF) * (0.25f + 0.75f * age);
        azBufR[static_cast<size_t> (azWrite)] = tapR;
        const int azRead0 = (azWrite - static_cast<int> (azSamples) + 32) & 31;
        const int azRead1 = (azRead0 - 1 + 32) & 31;
        const float azFrac = azSamples - std::floor (azSamples);
        float azOutR = azBufR[static_cast<size_t> (azRead0)] * (1.0f - azFrac)
                     + azBufR[static_cast<size_t> (azRead1)] * azFrac;
        azWrite = (azWrite + 1) & 31;

        const float azLpAlpha = onePoleCoeff (14000.0f - azNorm * 5500.0f * age, sr);
        azLpR += azLpAlpha * (azOutR - azLpR);
        tapR = azLpR;

        // 6. Write back into record head with strictly passive feedback + subtle pink tape hiss
        const float hissL = nextPinkHiss() * hissAmp;
        const float hissR = nextPinkHiss() * hissAmp;
        float recL = satInL + tapL * loopFb + hissL;
        float recR = satInR + tapR * loopFb + hissR;
        if (! std::isfinite (recL)) recL = 0.0f;
        if (! std::isfinite (recR)) recR = 0.0f;
        bufL[static_cast<size_t> (writePos)] = std::tanh (recL);
        bufR[static_cast<size_t> (writePos)] = std::tanh (recR);
        if (++writePos >= bufSize) writePos = 0;

        left[i]  = inL * dryGain + tapL * 0.95f * wetGain;
        right[i] = inR * dryGain + tapR * 0.95f * wetGain;
    }
}

//==============================================================================
// ShimmerFX
//==============================================================================
void ShimmerFX::Allpass::allocate (int len)
{
    buf.assign (static_cast<size_t> (std::max (8, len)), 0.0f);
    write = 0;
}

void ShimmerFX::Allpass::clear() noexcept
{
    std::fill (buf.begin(), buf.end(), 0.0f);
    write = 0;
}

float ShimmerFX::Allpass::process (float x, float g) noexcept
{
    if (buf.empty()) return x;
    const float d = buf[static_cast<size_t> (write)];
    const float v = x + g * d;
    const float y = d - g * v;
    buf[static_cast<size_t> (write)] = (std::isfinite (v) && std::fabs (v) > 1.0e-20f) ? v : 0.0f;
    if (++write >= static_cast<int> (buf.size())) write = 0;
    return y;
}

void ShimmerFX::GrainShifter::allocate (double sampleRate, uint32_t seed)
{
    int cap = 4096;
    const int minCap = static_cast<int> (std::ceil (sampleRate * 0.22));
    while (cap < minCap) cap <<= 1;
    buf.assign (static_cast<size_t> (cap), 0.0f);
    mask = cap - 1;
    grainLenSamples = std::clamp (sampleRate * 0.068, 1024.0, static_cast<double> (cap / 2 - 64));
    rng = seed;
    clear();
}

void ShimmerFX::GrainShifter::clear() noexcept
{
    std::fill (buf.begin(), buf.end(), 0.0f);
    write = 0;
    phaseA = 0.0;
    phaseB = 0.5;
    readA = 0.0;
    readB = 0.0;
}

float ShimmerFX::GrainShifter::process (float in, double pitchRatio) noexcept
{
    if (buf.empty()) return in;
    buf[static_cast<size_t> (write)] = in;

    auto readInterp = [&] (double pos) noexcept -> float {
        const double sz = static_cast<double> (mask + 1);
        while (pos < 0.0) pos += sz;
        const int i0 = static_cast<int> (pos) & mask;
        const int i1 = (i0 + 1) & mask;
        const float f = static_cast<float> (pos - std::floor (pos));
        return buf[static_cast<size_t> (i0)] * (1.0f - f) + buf[static_cast<size_t> (i1)] * f;
    };

    const double phaseInc = 1.0 / grainLenSamples;
    const double jitterMax = grainLenSamples * 0.12; // 0..8 ms start jitter kills metallic periodicity

    phaseA += phaseInc;
    if (phaseA >= 1.0) {
        phaseA -= 1.0;
        const double startOffset = grainLenSamples * (pitchRatio > 1.0 ? pitchRatio : 1.15)
                                 + static_cast<double> (randUnit (rng)) * jitterMax;
        readA = static_cast<double> (write) - startOffset;
    }

    phaseB += phaseInc;
    if (phaseB >= 1.0) {
        phaseB -= 1.0;
        const double startOffset = grainLenSamples * (pitchRatio > 1.0 ? pitchRatio : 1.15)
                                 + static_cast<double> (randUnit (rng)) * jitterMax;
        readB = static_cast<double> (write) - startOffset;
    }

    const float winA = 0.5f - 0.5f * std::cos (static_cast<float> (phaseA) * kTwoPi);
    const float winB = 0.5f - 0.5f * std::cos (static_cast<float> (phaseB) * kTwoPi);

    const float sA = readInterp (readA) * winA;
    const float sB = readInterp (readB) * winB;

    readA += pitchRatio;
    readB += pitchRatio;
    write = (write + 1) & mask;

    return (sA + sB) * 0.92f;
}

void ShimmerFX::prepare (double sampleRate)
{
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    const int preMax = static_cast<int> (std::ceil (sr * 0.11)) + 16;
    preL.assign (static_cast<size_t> (preMax), 0.0f);
    preR.assign (static_cast<size_t> (preMax), 0.0f);

    // 4 cascaded input diffusors (prime ms lengths)
    static constexpr float kInDiffMsL[4] = { 4.7f, 7.9f, 13.1f, 21.3f };
    static constexpr float kInDiffMsR[4] = { 5.3f, 8.7f, 14.3f, 22.9f };
    for (int i = 0; i < 4; ++i) {
        inDiffL[static_cast<size_t> (i)].allocate (static_cast<int> (std::ceil (kInDiffMsL[i] * 0.001 * sr)));
        inDiffR[static_cast<size_t> (i)].allocate (static_cast<int> (std::ceil (kInDiffMsR[i] * 0.001 * sr)));
    }

    // 8 FDN lines + per-line decay diffusion allpass
    static constexpr float kDecDiffMs[kLines] = { 6.1f, 9.7f, 11.3f, 15.7f, 17.9f, 19.3f, 23.1f, 26.3f };
    for (int i = 0; i < kLines; ++i) {
        const int len = static_cast<int> (std::ceil ((tankBaseMs[static_cast<size_t> (i)] + 4.0) * 0.001 * sr)) + 16;
        tankBuf[static_cast<size_t> (i)].assign (static_cast<size_t> (len), 0.0f);
        decayDiff[static_cast<size_t> (i)].allocate (static_cast<int> (std::ceil (kDecDiffMs[i] * 0.001 * sr)));
        tankModPh[static_cast<size_t> (i)] = static_cast<double> (i) * 0.785;
    }

    shiftAL.allocate (sr, 0x10101u);
    shiftAR.allocate (sr, 0x20202u);
    shiftBL.allocate (sr, 0x30303u);
    shiftBR.allocate (sr, 0x40404u);
    reset();
}

void ShimmerFX::reset() noexcept
{
    inHpL = inHpR = 0.0f;
    std::fill (preL.begin(), preL.end(), 0.0f);
    std::fill (preR.begin(), preR.end(), 0.0f);
    preWrite = 0;
    for (auto& ap : inDiffL) ap.clear();
    for (auto& ap : inDiffR) ap.clear();
    for (int i = 0; i < kLines; ++i) {
        std::fill (tankBuf[static_cast<size_t> (i)].begin(), tankBuf[static_cast<size_t> (i)].end(), 0.0f);
        tankWrite[static_cast<size_t> (i)] = 0;
        decayDiff[static_cast<size_t> (i)].clear();
        tankLp[static_cast<size_t> (i)] = 0.0f;
        tankHp[static_cast<size_t> (i)] = 0.0f;
    }
    shiftAL.clear(); shiftAR.clear();
    shiftBL.clear(); shiftBR.clear();
    postLpL = postLpR = fbStateL = fbStateR = 0.0f;
    dryEnv = 0.0f;
}

void ShimmerFX::process (float* left, float* right, int numSamples, const ShimmerFXParams& p) noexcept
{
    if (! p.enabled || p.mix <= 0.001f || preL.empty() || numSamples <= 0)
        return;

    const float srF = static_cast<float> (sr);
    const float inHpAlpha = onePoleCoeff (160.0f, sr);
    const float tankLpAlpha = onePoleCoeff (std::clamp (p.dampingLpHz, 2500.0f, 6500.0f), sr);
    const float tankHpAlpha = onePoleCoeff (65.0f, sr);
    const float postLpAlpha = onePoleCoeff (std::clamp (p.postShiftLpHz, 4000.0f, 8000.0f), sr);

    const float diffMacro = std::clamp (p.diffusion, 0.65f, 0.88f);
    const float inDiffG   = 0.65f + (diffMacro - 0.65f) * (0.15f / 0.23f); // 0.65..0.80
    const float decDiffG  = 0.50f + (diffMacro - 0.65f) * (0.20f / 0.23f); // 0.50..0.70

    const float rt60 = std::clamp (p.decaySec, 2.0f, 20.0f);
    const float shimFb = std::clamp (p.shimmerFeedback, 0.0f, 0.85f);

    // Precompute per-line feedback gain g_i = 10^(-3 * delay_i / RT60), strictly bounded for stability
    std::array<float, kLines> lineG {};
    for (int k = 0; k < kLines; ++k) {
        const float dSec = tankBaseMs[static_cast<size_t> (k)] * 0.001f;
        lineG[static_cast<size_t> (k)] = std::clamp (std::pow (10.0f, -3.0f * dSec / rt60), 0.20f, 0.925f);
    }

    // L/R detuned +-5.5 cents pitch ratios
    const double detuneUp   = std::exp2 ( 5.5 / 1200.0);
    const double detuneDown = std::exp2 (-5.5 / 1200.0);
    double ratioA = 2.0; // +12 st
    double ratioB = 0.5; // -12 st
    bool useDual = false;
    switch (p.mode) {
        case ShimmerShiftMode::OctaveUp:   ratioA = 2.0; useDual = false; break;
        case ShimmerShiftMode::DualOctave: ratioA = 2.0; ratioB = 0.5; useDual = true; break;
        case ShimmerShiftMode::FifthUp:    ratioA = std::exp2 (7.0 / 12.0); useDual = false; break;
        case ShimmerShiftMode::OctaveDown: ratioA = 0.5; useDual = false; break;
    }

    const int preSize = static_cast<int> (preL.size());
    const int preDelaySamp = std::clamp (static_cast<int> (std::clamp (p.preDelayMs, 20.0f, 90.0f) * 0.001f * srF),
                                         1, preSize - 2);

    const float mixClamped = std::clamp (p.mix, 0.0f, 1.0f);
    const float dryGain = std::cos (mixClamped * kHalfPi);
    const float wetGain = std::sin (mixClamped * kHalfPi);

    const float duckAtk = 1.0f - std::exp (-1.0f / (0.015f * srF));
    const float duckRel = 1.0f - std::exp (-1.0f / (0.650f * srF));
    const float duckMaxDepth = std::clamp (p.duckAmount, 0.0f, 1.0f) * 0.72f; // up to ~-11 dB

    const double modDepthSamp = 0.00075 * sr; // +-0.75 ms modulation

    for (int i = 0; i < numSamples; ++i) {
        const float dryL = left[i];
        const float dryR = right[i];

        // Sidechain envelope from dry signal for musical ducking
        const float dryMag = std::max (std::fabs (dryL), std::fabs (dryR));
        dryEnv += (dryMag > dryEnv ? duckAtk : duckRel) * (dryMag - dryEnv);
        const float duckGain = 1.0f - std::clamp (dryEnv * 3.5f, 0.0f, 1.0f) * duckMaxDepth;

        // 1. Input HP (160 Hz)
        inHpL += inHpAlpha * (dryL - inHpL);
        inHpR += inHpAlpha * (dryR - inHpR);
        const float xL = dryL - inHpL;
        const float xR = dryR - inHpR;

        // 2. Pre-delay (20..90 ms)
        preL[static_cast<size_t> (preWrite)] = xL;
        preR[static_cast<size_t> (preWrite)] = xR;
        const int preRead = (preWrite - preDelaySamp + preSize) % preSize;
        float dL = preL[static_cast<size_t> (preRead)] + fbStateL * shimFb;
        float dR = preR[static_cast<size_t> (preRead)] + fbStateR * shimFb;
        if (++preWrite >= preSize) preWrite = 0;

        // 3. Input diffusion (4 cascaded allpasses)
        for (int a = 0; a < 4; ++a) {
            dL = inDiffL[static_cast<size_t> (a)].process (dL, inDiffG);
            dR = inDiffR[static_cast<size_t> (a)].process (dR, inDiffG);
        }

        // 4. Read 8 modulated FDN tank lines
        std::array<float, kLines> tOut {};
        for (int k = 0; k < kLines; ++k) {
            const auto& tb = tankBuf[static_cast<size_t> (k)];
            const int sz = static_cast<int> (tb.size());
            tankModPh[static_cast<size_t> (k)] += (kTwoPi * tankModHz[static_cast<size_t> (k)]) / sr;
            if (tankModPh[static_cast<size_t> (k)] >= kTwoPi) tankModPh[static_cast<size_t> (k)] -= kTwoPi;
            const double del = std::clamp (
                static_cast<double> (tankBaseMs[static_cast<size_t> (k)]) * 0.001 * sr
                    + std::sin (tankModPh[static_cast<size_t> (k)]) * modDepthSamp,
                16.0, static_cast<double> (sz - 4));
            double rp = static_cast<double> (tankWrite[static_cast<size_t> (k)]) - del;
            if (rp < 0.0) rp += static_cast<double> (sz);
            const int i0 = static_cast<int> (rp) % sz;
            const int i1 = (i0 + 1) % sz;
            const float f = static_cast<float> (rp - std::floor (rp));
            float s = tb[static_cast<size_t> (i0)] * (1.0f - f) + tb[static_cast<size_t> (i1)] * f;

            // In-tank decay diffusion + damping LP + in-tank HP
            s = decayDiff[static_cast<size_t> (k)].process (s, decDiffG);
            tankLp[static_cast<size_t> (k)] += tankLpAlpha * (s - tankLp[static_cast<size_t> (k)]);
            s = tankLp[static_cast<size_t> (k)];
            tankHp[static_cast<size_t> (k)] += tankHpAlpha * (s - tankHp[static_cast<size_t> (k)]);
            s -= tankHp[static_cast<size_t> (k)];
            tOut[static_cast<size_t> (k)] = s;
        }

        // 8x8 Walsh-Hadamard orthogonal mixing matrix (normalized by 1/sqrt(8) = 0.35355339)
        float h[8];
        for (int k = 0; k < 8; ++k) h[k] = tOut[static_cast<size_t> (k)];
        // Stage 1
        for (int k = 0; k < 8; k += 2) { const float a = h[k], b = h[k + 1]; h[k] = a + b; h[k + 1] = a - b; }
        // Stage 2
        for (int k = 0; k < 8; k += 4) {
            const float a0 = h[k], a1 = h[k + 1], b0 = h[k + 2], b1 = h[k + 3];
            h[k] = a0 + b0; h[k + 1] = a1 + b1; h[k + 2] = a0 - b0; h[k + 3] = a1 - b1;
        }
        // Stage 3
        for (int k = 0; k < 4; ++k) {
            const float a = h[k], b = h[k + 4];
            h[k] = (a + b) * 0.35355339f;
            h[k + 4] = (a - b) * 0.35355339f;
        }

        // Write back into FDN lines with calibrated 0.22 injection headroom (prevents resonant buildup clipping!)
        for (int k = 0; k < kLines; ++k) {
            const float inj = ((k & 1) == 0 ? dL : dR) * 0.22f;
            float next = inj + h[k] * lineG[static_cast<size_t> (k)];
            if (! std::isfinite (next)) next = 0.0f;
            tankBuf[static_cast<size_t> (k)][static_cast<size_t> (tankWrite[static_cast<size_t> (k)])] = std::tanh (next);
            if (++tankWrite[static_cast<size_t> (k)] >= static_cast<int> (tankBuf[static_cast<size_t> (k)].size()))
                tankWrite[static_cast<size_t> (k)] = 0;
        }

        // Stereo tank output taps (normalized 0.42 so lush shimmer wet matches dry RMS cleanly!)
        const float wetL = (tOut[0] + tOut[2] - tOut[4] + tOut[6]) * 0.42f;
        const float wetR = (tOut[1] - tOut[3] + tOut[5] + tOut[7]) * 0.42f;

        // 5. Shimmer Pitch Shifter feedback loop (+12 st / Dual / +7 / -12, L/R detuned +-5.5c)
        float shL = shiftAL.process (wetL, ratioA * detuneUp);
        float shR = shiftAR.process (wetR, ratioA * detuneDown);
        if (useDual) {
            shL = 0.62f * shL + 0.38f * shiftBL.process (wetL, ratioB * detuneDown);
            shR = 0.62f * shR + 0.38f * shiftBR.process (wetR, ratioB * detuneUp);
        }

        // Post-shift anti-ice LP (4..8 kHz) + strictly sub-unity feedback scaling (zero runaway!)
        postLpL += postLpAlpha * (shL - postLpL);
        postLpR += postLpAlpha * (shR - postLpR);
        fbStateL = std::tanh (postLpL * 0.32f);
        fbStateR = std::tanh (postLpR * 0.32f);

        left[i]  = dryL * dryGain + wetL * duckGain * wetGain;
        right[i] = dryR * dryGain + wetR * duckGain * wetGain;
    }
}

//==============================================================================
// GrainCloudFX
//==============================================================================
void GrainCloudFX::prepare (double sampleRate)
{
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    int cap = 16384;
    const int minCap = static_cast<int> (std::ceil (sr * 2.2));
    while (cap < minCap) cap <<= 1;
    capL.assign (static_cast<size_t> (cap), 0.0f);
    capR.assign (static_cast<size_t> (cap), 0.0f);
    capMask = cap - 1;
    reset();
}

void GrainCloudFX::reset() noexcept
{
    std::fill (capL.begin(), capL.end(), 0.0f);
    std::fill (capR.begin(), capR.end(), 0.0f);
    capWrite = 0;
    for (auto& g : grains) g.active = false;
    spawnTimer = 0.0f;
}

void GrainCloudFX::process (float* left, float* right, int numSamples, const GrainCloudFXParams& p) noexcept
{
    if (! p.enabled || p.mix <= 0.001f || capL.empty() || numSamples <= 0)
        return;

    const float srF = static_cast<float> (sr);
    const float grainSamp = std::clamp (p.sizeMs, 50.0f, 280.0f) * 0.001f * srF;
    const float spawnPeriod = std::max (256.0f, grainSamp * 0.24f);
    const double baseStep = (p.pitchMode == 1) ? 2.0
                          : (p.pitchMode == 2) ? 0.5
                          : (p.pitchMode == 3) ? std::exp2 (7.0 / 12.0)
                          : 1.0;

    const float mixClamped = std::clamp (p.mix, 0.0f, 1.0f);
    const float dryGain = std::cos (mixClamped * kHalfPi);
    const float wetGain = std::sin (mixClamped * kHalfPi);
    const float spraySamp = std::clamp (p.spray, 0.0f, 1.0f) * (srF * 0.75f);

    for (int i = 0; i < numSamples; ++i) {
        const float inL = left[i];
        const float inR = right[i];

        if (! p.freeze) {
            capL[static_cast<size_t> (capWrite)] = inL;
            capR[static_cast<size_t> (capWrite)] = inR;
            capWrite = (capWrite + 1) & capMask;
        }

        spawnTimer -= 1.0f;
        if (spawnTimer <= 0.0f) {
            spawnTimer = spawnPeriod * (0.75f + 0.5f * randUnit (rng));
            for (auto& g : grains) {
                if (! g.active) {
                    g.active = true;
                    g.phase = 0.0f;
                    g.phaseInc = 1.0f / (grainSamp * (0.85f + 0.30f * randUnit (rng)));
                    const double back = static_cast<double> (grainSamp * 1.2f + randUnit (rng) * spraySamp);
                    g.readPos = static_cast<double> (capWrite) - back;
                    const double det = std::exp2 ((static_cast<double> (randUnit (rng)) * 12.0 - 6.0) / 1200.0);
                    g.step = baseStep * det;
                    const float pan = randUnit (rng) * kHalfPi;
                    g.panL = std::cos (pan);
                    g.panR = std::sin (pan);
                    break;
                }
            }
        }

        float sumL = 0.0f, sumR = 0.0f;
        for (auto& g : grains) {
            if (! g.active) continue;
            const float win = 0.5f - 0.5f * std::cos (g.phase * kTwoPi);
            double rp = g.readPos;
            const double sz = static_cast<double> (capMask + 1);
            while (rp < 0.0) rp += sz;
            const int i0 = static_cast<int> (rp) & capMask;
            const int i1 = (i0 + 1) & capMask;
            const float f = static_cast<float> (rp - std::floor (rp));
            const float sL = capL[static_cast<size_t> (i0)] * (1.0f - f) + capL[static_cast<size_t> (i1)] * f;
            const float sR = capR[static_cast<size_t> (i0)] * (1.0f - f) + capR[static_cast<size_t> (i1)] * f;
            const float mono = 0.5f * (sL + sR);
            sumL += (0.55f * sL + 0.45f * mono * g.panL * 1.414f) * win;
            sumR += (0.55f * sR + 0.45f * mono * g.panR * 1.414f) * win;

            g.readPos += g.step;
            g.phase += g.phaseInc;
            if (g.phase >= 1.0f) g.active = false;
        }

        const float norm = 0.34f;
        left[i]  = inL * dryGain + sumL * norm * wetGain;
        right[i] = inR * dryGain + sumR * norm * wetGain;
    }
}

//==============================================================================
// DistanceFilterFX
//==============================================================================
void DistanceFilterFX::prepare (double sampleRate)
{
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    reset();
}

void DistanceFilterFX::reset() noexcept
{
    lpIc1L = lpIc2L = lpIc1R = lpIc2R = hpL = hpR = 0.0f;
}

void DistanceFilterFX::process (float* left, float* right, int numSamples, const DistanceFilterParams& p) noexcept
{
    if (! p.enabled || numSamples <= 0)
        return;

    const float srF = static_cast<float> (sr);
    const float fc = std::clamp (p.lowPassHz, 350.0f, std::min (18500.0f, srF * 0.44f));
    const float g = std::tan (kPi * fc / srF);
    constexpr float k = 1.41421356f; // Butterworth 12 dB/oct
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    const float a3 = g * a2;
    const float hpAlpha = onePoleCoeff (std::clamp (p.highPassHz, 20.0f, 500.0f), sr);
    const float w = std::clamp (p.width, 0.0f, 1.5f);

    for (int i = 0; i < numSamples; ++i) {
        float l = left[i];
        float r = right[i];

        hpL += hpAlpha * (l - hpL);
        hpR += hpAlpha * (r - hpR);
        l -= hpL;
        r -= hpR;

        const float v3L = l - lpIc2L;
        const float v1L = a1 * lpIc1L + a2 * v3L;
        const float v2L = lpIc2L + a2 * lpIc1L + a3 * v3L;
        lpIc1L = 2.0f * v1L - lpIc1L;
        lpIc2L = 2.0f * v2L - lpIc2L;
        if (std::fabs (lpIc1L) < 1.0e-20f) lpIc1L = 0.0f;
        if (std::fabs (lpIc2L) < 1.0e-20f) lpIc2L = 0.0f;

        const float v3R = r - lpIc2R;
        const float v1R = a1 * lpIc1R + a2 * v3R;
        const float v2R = lpIc2R + a2 * lpIc1R + a3 * v3R;
        lpIc1R = 2.0f * v1R - lpIc1R;
        lpIc2R = 2.0f * v2R - lpIc2R;
        if (std::fabs (lpIc1R) < 1.0e-20f) lpIc1R = 0.0f;
        if (std::fabs (lpIc2R) < 1.0e-20f) lpIc2R = 0.0f;

        const float mid = 0.5f * (v2L + v2R);
        const float side = 0.5f * (v2L - v2R) * w;
        left[i]  = mid + side;
        right[i] = mid - side;
    }
}

//==============================================================================
// AmbientLayerFXChain
//==============================================================================
void AmbientLayerFXChain::prepare (double sampleRate)
{
    filter.prepare (sampleRate);
    cloud.prepare (sampleRate);
    tape.prepare (sampleRate);
    shimmer.prepare (sampleRate);
}

void AmbientLayerFXChain::reset() noexcept
{
    filter.reset();
    cloud.reset();
    tape.reset();
    shimmer.reset();
}

void AmbientLayerFXChain::process (float* left, float* right, int numSamples, const LayerFXChainParams& p) noexcept
{
    filter.process  (left, right, numSamples, p.filter);
    cloud.process   (left, right, numSamples, p.cloud);
    tape.process    (left, right, numSamples, p.tape);
    shimmer.process (left, right, numSamples, p.shimmer);
}

} // namespace aether_ambient
