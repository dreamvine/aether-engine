#include "Composer/AmbientGenerativeEngine.h"

#include <algorithm>
#include <cmath>
#include <ctime>

namespace aether_ambient {
namespace {

constexpr double kPi    = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

inline int mod12 (int x) noexcept
{
    int r = x % 12;
    return r < 0 ? r + 12 : r;
}

inline float catmullRom (float p0, float p1, float p2, float p3, float t) noexcept
{
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1)
                   + (-p0 + p2) * t
                   + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                   + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

inline float smoothStep (float edge0, float edge1, float x) noexcept
{
    if (edge1 <= edge0) return x >= edge1 ? 1.0f : 0.0f;
    const float t = std::clamp ((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

//==============================================================================
// DrawnOrbitPath
//==============================================================================
void DrawnOrbitPath::setPoints (const std::vector<Pt>& pts)
{
    const int n = std::min (static_cast<int> (pts.size()), kMaxPoints);
    for (int i = 0; i < n; ++i) {
        points[static_cast<size_t> (i)].x = std::clamp (pts[static_cast<size_t> (i)].x, 0.02f, 0.98f);
        points[static_cast<size_t> (i)].y = std::clamp (pts[static_cast<size_t> (i)].y, 0.02f, 0.98f);
    }
    count.store (n, std::memory_order_release);
}

void DrawnOrbitPath::sample (float t01, float& outX, float& outY) const noexcept
{
    const int n = count.load (std::memory_order_acquire);
    if (n < 3) {
        outX = 0.5f;
        outY = 0.5f;
        return;
    }
    const float wrapped = t01 - std::floor (t01);
    const float fIdx = wrapped * static_cast<float> (n);
    const int i1 = static_cast<int> (fIdx) % n;
    const int i0 = (i1 - 1 + n) % n;
    const int i2 = (i1 + 1) % n;
    const int i3 = (i1 + 2) % n;
    const float frac = fIdx - std::floor (fIdx);

    outX = std::clamp (catmullRom (points[static_cast<size_t> (i0)].x,
                                   points[static_cast<size_t> (i1)].x,
                                   points[static_cast<size_t> (i2)].x,
                                   points[static_cast<size_t> (i3)].x, frac), 0.02f, 0.98f);
    outY = std::clamp (catmullRom (points[static_cast<size_t> (i0)].y,
                                   points[static_cast<size_t> (i1)].y,
                                   points[static_cast<size_t> (i2)].y,
                                   points[static_cast<size_t> (i3)].y, frac), 0.02f, 0.98f);
}

//==============================================================================
// AmbientGenerativeEngine
//==============================================================================
AmbientGenerativeEngine::AmbientGenerativeEngine()
{
    reseed (0xE10A1979ULL);
}

void AmbientGenerativeEngine::prepare (double sampleRate)
{
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    resetPlayback();
}

void AmbientGenerativeEngine::resetPlayback() noexcept
{
    clockSec = 0.0;
    arcElapsedSec = 0.0;
    wasRunning = false;
    lastSemitoneClashSec = -120.0;
    buddPhraseRemaining = 0;
    nextCcSec = 0.0;
    // Gentle staggered opening so L1 breathes right away, followed by L2, L3, L4
    nextLayerSec = {{ 0.12, 1.8, 4.2, 7.6 }};
    layerCycleCount.fill (0);
    for (auto& e : pending) e.used = false;
    for (auto& a : activeNotes) a.active = false;
}

void AmbientGenerativeEngine::reseed (uint64_t newSeed) noexcept
{
    currentSeed = (newSeed == 0) ? 0xE10A1979ULL : newSeed;
    rngState = currentSeed ^ 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < 4; ++i)
        layerNoteChoice[static_cast<size_t> (i)] = randInt (0, 6);
    lastProfile = -1; // Force fresh pitch pool rebuild
    resetPlayback();
}

uint64_t AmbientGenerativeEngine::nextRand64() noexcept
{
    uint64_t z = (rngState += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

double AmbientGenerativeEngine::rand01() noexcept
{
    return static_cast<double> (nextRand64() >> 11) * (1.0 / 9007199254740992.0);
}

double AmbientGenerativeEngine::randRange (double lo, double hi) noexcept
{
    return lo + rand01() * (hi - lo);
}

double AmbientGenerativeEngine::randGaussian() noexcept
{
    const double u1 = std::max (1.0e-7, rand01());
    const double u2 = rand01();
    return std::sqrt (-2.0 * std::log (u1)) * std::cos (kTwoPi * u2);
}

int AmbientGenerativeEngine::randInt (int lo, int hi) noexcept
{
    if (hi <= lo) return lo;
    return lo + static_cast<int> (nextRand64() % static_cast<uint64_t> (hi - lo + 1));
}

void AmbientGenerativeEngine::rebuildPitchPool (const GenerativeParams& params) noexcept
{
    const int r = mod12 (params.rootPc);
    lastProfile = static_cast<int> (params.profile);
    lastMood    = static_cast<int> (params.mood);
    lastRootPc  = r;

    auto setIntervals = [&] (std::initializer_list<int> ivs) {
        pitchPoolSize = 0;
        for (int iv : ivs) {
            if (pitchPoolSize < 7)
                pitchPool[static_cast<size_t> (pitchPoolSize++)] = mod12 (r + iv);
        }
    };

    switch (params.profile) {
        case AmbientProfile::Eno:
            // Section 4: Music for Airports 2/1 = maj7(add9) {0, 4, 7, 11, 2} (in Db: Db, F, Ab, C, Eb)
            if (params.mood == AmbientMood::Bright)
                setIntervals ({ 0, 2, 4, 6, 7, 11 });      // Lydian maj9
            else if (params.mood == AmbientMood::Contemplative)
                setIntervals ({ 0, 2, 3, 7, 10 });         // Warm minor9 pentatonic
            else
                setIntervals ({ 0, 4, 7, 11, 2 });         // Exact Music for Airports maj7(add9)!
            break;

        case AmbientProfile::Kankyo:
            // Sparse consonant Japanese environmental pools (Yoshimura / Ashikawa)
            if (params.mood == AmbientMood::Bright)
                setIntervals ({ 0, 2, 4, 7, 9 });          // Open major pentatonic
            else if (params.mood == AmbientMood::Contemplative)
                setIntervals ({ 0, 2, 5, 7, 9, 10 });      // Suspended airy modal
            else
                setIntervals ({ 0, 2, 4, 7, 9, 11 });      // Luminous maj9/6 (Nine Post Cards)
            break;

        case AmbientProfile::Budd:
            // Soft-pedal piano & shimmer (Plateaux of Mirror / The Pearl / Felt)
            if (params.mood == AmbientMood::Bright)
                setIntervals ({ 0, 2, 4, 6, 7, 9, 11 });   // Full Lydian shimmer
            else if (params.mood == AmbientMood::Contemplative)
                setIntervals ({ 0, 2, 3, 5, 7, 9, 10 });   // Bittersweet Dorian
            else
                setIntervals ({ 0, 2, 4, 7, 9, 11 });      // Yearning maj9/add6
            break;

        case AmbientProfile::Radigue:
            // Near-static pure ratios (root, fourth, fifth, ninth / octave)
            if (params.mood == AmbientMood::Bright)
                setIntervals ({ 0, 2, 7, 9 });             // Open fifth + sixth + second
            else if (params.mood == AmbientMood::Contemplative)
                setIntervals ({ 0, 5, 7, 10 });            // Deep quartal suspension
            else
                setIntervals ({ 0, 5, 7, 2 });             // Pure 1:1, 4:3, 3:2, 9:8 ratios
            break;
    }
}

void AmbientGenerativeEngine::mutatePitchPool (const GenerativeParams& params) noexcept
{
    // Section 4: Every 4-8 L4 cycles p=0.2 during Drift: re-pick one note, +-4 st max, keep common tone p=0.6
    if (pitchPoolSize < 4 || rand01() > 0.20)
        return;
    if (rand01() < 0.60)
        return; // Keep common tones 60% of the time for continuity!

    const int slot = randInt (1, pitchPoolSize - 1); // Never mutate tonic (slot 0)
    const int delta = randInt (-2, 2);
    if (delta == 0) return;
    // Step cleanly inside a consonant diatonic neighbor (never harsh chromatic cluster)
    static constexpr int kConsonantSteps[7] = { 0, 2, 4, 5, 7, 9, 11 };
    const int rel = mod12 (pitchPool[static_cast<size_t> (slot)] - params.rootPc);
    int bestIdx = 0;
    int bestDist = 99;
    for (int i = 0; i < 7; ++i) {
        const int d = std::abs (kConsonantSteps[i] - rel);
        if (d < bestDist) { bestDist = d; bestIdx = i; }
    }
    const int nextIdx = std::clamp (bestIdx + (delta > 0 ? 1 : -1), 0, 6);
    pitchPool[static_cast<size_t> (slot)] = mod12 (params.rootPc + kConsonantSteps[nextIdx]);
}

bool AmbientGenerativeEngine::violatesHarmonyGuard (int candidateNote, int layer, double nowSec) const noexcept
{
    for (const auto& a : activeNotes) {
        if (! a.active) continue;
        // Hard Rule 1 (Section 4): NEVER the same MIDI note sounding at once across layers
        if (a.note == candidateNote)
            return true;
        // Hard Rule 2 (Section 4): NO two layers within 1 semitone below C4 (MIDI 60)
        if ((candidateNote < 60 || a.note < 60) && a.layer != layer && std::abs (a.note - candidateNote) <= 1)
            return true;
        // Hard Rule 3 (Section 4 Eno rule): semitone clash (e.g. C/Db) max once per 60 s!
        const int pcDiff = std::abs (mod12 (a.note) - mod12 (candidateNote));
        if (a.layer != layer && (pcDiff == 1 || pcDiff == 11) && (nowSec - lastSemitoneClashSec) < 60.0)
            return true;
    }
    return false;
}

int AmbientGenerativeEngine::pickSafeNoteInRegister (int layer, int preferredPitch,
                                                     const GenerativeParams& params, double nowSec) noexcept
{
    const auto reg = params.registers[static_cast<size_t> (layer)];
    const int lo = std::clamp (reg.loNote, 24, 108);
    const int hi = std::clamp (std::max (lo + 4, reg.hiNote), lo + 4, 112);

    // Gather all pool pitches inside [lo, hi]
    int candidates[32];
    int nCand = 0;
    for (int n = lo; n <= hi && nCand < 32; ++n) {
        const int pc = mod12 (n);
        for (int k = 0; k < pitchPoolSize; ++k) {
            if (pitchPool[static_cast<size_t> (k)] == pc) {
                candidates[nCand++] = n;
                break;
            }
        }
    }
    if (nCand == 0)
        return std::clamp (preferredPitch, lo, hi);

    // Sort/pick closest safe candidate to preferredPitch (with slight randomness if preferredPitch < 0)
    if (preferredPitch < 0) {
        for (int tries = 0; tries < 10; ++tries) {
            const int c = candidates[randInt (0, nCand - 1)];
            if (! violatesHarmonyGuard (c, layer, nowSec)) {
                // Record if a deliberate C/Db color clash occurred
                for (const auto& a : activeNotes) {
                    if (a.active && a.layer != layer) {
                        const int pd = std::abs (mod12 (a.note) - mod12 (c));
                        if (pd == 1 || pd == 11) { lastSemitoneClashSec = nowSec; break; }
                    }
                }
                return c;
            }
        }
        return -1; // Skip cleanly rather than violating harmony guard!
    }

    int bestNote = -1;
    int bestScore = 9999;
    for (int i = 0; i < nCand; ++i) {
        const int c = candidates[i];
        if (violatesHarmonyGuard (c, layer, nowSec))
            continue;
        const int dist = std::abs (c - preferredPitch);
        if (dist < bestScore) {
            bestScore = dist;
            bestNote = c;
        }
    }
    if (bestNote >= 0) {
        for (const auto& a : activeNotes) {
            if (a.active && a.layer != layer) {
                const int pd = std::abs (mod12 (a.note) - mod12 (bestNote));
                if (pd == 1 || pd == 11) { lastSemitoneClashSec = nowSec; break; }
            }
        }
    }
    return bestNote;
}

void AmbientGenerativeEngine::scheduleNote (int layer, int note, int velocity,
                                            double onTimeSec, double durationSec) noexcept
{
    if (note < 0 || note > 127)
        return;
    const uint8_t ch = static_cast<uint8_t> (std::clamp (layer, 0, 3));
    const uint8_t vel = static_cast<uint8_t> (std::clamp (velocity, 12, 110));
    const double dur = std::clamp (durationSec, 0.4, 42.0);

    for (auto& e : pending) {
        if (! e.used) {
            e.used = true;
            e.timeSec = std::max (clockSec, onTimeSec);
            e.layer = layer;
            e.status = static_cast<uint8_t> (0x90u | ch);
            e.d1 = static_cast<uint8_t> (note);
            e.d2 = vel;
            break;
        }
    }
    for (auto& e : pending) {
        if (! e.used) {
            e.used = true;
            e.timeSec = std::max (clockSec, onTimeSec) + dur;
            e.layer = layer;
            e.status = static_cast<uint8_t> (0x80u | ch);
            e.d1 = static_cast<uint8_t> (note);
            e.d2 = 0;
            break;
        }
    }
}

void AmbientGenerativeEngine::scheduleCC (int layer, int ccNum, int ccVal, double timeSec) noexcept
{
    const uint8_t ch = static_cast<uint8_t> (std::clamp (layer, 0, 3));
    for (auto& e : pending) {
        if (! e.used) {
            e.used = true;
            e.timeSec = timeSec;
            e.layer = layer;
            e.status = static_cast<uint8_t> (0xB0u | ch);
            e.d1 = static_cast<uint8_t> (std::clamp (ccNum, 0, 127));
            e.d2 = static_cast<uint8_t> (std::clamp (ccVal, 0, 127));
            break;
        }
    }
}

void AmbientGenerativeEngine::schedulePitchBend (int layer, int pb14, double timeSec) noexcept
{
    const uint8_t ch = static_cast<uint8_t> (std::clamp (layer, 0, 3));
    const int v = std::clamp (pb14, 0, 16383);
    for (auto& e : pending) {
        if (! e.used) {
            e.used = true;
            e.timeSec = timeSec;
            e.layer = layer;
            e.status = static_cast<uint8_t> (0xE0u | ch);
            e.d1 = static_cast<uint8_t> (v & 0x7F);
            e.d2 = static_cast<uint8_t> ((v >> 7) & 0x7F);
            break;
        }
    }
}

//==============================================================================
// Profile 1: Eno Coprime Tape Loops (exact Section 4 numbers!)
// Loop lengths: 23.5 / 25.9 / 29.9 / 31.8 s (pairwise coprime in 0.1s -> 18.35 yr cycle)
// Prime alternative: 17.3 / 22.9 / 29.3 / 37.9 s
// 1-2 notes per loop, 3-7 s hold, velocity 28-64 (median 44, +-6), onset jitter sigma 40 ms
//==============================================================================
void AmbientGenerativeEngine::tickEnoLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    static constexpr double kCoprimeA[4] = { 23.5, 25.9, 29.9, 31.8 };
    static constexpr double kCoprimeB[4] = { 17.3, 22.9, 29.3, 37.9 };
    const double loopLen = params.usePrimeLoops ? kCoprimeB[layer] : kCoprimeA[layer];

    // Macro Ma/Density maps note prob x0.25..1.5, rests x2.0..0.6
    const double probScale = 0.35 + 1.15 * static_cast<double> (params.maDensity);
    const double restScale = 1.65 - 1.05 * static_cast<double> (params.maDensity);

    // Real tape loops naturally create 15-35% duty cycle via 3.5-7 s notes inside 23.5-31.8 s coprime loops!
    // Opening cycle (0) always sounds on L1-L3 so pressing Play yields immediate warm ambient music.
    const bool openingCycle = (layerCycleCount[static_cast<size_t> (layer)] == 0 && layer < 3);
    const double fireProb = openingCycle ? 1.0 : std::clamp (0.92 * (0.45 + 0.55 * static_cast<double> (arcA)) * probScale, 0.30, 0.98);
    if (rand01() <= fireProb) {
        const int note = pickSafeNoteInRegister (layer, -1, params, nowSec);
        if (note >= 0) {
            // Velocity 28-64 (median 44, jitter +-6)
            const int vel = std::clamp (46 + randInt (-8, 12) + randInt (-6, 6), 28, 64);
            const double dur = randRange (3.8, 7.0) * (layer == 0 ? 1.35 : 1.0);
            const double jitter = openingCycle ? 0.0 : std::clamp (randGaussian() * 0.040 * (0.5 + 1.5 * params.drift), -0.09, 0.12);
            scheduleNote (layer, note, vel, nowSec + std::max (0.0, jitter), dur);
            layerLastNote[static_cast<size_t> (layer)] = note;

            // Optional gentle second note inside the same coprime loop (1-2 notes per loop -> ensemble IOI ~6s!)
            const double secondChance = (layer == 3) ? 0.25 : 0.62;
            if (rand01() < secondChance * (0.5 + 0.5 * static_cast<double> (arcA)) * probScale) {
                const int note2 = pickSafeNoteInRegister (layer, note + randInt (-4, 5), params, nowSec + dur + 2.0);
                if (note2 >= 0 && note2 != note) {
                    const double gap2 = randRange (5.5, 11.5) * restScale;
                    const double dur2 = randRange (3.4, 6.2);
                    const int vel2 = std::clamp (vel - randInt (2, 8), 26, 60);
                    scheduleNote (layer, note2, vel2, nowSec + gap2, dur2);
                }
            }
        }
    }

    ++layerCycleCount[static_cast<size_t> (layer)];
    // Schedule next onset on the exact coprime loop period (scaled gently by Ma/Density)
    const double effPeriod = loopLen * std::clamp (0.72 + 0.38 * restScale * 0.5, 0.65, 1.35);
    nextLayerSec[static_cast<size_t> (layer)] = nowSec + effPeriod;
}

//==============================================================================
// Profile 2: Japanese Kankyo Ongaku (Yoshimura / Ashikawa — generous Ma!)
//==============================================================================
void AmbientGenerativeEngine::tickKankyoLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    const double probScale = 0.25 + 1.25 * static_cast<double> (params.maDensity);
    const double restScale = 2.0 - 1.4 * static_cast<double> (params.maDensity);

    const bool opening = (layerCycleCount[static_cast<size_t> (layer)] == 0 && layer < 3);
    ++layerCycleCount[static_cast<size_t> (layer)];

    if (layer == 0) {
        // L1: Quiet warm environmental bed / single low tone
        const int note = pickSafeNoteInRegister (0, params.registers[0].loNote + 7, params, nowSec);
        if (note >= 0 && (opening || rand01() < 0.78 * arcA * probScale)) {
            const double dur = randRange (9.0, 15.0);
            scheduleNote (0, note, randInt (30, 48), nowSec, dur);
            layerLastNote[0] = note;
        }
        nextLayerSec[0] = nowSec + randRange (13.0, 20.0) * restScale;
        return;
    }

    if (layer == 1) {
        // L2: Sparse translucent Rhodes/piano dyad with wide rubato stagger
        if (opening || rand01() < 0.70 * arcA * probScale) {
            const int n1 = pickSafeNoteInRegister (1, -1, params, nowSec);
            if (n1 >= 0) {
                const double dur = randRange (4.2, 7.8);
                const int v1 = randInt (32, 54);
                scheduleNote (1, n1, v1, nowSec, dur);
                layerLastNote[1] = n1;
                if (rand01() < 0.55) {
                    const int n2 = pickSafeNoteInRegister (1, n1 + 7, params, nowSec);
                    if (n2 >= 0 && std::abs (n2 - n1) >= 3)
                        scheduleNote (1, n2, std::max (24, v1 - 6), nowSec + randRange (0.06, 0.22), dur * 0.92);
                }
            }
        }
        nextLayerSec[1] = nowSec + randRange (8.0, 15.0) * restScale;
        return;
    }

    if (layer == 2) {
        // L3: Sparse 2-to-3 note crystalline figure framed by deep Ma (6-14 s silence!)
        if (opening || rand01() < 0.72 * arcA * probScale) {
            int cur = pickSafeNoteInRegister (2, layerLastNote[2] + randInt (-3, 4), params, nowSec);
            if (cur >= 0) {
                const int count = randInt (2, 3);
                double t = nowSec;
                for (int k = 0; k < count; ++k) {
                    const int v = std::clamp (48 - k * 5 + randInt (-4, 5), 26, 62);
                    const double hold = randRange (2.4, 4.6);
                    scheduleNote (2, cur, v, t, hold);
                    layerLastNote[2] = cur;
                    t += randRange (1.1, 2.3);
                    const int nextN = pickSafeNoteInRegister (2, cur + (rand01() < 0.5 ? 2 : -2), params, t);
                    if (nextN >= 0) cur = nextN;
                }
            }
        }
        nextLayerSec[2] = nowSec + randRange (8.5, 16.5) * restScale;
        return;
    }

    // L4: Ultra-sparse distant harmonic glass / room breath (ZERO fast arp!)
    if (rand01() < 0.52 * arcA * probScale) {
        const int n = pickSafeNoteInRegister (3, -1, params, nowSec);
        if (n >= 0) {
            scheduleNote (3, n, randInt (24, 42), nowSec, randRange (4.0, 7.5));
            layerLastNote[3] = n;
        }
    }
    nextLayerSec[3] = nowSec + randRange (14.0, 26.0) * restScale;
}

//==============================================================================
// Profile 3: Budd Soft-Pedal Piano & Shimmer (The Pearl / Plateaux of Mirror / Felt)
//==============================================================================
void AmbientGenerativeEngine::tickBuddLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    const double probScale = 0.25 + 1.25 * static_cast<double> (params.maDensity);
    const double restScale = 2.0 - 1.4 * static_cast<double> (params.maDensity);

    const bool opening = (layerCycleCount[static_cast<size_t> (layer)] == 0 && layer < 3);

    if (layer == 0) {
        // L1: Deep warm soft pedal root/fifth anchor
        const int target = (layerCycleCount[0] % 3 == 2) ? (params.registers[0].loNote + 7) : (params.registers[0].loNote + 2);
        const int n = pickSafeNoteInRegister (0, target, params, nowSec);
        if (n >= 0 && (opening || rand01() < 0.85 * arcA * probScale)) {
            const double dur = randRange (11.0, 18.0);
            scheduleNote (0, n, randInt (32, 50), nowSec, dur);
            layerLastNote[0] = n;
        }
        ++layerCycleCount[0];
        nextLayerSec[0] = nowSec + randRange (12.0, 19.0) * restScale;
        return;
    }

    if (layer == 1) {
        // L2: Asynchronous lush choir/pad cloud (2-3 gentle staggered voices)
        ++layerCycleCount[1];
        if (opening || rand01() < 0.80 * arcA * probScale) {
            const int n1 = pickSafeNoteInRegister (1, -1, params, nowSec);
            if (n1 >= 0) {
                const double dur = randRange (7.5, 13.5);
                const int v1 = randInt (30, 50);
                scheduleNote (1, n1, v1, nowSec, dur);
                layerLastNote[1] = n1;
                const int n2 = pickSafeNoteInRegister (1, n1 + 5, params, nowSec);
                if (n2 >= 0 && std::abs (n2 - n1) >= 3)
                    scheduleNote (1, n2, std::max (24, v1 - 5), nowSec + randRange (0.14, 0.42), dur * 0.94);
            }
        }
        nextLayerSec[1] = nowSec + randRange (10.5, 17.5) * restScale;
        return;
    }

    if (layer == 2) {
        // L3: Yearning soft-pedal piano motif (3-5 slow singing notes with prominent sustain)
        if (buddPhraseRemaining <= 0) {
            if (rand01() > 0.78 * arcA * probScale) {
                nextLayerSec[2] = nowSec + randRange (4.5, 9.0) * restScale;
                return;
            }
            buddPhraseRemaining = randInt (3, 5);
            buddContourDir = rand01() < 0.55 ? 1 : -1;
            const int startN = pickSafeNoteInRegister (2, (params.registers[2].loNote + params.registers[2].hiNote) / 2, params, nowSec);
            if (startN >= 0) buddLastMotifNote = startN;
        }

        const int stepTarget = buddLastMotifNote + buddContourDir * randInt (1, 3);
        int note = pickSafeNoteInRegister (2, stepTarget, params, nowSec);
        if (note < 0) note = pickSafeNoteInRegister (2, -1, params, nowSec);
        if (note >= 0) {
            buddLastMotifNote = note;
            if (note >= params.registers[2].hiNote - 2) buddContourDir = -1;
            else if (note <= params.registers[2].loNote + 2) buddContourDir = 1;

            const bool isCadence = (buddPhraseRemaining == 1);
            const double hold = isCadence ? randRange (5.0, 8.5) : randRange (3.2, 5.8);
            const int vel = std::clamp ((isCadence ? 36 : 46) + randInt (-8, 8), 26, 58);
            const double rubato = std::clamp (randGaussian() * 0.045 * (0.5 + params.drift), -0.06, 0.09);
            scheduleNote (2, note, vel, nowSec + std::max (0.0, rubato), hold);
            layerLastNote[2] = note;
        }

        --buddPhraseRemaining;
        if (buddPhraseRemaining <= 0) {
            nextLayerSec[2] = nowSec + randRange (7.0, 14.5) * restScale; // Breathing Ma after phrase
        } else {
            nextLayerSec[2] = nowSec + randRange (1.7, 3.8) * (0.75 + 0.45 * restScale * 0.5);
        }
        return;
    }

    // L4: Rare octave/fifth shimmer halo above L3 (spaced 15-28 s, ZERO arp!)
    if (rand01() < 0.55 * arcA * probScale) {
        const int target = layerLastNote[2] + (rand01() < 0.65 ? 12 : 7);
        const int n = pickSafeNoteInRegister (3, target, params, nowSec);
        if (n >= 0) {
            scheduleNote (3, n, randInt (22, 40), nowSec, randRange (5.5, 9.5));
            layerLastNote[3] = n;
        }
    }
    nextLayerSec[3] = nowSec + randRange (15.0, 28.0) * restScale;
}

//==============================================================================
// Profile 4: Radigue Just-Intonation Beating Drone & Field Swells
// Near-static overlapping 16-32 s tones + subtle continuous pitch-bend beating
//==============================================================================
void AmbientGenerativeEngine::tickRadigueLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    const double probScale = 0.25 + 1.25 * static_cast<double> (params.maDensity);
    const double restScale = 2.0 - 1.4 * static_cast<double> (params.maDensity);

    if (layer == 0 || layer == 1) {
        // L1 & L2: Long overlapping crossfaded pure-interval drone tones
        const int n = pickSafeNoteInRegister (layer, -1, params, nowSec);
        if (n >= 0 && rand01() < std::max (0.65, 0.90 * arcA * probScale)) {
            const double dur = randRange (18.0, 30.0);
            const int vel = randInt (34, 52);
            scheduleNote (layer, n, vel, nowSec, dur);
            layerLastNote[static_cast<size_t> (layer)] = n;
            // Overlap gently before previous tone decays (Radigue tape crossfade!)
            nextLayerSec[static_cast<size_t> (layer)] = nowSec + dur * randRange (0.72, 0.88);
            return;
        }
        nextLayerSec[static_cast<size_t> (layer)] = nowSec + randRange (10.0, 16.0) * restScale;
        return;
    }

    if (layer == 2) {
        // L3: Very sparse distant single tonal anchor (Biosphere / Roden)
        if (rand01() < 0.45 * arcA * probScale) {
            const int n = pickSafeNoteInRegister (2, -1, params, nowSec);
            if (n >= 0) {
                scheduleNote (2, n, randInt (24, 42), nowSec, randRange (7.0, 13.0));
                layerLastNote[2] = n;
            }
        }
        nextLayerSec[2] = nowSec + randRange (16.0, 28.0) * restScale;
        return;
    }

    // L4: Subtle lowercase field-recording / overtone breath swell (18-30 s!)
    if (rand01() < 0.65 * arcA * probScale) {
        const int n = pickSafeNoteInRegister (3, params.registers[3].loNote + 5, params, nowSec);
        if (n >= 0) {
            scheduleNote (3, n, randInt (24, 40), nowSec, randRange (14.0, 24.0));
            layerLastNote[3] = n;
        }
    }
    nextLayerSec[3] = nowSec + randRange (16.0, 26.0) * restScale;
}

void AmbientGenerativeEngine::tickBreathingCCs (double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    if (nowSec < nextCcSec)
        return;
    nextCcSec = nowSec + 0.14; // Smooth ~7 Hz breathing updates (lightweight, musical)

    const double driftRate = 0.04 + 0.14 * static_cast<double> (params.drift);
    for (int l = 0; l < 4; ++l) {
        ccPhases[static_cast<size_t> (l)] += 0.14 * driftRate * (1.0 + 0.23 * l);
        const double ph = ccPhases[static_cast<size_t> (l)];
        const double wave1 = 0.5 + 0.5 * std::sin (ph);
        const double wave2 = 0.5 + 0.5 * std::sin (ph * 0.63 + 1.4);

        // CC11 (Expression swell) & CC74 (Brightness drift) & CC1 (Mod)
        const int cc11 = std::clamp (static_cast<int> (std::lround (54.0 + 52.0 * (0.45 * wave1 + 0.55 * arcA))), 28, 118);
        const int cc74 = std::clamp (static_cast<int> (std::lround (42.0 + 58.0 * wave2 * (0.6 + 0.4 * arcA))), 22, 114);
        scheduleCC (l, 11, cc11, nowSec);
        scheduleCC (l, 74, cc74, nowSec);

        // Radigue beating / Tape Age micro-detune via 14-bit Pitch Bend (assume +-2 semitones = +-200 cents)
        if (params.profile == AmbientProfile::Radigue || params.tapeAge > 0.35f) {
            const double cents = (params.profile == AmbientProfile::Radigue)
                ? (4.0 + 6.0 * params.drift) * std::sin (ph * 0.37 + l * 1.1)
                : (3.0 * params.tapeAge) * std::sin (ph * 0.71 + l * 0.8);
            const int pb = 8192 + static_cast<int> (std::lround ((cents / 200.0) * 8192.0));
            schedulePitchBend (l, pb, nowSec);
        }
    }
}

void AmbientGenerativeEngine::updateOrbit (double dtSec, const GenerativeParams& params, float& outX, float& outY) noexcept
{
    if (params.manualOrbit) {
        outX = std::clamp (params.manualOrbitX, 0.0f, 1.0f);
        outY = std::clamp (params.manualOrbitY, 0.0f, 1.0f);
        return;
    }

    // Orbit period 30 s .. 12 min controlled by Drift macro (Drift=1 -> 30s, Drift=0 -> 360s)
    const double periodSec = 360.0 * std::pow (30.0 / 360.0, std::clamp (static_cast<double> (params.drift), 0.0, 1.0));
    orbitPhase += dtSec / std::max (10.0, periodSec);
    if (orbitPhase >= 1.0) orbitPhase -= 1.0;

    const double a = orbitPhase * kTwoPi;
    float x = 0.5f, y = 0.5f;

    switch (params.orbitMode) {
        case OrbitMode::Circle:
            x = 0.5f + 0.38f * static_cast<float> (std::cos (a));
            y = 0.5f + 0.38f * static_cast<float> (std::sin (a));
            break;
        case OrbitMode::Figure8:
            x = 0.5f + 0.40f * static_cast<float> (std::sin (a));
            y = 0.5f + 0.34f * static_cast<float> (std::sin (2.0 * a));
            break;
        case OrbitMode::Lissajous: // 2:3
            x = 0.5f + 0.40f * static_cast<float> (std::sin (2.0 * a));
            y = 0.5f + 0.38f * static_cast<float> (std::sin (3.0 * a + 0.4));
            break;
        case OrbitMode::DrunkWalk: {
            // Smooth Ornstein-Uhlenbeck random walk (sigma 0.01..0.05/s)
            const float sigma = 0.012f + 0.038f * params.drift;
            const float dtF = static_cast<float> (dtSec);
            drunkVx += (0.5f - drunkX) * 0.08f * dtF + static_cast<float> (randGaussian()) * sigma * std::sqrt (dtF);
            drunkVy += (0.5f - drunkY) * 0.08f * dtF + static_cast<float> (randGaussian()) * sigma * std::sqrt (dtF);
            drunkVx *= std::exp (-0.8f * dtF);
            drunkVy *= std::exp (-0.8f * dtF);
            drunkX = std::clamp (drunkX + drunkVx * dtF, 0.08f, 0.92f);
            drunkY = std::clamp (drunkY + drunkVy * dtF, 0.08f, 0.92f);
            x = drunkX;
            y = drunkY;
            break;
        }
        case OrbitMode::Pendulum:
            x = 0.5f + 0.42f * static_cast<float> (std::sin (a));
            y = 0.5f + 0.24f * static_cast<float> (std::cos (2.0 * a));
            break;
        case OrbitMode::Drawn:
            if (drawnOrbit.hasPath()) {
                drawnOrbit.sample (static_cast<float> (orbitPhase), x, y);
            } else {
                x = 0.5f + 0.38f * static_cast<float> (std::cos (a));
                y = 0.5f + 0.38f * static_cast<float> (std::sin (a));
            }
            break;
    }

    outX = std::clamp (x, 0.0f, 1.0f);
    outY = std::clamp (y, 0.0f, 1.0f);
}

float AmbientGenerativeEngine::computeArcDensity (double arcP, ArcMode mode, ArcStage& outStage,
                                                  std::array<float, 4>& outLayerGates,
                                                  float& outTapeAgeBonus) const noexcept
{
    outTapeAgeBonus = 0.0f;

    if (mode == ArcMode::DayMode) {
        // Reflection-inspired circadian curve: 07:00 A=0.3, 13:00-17:00 A=0.9, 21:00 A=0.5, 04:00-06:00 A=0.15
        const std::time_t now = std::time (nullptr);
        std::tm localTm {};
        localtime_r (&now, &localTm);
        const float hr = static_cast<float> (localTm.tm_hour) + static_cast<float> (localTm.tm_min) / 60.0f;
        float a = 0.5f;
        if (hr >= 4.0f && hr < 7.0f)       a = 0.15f + 0.15f * ((hr - 4.0f) / 3.0f);
        else if (hr >= 7.0f && hr < 13.0f) a = 0.30f + 0.60f * ((hr - 7.0f) / 6.0f);
        else if (hr >= 13.0f && hr < 17.0f) a = 0.90f;
        else if (hr >= 17.0f && hr < 21.0f) a = 0.90f - 0.40f * ((hr - 17.0f) / 4.0f);
        else {
            const float nightHr = (hr >= 21.0f) ? (hr - 21.0f) : (hr + 3.0f);
            a = 0.50f - 0.35f * std::clamp (nightHr / 7.0f, 0.0f, 1.0f);
        }
        outStage = (a < 0.35f) ? ArcStage::Intro : (a > 0.75f ? ArcStage::Bloom : ArcStage::Drift);
        outLayerGates = {{ 1.0f, smoothStep (0.18f, 0.35f, a), smoothStep (0.28f, 0.50f, a), smoothStep (0.22f, 0.42f, a) }};
        return a;
    }

    if (mode == ArcMode::Endless) {
        // Gentle infinite tide between Bloom and Drift (all layers alive, zero hard ending)
        const float tide = 0.78f + 0.16f * std::sin (static_cast<float> (arcP * kTwoPi));
        outStage = (tide > 0.84f) ? ArcStage::Bloom : ArcStage::Drift;
        outLayerGates = {{ 1.0f, 1.0f, 1.0f, 1.0f }};
        return tide;
    }

    // Exact Section 4 Auto Arc / Manual Scrub curve:
    // Intro 0-15% (A 0.2->0.6, layers enter L1, L2, L4, L3)
    // Bloom 15-45% (A 0.6->1.0)
    // Drift 45-80% (A ~0.85 +- 0.1 slow sine; pool mutation only here)
    // Decay 80-100% (exponential -> 0.15, exits L3, L4, L2, L1; Tape Age +20%)
    const float p = std::clamp (static_cast<float> (arcP), 0.0f, 1.0f);

    // Layer entrances in Intro (L1 -> L2 -> L4 -> L3) & exits in Decay (L3 -> L4 -> L2 -> L1)
    const float inL1 = smoothStep (0.00f, 0.04f, p);
    const float inL2 = smoothStep (0.03f, 0.08f, p);
    const float inL4 = smoothStep (0.07f, 0.12f, p);
    const float inL3 = smoothStep (0.10f, 0.15f, p);

    const float outL3 = 1.0f - smoothStep (0.80f, 0.87f, p);
    const float outL4 = 1.0f - smoothStep (0.84f, 0.91f, p);
    const float outL2 = 1.0f - smoothStep (0.89f, 0.95f, p);
    const float outL1 = 1.0f - smoothStep (0.93f, 0.995f, p);

    outLayerGates = {{ inL1 * outL1, inL2 * outL2, inL3 * outL3, inL4 * outL4 }};

    if (p < 0.15f) {
        outStage = ArcStage::Intro;
        return 0.20f + 0.40f * (p / 0.15f);
    }
    if (p < 0.45f) {
        outStage = ArcStage::Bloom;
        const float u = (p - 0.15f) / 0.30f;
        return 0.60f + 0.40f * smoothStep (0.0f, 1.0f, u);
    }
    if (p < 0.80f) {
        outStage = ArcStage::Drift;
        const float u = (p - 0.45f) / 0.35f;
        return 0.85f + 0.10f * std::sin (u * static_cast<float> (kTwoPi) * 1.5f);
    }
    outStage = ArcStage::Decay;
    const float u = (p - 0.80f) / 0.20f;
    outTapeAgeBonus = 0.20f * u;
    return 0.15f + 0.70f * std::exp (-3.2f * u);
}

void AmbientGenerativeEngine::processBlock (std::array<juce::MidiBuffer, 4>& outPartMidi,
                                            std::array<float, 4>& outLayerMixGain,
                                            const juce::MidiBuffer& incomingHostMidi,
                                            int numSamples,
                                            bool hostPlaying,
                                            double /*hostBpm*/,
                                            const GenerativeParams& params,
                                            GenerativeTelemetry& telemetry,
                                            aether::MidiCaptureFifo& captureFifo,
                                            aether::MidiCaptureFifo* liveRouterFifo) noexcept
{
    for (auto& mb : outPartMidi)
        mb.clear();

    if (numSamples <= 0)
        return;

    const double blockDurSec = static_cast<double> (numSamples) / sr;

    // Pass live keyboard input cleanly to Layer 3 (Voice/Motif) so the user can always improvise over the ambient world!
    for (const auto meta : incomingHostMidi) {
        const auto msg = meta.getMessage();
        const int ch = msg.getChannel();
        if (ch >= 1 && ch <= 4)
            outPartMidi[static_cast<size_t> (ch - 1)].addEvent (msg, meta.samplePosition);
        else
            outPartMidi[2].addEvent (msg, meta.samplePosition);
    }

    if (restartArcPending.exchange (false, std::memory_order_acq_rel)) {
        arcElapsedSec = 0.0;
    }

    const bool running = hostPlaying || params.freeRun;
    telemetry.isRunning.store (running, std::memory_order_relaxed);
    telemetry.activeSeed.store (currentSeed, std::memory_order_relaxed);

    if (panicPending.exchange (false, std::memory_order_acq_rel) || (wasRunning && ! running)) {
        for (int l = 0; l < 4; ++l) {
            outPartMidi[static_cast<size_t> (l)].addEvent (juce::MidiMessage::allNotesOff (l + 1), 0);
            outPartMidi[static_cast<size_t> (l)].addEvent (juce::MidiMessage::pitchWheel (l + 1, 8192), 0);
        }
        for (auto& e : pending) e.used = false;
        for (auto& a : activeNotes) a.active = false;
        wasRunning = running;
        outLayerMixGain = {{ 1.0f, 1.0f, 1.0f, 1.0f }};
        return;
    }
    wasRunning = running;

    if (lastProfile != static_cast<int> (params.profile)
        || lastMood != static_cast<int> (params.mood)
        || lastRootPc != mod12 (params.rootPc))
    {
        rebuildPitchPool (params);
    }

    uint16_t mask = 0;
    for (int i = 0; i < pitchPoolSize; ++i)
        mask |= static_cast<uint16_t> (1u << mod12 (pitchPool[static_cast<size_t> (i)]));
    telemetry.pitchPoolMask.store (mask, std::memory_order_relaxed);

    // 1. Advance Piece Arc & 2D Spatial Orbit
    const double arcDurSec = std::clamp (static_cast<double> (params.arcMinutes), 1.0, 60.0) * 60.0;
    if (running) {
        arcElapsedSec += blockDurSec;
        if (arcElapsedSec >= arcDurSec) {
            if (params.arcMode == ArcMode::AutoArc)
                arcElapsedSec -= arcDurSec; // Loop cleanly after Decay finishes
            else
                arcElapsedSec = std::fmod (arcElapsedSec, arcDurSec);
        }
    }

    const double arcP = (params.arcMode == ArcMode::Manual)
        ? std::clamp (static_cast<double> (params.manualArc), 0.0, 1.0)
        : std::clamp (arcElapsedSec / arcDurSec, 0.0, 1.0);

    ArcStage stage = ArcStage::Intro;
    std::array<float, 4> arcLayerGates {{ 1.0f, 1.0f, 1.0f, 1.0f }};
    float tapeAgeBonus = 0.0f;
    const float arcA = computeArcDensity (arcP, params.arcMode, stage, arcLayerGates, tapeAgeBonus);

    float ox = 0.5f, oy = 0.5f;
    updateOrbit (running ? blockDurSec : 0.0, params, ox, oy);

    // Exact Section 4 bilinear corner weights: w1=(1-x)(1-y), w2=x(1-y), w3=(1-x)y, w4=xy; gain = sqrt(w)
    const std::array<float, 4> w {{
        (1.0f - ox) * (1.0f - oy),
        ox * (1.0f - oy),
        (1.0f - ox) * oy,
        ox * oy
    }};
    const float od = std::clamp (params.orbitDepth, 0.0f, 1.0f);
    for (size_t i = 0; i < 4; ++i) {
        // Normalize sqrt(w) around ~0.5 -> unity at center so orbit blends without losing loudness!
        const float cornerGain = std::min (1.15f, std::sqrt (std::max (0.0f, w[i])) * 1.48f);
        const float blended = (1.0f - od) * 1.0f + od * cornerGain;
        outLayerMixGain[i] = blended * arcLayerGates[i];
        telemetry.cornerGain[i].store (cornerGain, std::memory_order_relaxed);
        telemetry.arcLayerGate[i].store (arcLayerGates[i], std::memory_order_relaxed);
    }

    telemetry.orbitX.store (ox, std::memory_order_relaxed);
    telemetry.orbitY.store (oy, std::memory_order_relaxed);
    telemetry.arcProgress.store (static_cast<float> (arcP), std::memory_order_relaxed);
    telemetry.arcDensity.store (arcA, std::memory_order_relaxed);
    telemetry.arcStage.store (static_cast<int> (stage), std::memory_order_relaxed);
    telemetry.tapeAgeBonus.store (tapeAgeBonus, std::memory_order_relaxed);

    if (! running)
        return;

    const double blockStart = clockSec;
    const double blockEnd   = clockSec + blockDurSec;

    // 2. Expire finished active notes cleanly
    for (auto& a : activeNotes) {
        if (a.active && a.offTimeSec <= blockStart)
            a.active = false;
    }

    // 3. Tick each of the 4 layers (a silent corner still keeps running per Section 4!)
    for (int l = 0; l < 4; ++l) {
        if (! params.layerEnabled[static_cast<size_t> (l)])
            continue;
        if (blockEnd >= nextLayerSec[static_cast<size_t> (l)]) {
            const double triggerT = std::max (blockStart, nextLayerSec[static_cast<size_t> (l)]);
            const int prevL4Cycles = layerCycleCount[3];
            switch (params.profile) {
                case AmbientProfile::Eno:     tickEnoLayer     (l, triggerT, arcA, params); break;
                case AmbientProfile::Kankyo:  tickKankyoLayer  (l, triggerT, arcA, params); break;
                case AmbientProfile::Budd:    tickBuddLayer    (l, triggerT, arcA, params); break;
                case AmbientProfile::Radigue: tickRadigueLayer (l, triggerT, arcA, params); break;
            }
            // Pool mutation ONLY during Drift phase (Section 4)
            if (l == 3 && stage == ArcStage::Drift && layerCycleCount[3] != prevL4Cycles
                && (layerCycleCount[3] % 4) == 0)
            {
                mutatePitchPool (params);
            }
        }
    }

    tickBreathingCCs (blockStart, arcA, params);

    // 4. Flush all scheduled events falling within [blockStart, blockEnd)
    for (auto& e : pending) {
        if (! e.used || e.timeSec >= blockEnd)
            continue;

        const int sampleOffset = std::clamp (static_cast<int> (std::lround ((e.timeSec - blockStart) * sr)),
                                             0, std::max (0, numSamples - 1));
        const uint8_t bytes[3] { e.status, e.d1, e.d2 };
        const juce::MidiMessage msg (bytes, 3);
        const int l = std::clamp (e.layer, 0, 3);
        outPartMidi[static_cast<size_t> (l)].addEvent (msg, sampleOffset);

        // Track active notes & live canvas note-ring sparks
        const uint8_t type = e.status & 0xF0u;
        if (type == 0x90u && e.d2 > 0) {
            telemetry.lastNote[static_cast<size_t> (l)].store (static_cast<int> (e.d1), std::memory_order_relaxed);
            telemetry.lastVel[static_cast<size_t> (l)].store (static_cast<float> (e.d2) / 127.0f, std::memory_order_relaxed);
            telemetry.noteTriggerSerial[static_cast<size_t> (l)].fetch_add (1, std::memory_order_relaxed);
            for (auto& a : activeNotes) {
                if (! a.active) {
                    a.active = true;
                    a.layer = l;
                    a.note = static_cast<int> (e.d1);
                    a.offTimeSec = e.timeSec + 8.0; // Conservative upper bound until note-off
                    break;
                }
            }
        } else if (type == 0x80u || (type == 0x90u && e.d2 == 0)) {
            for (auto& a : activeNotes) {
                if (a.active && a.layer == l && a.note == static_cast<int> (e.d1)) {
                    a.active = false;
                    break;
                }
            }
        }

        // Mirror to rolling 4-track MIDI capture + live CoreMIDI virtual ports
        aether::CapturedMidiEvent cap;
        cap.timestampSec = e.timeSec;
        cap.agentIndex   = static_cast<uint8_t> (l);
        cap.numBytes     = 3;
        cap.data[0]      = e.status;
        cap.data[1]      = e.d1;
        cap.data[2]      = e.d2;
        captureFifo.push (cap);
        if (liveRouterFifo != nullptr)
            liveRouterFifo->push (cap);

        e.used = false;
    }

    clockSec = blockEnd;
}

} // namespace aether_ambient
