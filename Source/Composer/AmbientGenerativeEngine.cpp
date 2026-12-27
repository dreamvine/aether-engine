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

// Curated emotional, non-dark chord progressions per (Profile, Mood)
// Each chord: { rootOffsetSemis, iv1, iv2, iv3, iv4 } relative to chord root
struct ChordDef {
    int rootOff;
    int tones[4]; // +root gives 5 chord tones
};

// Eno: floating Airports / Discreet / Basinski harmonic drift
constexpr ChordDef kEnoCalm[4] = {
    { 0, { 4, 7, 11, 2 } }, // I maj9
    { 5, { 4, 7, 11, 2 } }, // IV maj9
    { 9, { 3, 7, 10, 2 } }, // vi9
    { 7, { 5, 7, 10, 2 } }  // V9sus4
};
constexpr ChordDef kEnoBright[4] = {
    { 0, { 4, 7, 11, 6 } }, // I maj7(#11)
    { 2, { 4, 7, 9,  2 } }, // II add9 (Lydian lift!)
    { 9, { 3, 7, 10, 2 } }, // vi9
    { 7, { 4, 7, 11, 2 } }  // V maj9
};
constexpr ChordDef kEnoContemp[4] = {
    { 0, { 3, 7, 10, 2 } }, // i9
    { 8, { 4, 7, 11, 2 } }, // bVI maj9
    { 3, { 4, 7, 11, 2 } }, // bIII maj9
    { 5, { 3, 7, 10, 2 } }  // iv9
};

// Kankyo: luminous Japanese city-ambient / Yoshimura / Sakamoto color chords
constexpr ChordDef kKankyoCalm[6] = {
    { 0, { 4, 7, 11, 2 } }, // I maj9
    { 2, { 5, 7, 10, 2 } }, // II9sus4
    { 4, { 3, 7, 10, 2 } }, // iii9
    { 5, { 4, 7, 9, 11 } }, // IV maj13
    { 9, { 3, 7, 10, 5 } }, // vi11
    { 7, { 4, 7, 9,  2 } }  // V6/9
};
constexpr ChordDef kKankyoBright[6] = {
    { 0, { 4, 7, 9,  2 } }, // I 6/9
    { 7, { 4, 7, 11, 2 } }, // V maj9
    { 5, { 4, 7, 11, 6 } }, // IV maj7(#11)
    { 4, { 3, 7, 10, 2 } }, // iii9
    { 2, { 3, 7, 10, 5 } }, // ii11
    { 7, { 5, 7, 9,  2 } }  // V13sus4
};
constexpr ChordDef kKankyoContemp[6] = {
    { 0, { 3, 7, 10, 5 } }, // i11
    { 5, { 4, 7, 9,  2 } }, // IV6/9 (Dorian!)
    { 10,{ 4, 7, 11, 2 } }, // bVII maj9
    { 7, { 3, 7, 10, 2 } }, // v9
    { 3, { 4, 7, 11, 2 } }, // bIII maj9
    { 2, { 5, 7, 10, 2 } }  // ii9sus4
};

// Budd: aching emotional songwriter progressions (Plateaux / Nils Frahm / Aphex Rhubarb)
constexpr ChordDef kBuddCalm[6] = {
    { 0, { 4, 7, 2, 11 } }, // I add9/maj7
    { 7, { 4, 7, 2,  9 } }, // V add9
    { 9, { 3, 7, 10, 2 } }, // vi9
    { 5, { 4, 7, 11, 2 } }, // IV maj9
    { 2, { 3, 7, 10, 2 } }, // ii9
    { 7, { 5, 7, 2, 10 } }  // V9sus4
};
constexpr ChordDef kBuddBright[6] = {
    { 0, { 4, 7, 11, 2 } }, // I maj9
    { 5, { 4, 7, 11, 6 } }, // IV Lydian
    { 9, { 3, 7, 10, 2 } }, // vi9
    { 4, { 3, 7, 10, 2 } }, // iii9
    { 5, { 4, 7, 9,  2 } }, // IV 6/9
    { 7, { 4, 7, 2,  9 } }  // V 6/9
};
constexpr ChordDef kBuddContemp[6] = {
    { 0, { 3, 7, 10, 2 } }, // i9
    { 10,{ 4, 7, 2,  9 } }, // bVII add9
    { 8, { 4, 7, 11, 2 } }, // bVI maj9
    { 3, { 4, 7, 2, 11 } }, // bIII maj9
    { 5, { 3, 7, 10, 2 } }, // iv9
    { 7, { 5, 7, 10, 2 } }  // v9sus4
};

// Radigue / Cinematic Swell: grand modal orchestral shifts (Blade Runner / Stars of the Lid / Ocean)
constexpr ChordDef kRadigueCalm[4] = {
    { 0, { 7, 2, 4, 11 } }, // I5(add9)
    { 10,{ 7, 2, 4,  9 } }, // bVII sus2/6
    { 5, { 7, 2, 4, 11 } }, // IV maj9
    { 2, { 5, 7, 10, 2 } }  // ii11sus
};
constexpr ChordDef kRadigueBright[4] = {
    { 0, { 4, 7, 11, 6 } }, // I Lydian
    { 2, { 4, 7, 9,  2 } }, // II add9
    { 7, { 4, 7, 11, 2 } }, // V maj9
    { 5, { 4, 7, 11, 6 } }  // IV Lydian
};
constexpr ChordDef kRadigueContemp[4] = {
    { 0, { 3, 7, 2, 10 } }, // i9
    { 8, { 4, 7, 11, 2 } }, // bVI maj9
    { 5, { 3, 7, 10, 2 } }, // iv9
    { 10,{ 4, 7, 2,  9 } }  // bVII add9
};

const ChordDef& getChordForStep (AmbientProfile prof, AmbientMood mood, int step) noexcept
{
    switch (prof) {
        case AmbientProfile::Eno:
            if (mood == AmbientMood::Bright)        return kEnoBright[step % 4];
            if (mood == AmbientMood::Contemplative) return kEnoContemp[step % 4];
            return kEnoCalm[step % 4];
        case AmbientProfile::Kankyo:
            if (mood == AmbientMood::Bright)        return kKankyoBright[step % 6];
            if (mood == AmbientMood::Contemplative) return kKankyoContemp[step % 6];
            return kKankyoCalm[step % 6];
        case AmbientProfile::Budd:
            if (mood == AmbientMood::Bright)        return kBuddBright[step % 6];
            if (mood == AmbientMood::Contemplative) return kBuddContemp[step % 6];
            return kBuddCalm[step % 6];
        case AmbientProfile::Radigue:
            if (mood == AmbientMood::Bright)        return kRadigueBright[step % 4];
            if (mood == AmbientMood::Contemplative) return kRadigueContemp[step % 4];
            return kRadigueCalm[step % 4];
    }
    return kEnoCalm[step % 4];
}

double chordDurationForProfile (AmbientProfile prof, float drift) noexcept
{
    const double speedScale = std::clamp (1.28 - 0.56 * static_cast<double> (drift), 0.65, 1.35);
    switch (prof) {
        case AmbientProfile::Eno:     return 12.0 * speedScale;
        case AmbientProfile::Kankyo:  return  8.5 * speedScale;
        case AmbientProfile::Budd:    return  9.5 * speedScale;
        case AmbientProfile::Radigue: return 14.0 * speedScale;
    }
    return 10.0 * speedScale;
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
    chordStepIndex = 0;
    nextChordSec = 9.0;
    nextCcSec = 0.0;
    // IMMEDIATE lush ensemble opening: L1 at 20 ms, L2 at 180 ms, L3 at 500 ms, L4 at 1.25 s!
    nextLayerSec = {{ 0.02, 0.18, 0.50, 1.25 }};
    layerCycleCount.fill (0);
    for (auto& e : pending) e.used = false;
    for (auto& a : activeNotes) a.active = false;
}

void AmbientGenerativeEngine::reseed (uint64_t newSeed) noexcept
{
    currentSeed = (newSeed == 0) ? 0xE10A1979ULL : newSeed;
    rngState = currentSeed ^ 0x9E3779B97F4A7C15ULL;
    lastProfile = -1; // Force fresh harmony & motifs rebuild
    buildEnoMotifs();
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

void AmbientGenerativeEngine::buildEnoMotifs() noexcept
{
    // Create distinct, memorable repeating tape-loop cells for L2 and L3 (seeded per world!)
    for (int l = 0; l < 4; ++l) {
        auto& m = enoMotifs[static_cast<size_t> (l)];
        if (l == 1) {
            // L2: 2-note warm harmonic interval or suspension cell
            m.count = 2;
            m.degrees = {{ randInt (0, 2), randInt (2, 4), 1, 3 }};
            m.offsets = {{ 0.0, randRange (0.08, 0.35), 2.5, 4.0 }};
            m.durs    = {{ randRange (4.2, 5.8), randRange (3.8, 5.4), 3.0, 3.0 }};
            m.vels    = {{ randInt (58, 72), randInt (52, 66), 55, 55 }};
        } else if (l == 2) {
            // L3: 3-to-4 note signature repeating tape-loop melody (Airports / Disintegration!)
            m.count = randInt (3, 4);
            double t = 0.0;
            for (int k = 0; k < m.count; ++k) {
                m.degrees[static_cast<size_t> (k)] = (k == 0) ? randInt (0, 2) : randInt (0, 4);
                m.offsets[static_cast<size_t> (k)] = t;
                m.durs[static_cast<size_t> (k)]    = randRange (1.6, 3.0);
                m.vels[static_cast<size_t> (k)]    = std::clamp (72 - k * 5 + randInt (-4, 6), 52, 84);
                t += randRange (0.75, 1.55);
            }
        } else {
            m.count = 1;
            m.degrees = {{ 0, 2, 4, 1 }};
            m.offsets = {{ 0.0, 1.0, 2.0, 3.0 }};
            m.durs    = {{ 6.5, 4.0, 4.0, 4.0 }};
            m.vels    = {{ 64, 56, 56, 56 }};
        }
    }
}

void AmbientGenerativeEngine::rebuildHarmony (const GenerativeParams& params) noexcept
{
    const int r = mod12 (params.rootPc);
    lastProfile = static_cast<int> (params.profile);
    lastMood    = static_cast<int> (params.mood);
    lastRootPc  = r;

    auto setScale = [&] (std::initializer_list<int> ivs) {
        scalePoolSize = 0;
        for (int iv : ivs)
            if (scalePoolSize < 7)
                scalePool[static_cast<size_t> (scalePoolSize++)] = mod12 (r + iv);
    };

    if (params.mood == AmbientMood::Bright)
        setScale ({ 0, 2, 4, 6, 7, 9, 11 }); // Luminous Lydian
    else if (params.mood == AmbientMood::Contemplative)
        setScale ({ 0, 2, 3, 5, 7, 9, 10 }); // Warm Dorian / Aeolian
    else
        setScale ({ 0, 2, 4, 5, 7, 9, 11 }); // Major / Ionian

    // Load active chord from current progression step
    const auto& cd = getChordForStep (params.profile, params.mood, chordStepIndex);
    chordRootPc = mod12 (r + cd.rootOff);
    activeChordSize = 5;
    activeChord[0] = chordRootPc;
    for (int i = 0; i < 4; ++i)
        activeChord[static_cast<size_t> (i + 1)] = mod12 (chordRootPc + cd.tones[i]);
}

void AmbientGenerativeEngine::advanceChordProgression (double nowSec, const GenerativeParams& params) noexcept
{
    ++chordStepIndex;
    const auto& cd = getChordForStep (params.profile, params.mood, chordStepIndex);
    const int r = mod12 (params.rootPc);
    chordRootPc = mod12 (r + cd.rootOff);
    activeChordSize = 5;
    activeChord[0] = chordRootPc;
    for (int i = 0; i < 4; ++i)
        activeChord[static_cast<size_t> (i + 1)] = mod12 (chordRootPc + cd.tones[i]);

    nextChordSec = nowSec + chordDurationForProfile (params.profile, params.drift);
}

bool AmbientGenerativeEngine::violatesHarmonyGuard (int candidateNote, int layer, double nowSec) const noexcept
{
    for (const auto& a : activeNotes) {
        if (! a.active) continue;
        // Avoid exact duplicate MIDI pitch sounding across different layers simultaneously
        if (a.note == candidateNote && a.layer != layer)
            return true;
        // Avoid muddy low-register minor-second rubs below C4 (MIDI 60)
        if ((candidateNote < 60 || a.note < 60) && a.layer != layer && std::abs (a.note - candidateNote) <= 1)
            return true;
        // Limit cross-layer minor-second clashes cleanly
        const int pcDiff = std::abs (mod12 (a.note) - mod12 (candidateNote));
        if (a.layer != layer && (pcDiff == 1 || pcDiff == 11) && (nowSec - lastSemitoneClashSec) < 25.0)
            return true;
    }
    return false;
}

int AmbientGenerativeEngine::pickNoteFromPool (int layer, const int* pool, int poolLen, int preferredPitch,
                                               const GenerativeParams& params, double nowSec) noexcept
{
    const auto reg = params.registers[static_cast<size_t> (layer)];
    const int lo = std::clamp (reg.loNote, 24, 108);
    const int hi = std::clamp (std::max (lo + 5, reg.hiNote), lo + 5, 112);

    int candidates[40];
    int nCand = 0;
    for (int n = lo; n <= hi && nCand < 40; ++n) {
        const int pc = mod12 (n);
        for (int k = 0; k < poolLen; ++k) {
            if (pool[k] == pc) {
                candidates[nCand++] = n;
                break;
            }
        }
    }
    if (nCand == 0)
        return std::clamp (preferredPitch > 0 ? preferredPitch : (lo + hi) / 2, lo, hi);

    if (preferredPitch < 0) {
        for (int tries = 0; tries < 8; ++tries) {
            const int c = candidates[randInt (0, nCand - 1)];
            if (! violatesHarmonyGuard (c, layer, nowSec))
                return c;
        }
        return candidates[randInt (0, nCand - 1)];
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
    if (bestNote < 0) {
        // Fallback to closest candidate so harmonic phrasing never drops out!
        for (int i = 0; i < nCand; ++i) {
            const int dist = std::abs (candidates[i] - preferredPitch);
            if (dist < bestScore) { bestScore = dist; bestNote = candidates[i]; }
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

int AmbientGenerativeEngine::pickChordNote (int layer, int preferredPitch, const GenerativeParams& params, double nowSec) noexcept
{
    return pickNoteFromPool (layer, activeChord.data(), activeChordSize, preferredPitch, params, nowSec);
}

int AmbientGenerativeEngine::pickScaleNote (int layer, int preferredPitch, const GenerativeParams& params, double nowSec) noexcept
{
    return pickNoteFromPool (layer, scalePool.data(), scalePoolSize, preferredPitch, params, nowSec);
}

int AmbientGenerativeEngine::pickBassRoot (int layer, const GenerativeParams& params) const noexcept
{
    const auto reg = params.registers[static_cast<size_t> (layer)];
    const int lo = std::clamp (reg.loNote, 28, 84);
    const int hi = std::clamp (std::max (lo + 7, reg.hiNote), lo + 7, 96);
    for (int n = lo; n <= hi; ++n)
        if (mod12 (n) == chordRootPc)
            return n;
    return lo;
}

void AmbientGenerativeEngine::scheduleNote (int layer, int note, int velocity,
                                            double onTimeSec, double durationSec) noexcept
{
    if (note < 0 || note > 127)
        return;
    const uint8_t ch = static_cast<uint8_t> (std::clamp (layer, 0, 3));
    const uint8_t vel = static_cast<uint8_t> (std::clamp (velocity, 18, 114));
    const double dur = std::clamp (durationSec, 0.35, 36.0);
    const double startT = std::max (clockSec, onTimeSec);

    for (auto& e : pending) {
        if (! e.used) {
            e.used = true;
            e.timeSec = startT;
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
            e.timeSec = startT + dur;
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
// Profile 0: ENO — Phasing Coprime Tape-Loop Ensemble (Airports / Disintegration)
// Actual recognizable repeating melodic/chord loops on pairwise-coprime periods!
//==============================================================================
void AmbientGenerativeEngine::tickEnoLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    // Musical coprime loop lengths so the user ACTUALLY HEARS phasing loops interlocking in real time!
    static constexpr double kCoprimeA[4] = { 10.3,  7.9,  6.7, 13.7 };
    static constexpr double kCoprimeB[4] = { 11.3,  8.9,  7.1, 15.1 };
    const double loopLen = params.usePrimeLoops ? kCoprimeB[layer] : kCoprimeA[layer];

    const double paceScale = std::clamp (1.35 - 0.65 * static_cast<double> (params.maDensity), 0.62, 1.45);
    const bool opening = (layerCycleCount[static_cast<size_t> (layer)] == 0);
    ++layerCycleCount[static_cast<size_t> (layer)];

    if (layer == 0) {
        // L1: Warm root + fifth harmonic bed anchored to the moving chord progression
        const int rootN = pickBassRoot (0, params);
        const double dur = loopLen * paceScale * 0.96;
        scheduleNote (0, rootN, randInt (62, 76), nowSec, dur);
        if (rootN + 7 <= params.registers[0].hiNote)
            scheduleNote (0, rootN + 7, randInt (52, 64), nowSec + 0.06, dur * 0.92);
        layerLastNote[0] = rootN;
        nextLayerSec[0] = nowSec + loopLen * paceScale;
        return;
    }

    if (layer == 1) {
        // L2: Lush phasing 2-to-3 note tape-loop chord swell (choir / strings / keys)
        const auto& m = enoMotifs[1];
        const int base = (params.registers[1].loNote + params.registers[1].hiNote) / 2;
        const int n1 = pickChordNote (1, base - 3 + m.degrees[0] * 2, params, nowSec);
        const int n2 = pickChordNote (1, n1 + 4, params, nowSec);
        const int n3 = pickChordNote (1, n2 + 3, params, nowSec);
        const double dur = std::min (loopLen * paceScale * 0.88, 6.8);
        scheduleNote (1, n1, m.vels[0], nowSec, dur);
        if (n2 != n1) scheduleNote (1, n2, m.vels[1], nowSec + m.offsets[1], dur * 0.95);
        if (n3 != n2 && n3 != n1 && params.maDensity > 0.30f)
            scheduleNote (1, n3, std::max (48, m.vels[1] - 4), nowSec + m.offsets[1] * 1.9, dur * 0.90);
        layerLastNote[1] = n2;
        nextLayerSec[1] = nowSec + loopLen * paceScale;
        return;
    }

    if (layer == 2) {
        // L3: Signature repeating 3-to-4 note Eno/Basinski tape-loop motif that subtly evolves each pass!
        auto& m = enoMotifs[2];
        const int mid = (params.registers[2].loNote + params.registers[2].hiNote) / 2;
        // Slowly mutate 1 note of the loop every 3 passes so it stays alive & hypnotic
        if (! opening && (layerCycleCount[2] % 3) == 0 && rand01() < (0.35 + 0.45 * params.drift)) {
            const int slot = randInt (0, std::max (0, m.count - 1));
            m.degrees[static_cast<size_t> (slot)] = randInt (0, 4);
        }
        const int notesToPlay = std::clamp (params.maDensity < 0.25f ? 2 : m.count, 2, 4);
        for (int k = 0; k < notesToPlay; ++k) {
            const int target = mid - 4 + m.degrees[static_cast<size_t> (k)] * 3;
            const int n = pickChordNote (2, target, params, nowSec + m.offsets[static_cast<size_t> (k)]);
            const double jit = opening ? 0.0 : std::clamp (randGaussian() * 0.025 * (0.4 + params.drift), -0.04, 0.05);
            const int v = std::clamp (m.vels[static_cast<size_t> (k)] + randInt (-4, 5), 52, 86);
            scheduleNote (2, n, v, nowSec + std::max (0.0, m.offsets[static_cast<size_t> (k)] + jit),
                          m.durs[static_cast<size_t> (k)]);
            layerLastNote[2] = n;
        }
        nextLayerSec[2] = nowSec + loopLen * paceScale;
        return;
    }

    // L4: Rare, luminous upper-register halo bell/overtone (ZERO fast arp — 1 sustained chime per 12-16s!)
    if (opening || rand01() < std::clamp (0.68 * (0.45 + 0.65 * static_cast<double> (arcA)), 0.35, 0.90)) {
        const int n = pickChordNote (3, layerLastNote[2] + 12, params, nowSec);
        scheduleNote (3, n, randInt (46, 64), nowSec, randRange (4.5, 7.5));
        layerLastNote[3] = n;
    }
    nextLayerSec[3] = nowSec + loopLen * paceScale;
}

//==============================================================================
// Profile 1: KANKYO — Crisp Japanese Melodic Minimalism (Yoshimura / Sakamoto)
// Sparkling rolled Rhodes/DX chords + playful 4-to-6 note crystalline phrases!
//==============================================================================
void AmbientGenerativeEngine::tickKankyoLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    const double paceScale = std::clamp (1.35 - 0.70 * static_cast<double> (params.maDensity), 0.58, 1.48);
    const bool opening = (layerCycleCount[static_cast<size_t> (layer)] == 0);
    ++layerCycleCount[static_cast<size_t> (layer)];

    if (layer == 0) {
        // L1: Clean articulated bass root + occasional gentle octave/fifth bounce
        const int rootN = pickBassRoot (0, params);
        const double gap = randRange (5.2, 7.8) * paceScale;
        scheduleNote (0, rootN, randInt (64, 78), nowSec, gap * 0.92);
        if (rand01() < 0.55 && rootN + 7 <= params.registers[0].hiNote)
            scheduleNote (0, rootN + 7, randInt (50, 64), nowSec + gap * 0.48, gap * 0.46);
        layerLastNote[0] = rootN;
        nextLayerSec[0] = nowSec + gap;
        return;
    }

    if (layer == 1) {
        // L2: Lush, tactile ROLLED 3-note Rhodes / DX E-Piano / Guitar chord (45-85 ms hand roll!)
        const int base = params.registers[1].loNote + 2;
        const int n1 = pickChordNote (1, base, params, nowSec);
        const int n2 = pickChordNote (1, n1 + 4, params, nowSec);
        const int n3 = pickChordNote (1, n2 + 3, params, nowSec);
        const double dur = randRange (3.8, 6.0) * paceScale;
        const int v = randInt (60, 78);
        const double roll = randRange (0.045, 0.085);
        scheduleNote (1, n1, v, nowSec, dur);
        if (n2 != n1) scheduleNote (1, n2, std::max (50, v - 4), nowSec + roll, dur * 0.96);
        if (n3 != n2 && n3 != n1) scheduleNote (1, n3, std::max (48, v - 7), nowSec + roll * 2.0, dur * 0.92);
        layerLastNote[1] = n2;
        nextLayerSec[1] = nowSec + randRange (4.4, 6.8) * paceScale;
        return;
    }

    if (layer == 2) {
        // L3: Sparkling 4-to-6 note crystalline melodic phrase (Marimba / Guitar / Piano) + crisp Ma breath!
        const int count = std::clamp (static_cast<int> (std::lround (3.0 + 3.0 * params.maDensity)), 3, 6);
        int cur = pickChordNote (2, (params.registers[2].loNote + params.registers[2].hiNote) / 2, params, nowSec);
        int dir = rand01() < 0.55 ? 1 : -1;
        double t = nowSec;
        for (int k = 0; k < count; ++k) {
            const bool last = (k == count - 1);
            const int v = std::clamp (76 - k * 3 + randInt (-5, 7), 56, 88);
            const double hold = last ? randRange (2.4, 4.0) : randRange (0.9, 1.8);
            scheduleNote (2, cur, v, t, hold);
            layerLastNote[2] = cur;
            // Expressive Japanese rhythmic breathing (syncopated 0.35..0.95 s steps)
            const double stepGap = (k % 2 == 0) ? randRange (0.36, 0.68) : randRange (0.55, 1.05);
            t += stepGap * std::clamp (paceScale, 0.72, 1.25);

            const int jump = dir * randInt (2, 4);
            const int nextN = (k == count - 2)
                ? pickChordNote (2, cur + jump, params, t) // Land melodically on a chord tone!
                : pickScaleNote (2, cur + jump, params, t);
            if (nextN >= 0) cur = nextN;
            if (cur >= params.registers[2].hiNote - 2) dir = -1;
            else if (cur <= params.registers[2].loNote + 2) dir = 1;
        }
        // Crisp breathing Ma after phrase (2.2..4.2 s — never dead silence!)
        nextLayerSec[2] = t + randRange (2.0, 3.8) * paceScale;
        return;
    }

    // L4: Delicate high sparkle accent (2-note answering chime every 9-14 s — NEVER a fast arp!)
    if (opening || rand01() < std::clamp (0.72 * (0.5 + 0.5 * static_cast<double> (arcA)), 0.40, 0.92)) {
        const int n1 = pickChordNote (3, layerLastNote[2] + 12, params, nowSec);
        scheduleNote (3, n1, randInt (52, 68), nowSec, randRange (3.2, 5.5));
        if (rand01() < 0.45) {
            const int n2 = pickChordNote (3, n1 + 5, params, nowSec + 0.65);
            if (n2 != n1)
                scheduleNote (3, n2, randInt (44, 58), nowSec + randRange (0.55, 0.95), randRange (3.8, 6.0));
        }
        layerLastNote[3] = n1;
    }
    nextLayerSec[3] = nowSec + randRange (9.5, 14.5) * paceScale;
}

//==============================================================================
// Profile 2: BUDD — Emotional Chord Progressions & Singing Melodies (Budd / Frahm / Rhubarb)
//==============================================================================
void AmbientGenerativeEngine::tickBuddLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    const double paceScale = std::clamp (1.35 - 0.65 * static_cast<double> (params.maDensity), 0.60, 1.45);
    const bool opening = (layerCycleCount[static_cast<size_t> (layer)] == 0);
    ++layerCycleCount[static_cast<size_t> (layer)];

    if (layer == 0) {
        // L1: Deep warm bass root + fifth pedal moving cleanly with the chord progression
        const int rootN = pickBassRoot (0, params);
        const double dur = randRange (7.5, 10.5) * paceScale;
        scheduleNote (0, rootN, randInt (64, 78), nowSec, dur);
        if (rootN + 7 <= params.registers[0].hiNote)
            scheduleNote (0, rootN + 7, randInt (52, 64), nowSec + 0.09, dur * 0.92);
        layerLastNote[0] = rootN;
        nextLayerSec[0] = nowSec + dur * 0.94;
        return;
    }

    if (layer == 1) {
        // L2: Lush 3-note blooming harmony cloud (Choir / Strings / CS-80 / Cassette Synth)
        const int lo = params.registers[1].loNote + 2;
        const int n1 = pickChordNote (1, lo, params, nowSec);
        const int n2 = pickChordNote (1, n1 + 4, params, nowSec);
        const int n3 = pickChordNote (1, n2 + 3, params, nowSec);
        const double dur = randRange (6.5, 9.5) * paceScale;
        const int v = randInt (58, 74);
        scheduleNote (1, n1, v, nowSec, dur);
        if (n2 != n1) scheduleNote (1, n2, std::max (50, v - 3), nowSec + 0.11, dur * 0.96);
        if (n3 != n2 && n3 != n1) scheduleNote (1, n3, std::max (48, v - 6), nowSec + 0.24, dur * 0.92);
        layerLastNote[1] = n2;
        nextLayerSec[1] = nowSec + dur * 0.90;
        return;
    }

    if (layer == 2) {
        // L3: Expressive singing 5-to-7 note human piano/keys melody with real phrasing & cadence!
        if (buddPhraseRemaining <= 0) {
            buddPhraseRemaining = randInt (4, 6);
            buddContourDir = rand01() < 0.55 ? 1 : -1;
            const int mid = (params.registers[2].loNote + params.registers[2].hiNote) / 2;
            buddLastMotifNote = pickChordNote (2, mid + randInt (-3, 4), params, nowSec);
        }

        const bool isCadence = (buddPhraseRemaining == 1);
        const int stepTarget = buddLastMotifNote + buddContourDir * randInt (1, 3);
        const int note = isCadence
            ? pickChordNote (2, stepTarget, params, nowSec)
            : pickScaleNote (2, stepTarget, params, nowSec);

        if (note >= 0) {
            buddLastMotifNote = note;
            if (note >= params.registers[2].hiNote - 2) buddContourDir = -1;
            else if (note <= params.registers[2].loNote + 2) buddContourDir = 1;

            // Expressive phrase arch: swell toward peak then resolve warmly on cadence!
            const int archBoost = (buddPhraseRemaining == 3) ? 8 : (isCadence ? -6 : 2);
            const int vel = std::clamp (68 + archBoost + randInt (-6, 6), 52, 88);
            const double hold = isCadence ? randRange (3.8, 6.2) : randRange (1.6, 3.0);
            const double rubato = opening ? 0.0 : std::clamp (randGaussian() * 0.030 * (0.5 + params.drift), -0.04, 0.06);
            scheduleNote (2, note, vel, nowSec + std::max (0.0, rubato), hold);
            layerLastNote[2] = note;
        }

        --buddPhraseRemaining;
        if (buddPhraseRemaining <= 0)
            nextLayerSec[2] = nowSec + randRange (3.2, 5.8) * paceScale; // Warm emotional breath between phrases
        else
            nextLayerSec[2] = nowSec + randRange (0.65, 1.55) * std::clamp (paceScale, 0.72, 1.25);
        return;
    }

    // L4: Soaring angelic shimmer halo (1 sustained octave/fifth note per chord change — ZERO fast arp!)
    if (opening || rand01() < std::clamp (0.72 * (0.45 + 0.65 * static_cast<double> (arcA)), 0.40, 0.90)) {
        const int target = layerLastNote[2] + (rand01() < 0.65 ? 12 : 7);
        const int n = pickChordNote (3, target, params, nowSec);
        scheduleNote (3, n, randInt (46, 64), nowSec, randRange (5.0, 8.0));
        layerLastNote[3] = n;
    }
    nextLayerSec[3] = nowSec + randRange (10.0, 16.0) * paceScale;
}

//==============================================================================
// Profile 3: RADIGUE — Cinematic Orchestral Swells, CS-80 Brass & Living Field Soundscapes
//==============================================================================
void AmbientGenerativeEngine::tickRadigueLayer (int layer, double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    const double paceScale = std::clamp (1.35 - 0.60 * static_cast<double> (params.maDensity), 0.65, 1.45);
    const bool opening = (layerCycleCount[static_cast<size_t> (layer)] == 0);
    ++layerCycleCount[static_cast<size_t> (layer)];

    if (layer == 0) {
        // L1: Monumental multi-octave root + fifth foundation (Celli / Hurdy-Gurdy / Sub Brass / Jikasei)
        const int rootN = pickBassRoot (0, params);
        const double dur = randRange (11.0, 16.0) * paceScale;
        scheduleNote (0, rootN, randInt (68, 84), nowSec, dur);
        if (rootN + 7 <= params.registers[0].hiNote)
            scheduleNote (0, rootN + 7, randInt (58, 72), nowSec + 0.08, dur * 0.96);
        if (rootN + 12 <= params.registers[0].hiNote)
            scheduleNote (0, rootN + 12, randInt (50, 64), nowSec + 0.18, dur * 0.90);
        layerLastNote[0] = rootN;
        nextLayerSec[0] = nowSec + dur * 0.80; // Lush overlap crossfade!
        return;
    }

    if (layer == 1) {
        // L2: Grand overlapping 3-voice orchestral/brass/choir chord swell
        const int lo = params.registers[1].loNote + 1;
        const int n1 = pickChordNote (1, lo, params, nowSec);
        const int n2 = pickChordNote (1, n1 + 5, params, nowSec);
        const int n3 = pickChordNote (1, n2 + 4, params, nowSec);
        const double dur = randRange (9.5, 14.0) * paceScale;
        const int v = randInt (62, 78);
        scheduleNote (1, n1, v, nowSec, dur);
        if (n2 != n1) scheduleNote (1, n2, std::max (54, v - 3), nowSec + 0.16, dur * 0.95);
        if (n3 != n2 && n3 != n1) scheduleNote (1, n3, std::max (50, v - 6), nowSec + 0.34, dur * 0.90);
        layerLastNote[1] = n2;
        nextLayerSec[1] = nowSec + dur * 0.78;
        return;
    }

    if (layer == 2) {
        // L3: Evocative cinematic 2-to-3 note slow brass / strings / violin call answering the harmony!
        const int mid = (params.registers[2].loNote + params.registers[2].hiNote) / 2;
        const int n1 = pickChordNote (2, mid, params, nowSec);
        const int n2 = pickScaleNote (2, n1 + (rand01() < 0.55 ? 2 : -2), params, nowSec + 1.8);
        const int n3 = pickChordNote (2, n2 + (rand01() < 0.5 ? 3 : -3), params, nowSec + 3.6);
        scheduleNote (2, n1, randInt (60, 76), nowSec, randRange (3.2, 4.8));
        if (n2 != n1)
            scheduleNote (2, n2, randInt (56, 72), nowSec + randRange (1.5, 2.5), randRange (3.0, 4.6));
        if (n3 != n2 && params.maDensity > 0.32f)
            scheduleNote (2, n3, randInt (52, 68), nowSec + randRange (3.2, 4.8), randRange (4.2, 6.5));
        layerLastNote[2] = n3;
        nextLayerSec[2] = nowSec + randRange (7.5, 11.5) * paceScale;
        return;
    }

    // L4: Living organic soundscape / wind / birds / Jikasei texture swell (continuous overlapping presence!)
    if (opening || rand01() < std::clamp (0.82 * (0.5 + 0.5 * static_cast<double> (arcA)), 0.50, 0.96)) {
        const int n = pickChordNote (3, params.registers[3].loNote + 5, params, nowSec);
        const double dur = randRange (10.0, 16.0) * paceScale;
        scheduleNote (3, n, randInt (52, 68), nowSec, dur);
        layerLastNote[3] = n;
        nextLayerSec[3] = nowSec + dur * 0.82;
        return;
    }
    nextLayerSec[3] = nowSec + randRange (10.0, 15.0) * paceScale;
}

void AmbientGenerativeEngine::tickBreathingCCs (double nowSec, float arcA, const GenerativeParams& params) noexcept
{
    if (nowSec < nextCcSec)
        return;
    nextCcSec = nowSec + 0.12; // Smooth ~8 Hz breathing modulation

    // Expressive, audible filter & volume swells (faster & more alive than before!)
    const double driftRate = 0.14 + 0.32 * static_cast<double> (params.drift);
    for (int l = 0; l < 4; ++l) {
        ccPhases[static_cast<size_t> (l)] += 0.12 * driftRate * (1.0 + 0.27 * l);
        const double ph = ccPhases[static_cast<size_t> (l)];
        const double wave1 = 0.5 + 0.5 * std::sin (ph);
        const double wave2 = 0.5 + 0.5 * std::sin (ph * 0.67 + 1.4);

        // Keep CC11 & CC74 bright, present, and breathing (never choking instruments into muffled mud!)
        const int cc11 = std::clamp (static_cast<int> (std::lround (86.0 + 34.0 * (0.55 * wave1 + 0.45 * arcA))), 64, 124);
        const int cc74 = std::clamp (static_cast<int> (std::lround (76.0 + 44.0 * wave2 * (0.65 + 0.35 * arcA))), 54, 124);
        scheduleCC (l, 11, cc11, nowSec);
        scheduleCC (l, 74, cc74, nowSec);

        // Subtle organic pitch drift on Radigue / high Tape Age
        if (params.profile == AmbientProfile::Radigue || params.tapeAge > 0.32f) {
            const double cents = (params.profile == AmbientProfile::Radigue)
                ? (5.0 + 7.0 * params.drift) * std::sin (ph * 0.42 + l * 1.1)
                : (4.5 * params.tapeAge) * std::sin (ph * 0.85 + l * 0.8);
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

    // Audibly alive orbit period: 16 s .. 90 s controlled by Drift macro (Drift=1 -> 16s, Drift=0 -> 90s)
    const double periodSec = 90.0 * std::pow (16.0 / 90.0, std::clamp (static_cast<double> (params.drift), 0.0, 1.0));
    orbitPhase += dtSec / std::max (8.0, periodSec);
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
            const float sigma = 0.030f + 0.075f * params.drift;
            const float dtF = static_cast<float> (dtSec);
            drunkVx += (0.5f - drunkX) * 0.14f * dtF + static_cast<float> (randGaussian()) * sigma * std::sqrt (dtF);
            drunkVy += (0.5f - drunkY) * 0.14f * dtF + static_cast<float> (randGaussian()) * sigma * std::sqrt (dtF);
            drunkVx *= std::exp (-0.75f * dtF);
            drunkVy *= std::exp (-0.75f * dtF);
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
        const std::time_t now = std::time (nullptr);
        std::tm localTm {};
        localtime_r (&now, &localTm);
        const float hr = static_cast<float> (localTm.tm_hour) + static_cast<float> (localTm.tm_min) / 60.0f;
        float a = 0.72f;
        if (hr >= 4.0f && hr < 7.0f)       a = 0.48f + 0.18f * ((hr - 4.0f) / 3.0f);
        else if (hr >= 7.0f && hr < 13.0f) a = 0.66f + 0.30f * ((hr - 7.0f) / 6.0f);
        else if (hr >= 13.0f && hr < 17.0f) a = 0.96f;
        else if (hr >= 17.0f && hr < 21.0f) a = 0.96f - 0.24f * ((hr - 17.0f) / 4.0f);
        else {
            const float nightHr = (hr >= 21.0f) ? (hr - 21.0f) : (hr + 3.0f);
            a = 0.72f - 0.24f * std::clamp (nightHr / 7.0f, 0.0f, 1.0f);
        }
        outStage = (a < 0.60f) ? ArcStage::Intro : (a > 0.84f ? ArcStage::Bloom : ArcStage::Drift);
        outLayerGates = {{ 1.0f, 0.90f, 0.94f, 0.82f }};
        return a;
    }

    if (mode == ArcMode::Endless) {
        const float tide = 0.84f + 0.14f * std::sin (static_cast<float> (arcP * kTwoPi));
        outStage = (tide > 0.88f) ? ArcStage::Bloom : ArcStage::Drift;
        outLayerGates = {{ 1.0f, 1.0f, 1.0f, 1.0f }};
        return tide;
    }

    // Auto Arc / Manual Scrub: NEVER mute layers to 0 on startup!
    // Intro opens immediately alive & rich (0.78..0.95), blooms to 1.0, drifts organically, and gently resolves in Decay.
    const float p = std::clamp (static_cast<float> (arcP), 0.0f, 1.0f);

    const float inL1 = 0.88f + 0.12f * smoothStep (0.00f, 0.12f, p);
    const float inL2 = 0.84f + 0.16f * smoothStep (0.00f, 0.14f, p);
    const float inL3 = 0.92f + 0.08f * smoothStep (0.00f, 0.15f, p);
    const float inL4 = 0.74f + 0.26f * smoothStep (0.02f, 0.15f, p);

    const float outL3 = 1.0f - 0.55f * smoothStep (0.82f, 0.96f, p);
    const float outL4 = 1.0f - 0.65f * smoothStep (0.84f, 0.96f, p);
    const float outL2 = 1.0f - 0.45f * smoothStep (0.88f, 0.98f, p);
    const float outL1 = 1.0f - 0.35f * smoothStep (0.92f, 1.00f, p);

    outLayerGates = {{ inL1 * outL1, inL2 * outL2, inL3 * outL3, inL4 * outL4 }};

    if (p < 0.15f) {
        outStage = ArcStage::Intro;
        return 0.72f + 0.18f * (p / 0.15f);
    }
    if (p < 0.45f) {
        outStage = ArcStage::Bloom;
        const float u = (p - 0.15f) / 0.30f;
        return 0.90f + 0.10f * smoothStep (0.0f, 1.0f, u);
    }
    if (p < 0.80f) {
        outStage = ArcStage::Drift;
        const float u = (p - 0.45f) / 0.35f;
        return 0.88f + 0.10f * std::sin (u * static_cast<float> (kTwoPi) * 1.5f);
    }
    outStage = ArcStage::Decay;
    const float u = (p - 0.80f) / 0.20f;
    outTapeAgeBonus = 0.22f * u;
    return 0.45f + 0.43f * std::exp (-2.4f * u);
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
        rebuildHarmony (params);
        nextChordSec = clockSec + chordDurationForProfile (params.profile, params.drift);
    }

    uint16_t mask = 0;
    for (int i = 0; i < activeChordSize; ++i)
        mask |= static_cast<uint16_t> (1u << mod12 (activeChord[static_cast<size_t> (i)]));
    telemetry.pitchPoolMask.store (mask, std::memory_order_relaxed);

    // 1. Advance Piece Arc & 2D Spatial Orbit
    const double arcDurSec = std::clamp (static_cast<double> (params.arcMinutes), 1.0, 60.0) * 60.0;
    if (running) {
        arcElapsedSec += blockDurSec;
        if (arcElapsedSec >= arcDurSec)
            arcElapsedSec = std::fmod (arcElapsedSec, arcDurSec);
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

    const std::array<float, 4> w {{
        (1.0f - ox) * (1.0f - oy),
        ox * (1.0f - oy),
        (1.0f - ox) * oy,
        ox * oy
    }};
    const float od = std::clamp (params.orbitDepth, 0.0f, 1.0f);
    for (size_t i = 0; i < 4; ++i) {
        const float cornerGain = std::clamp (0.38f + std::sqrt (std::max (0.0f, w[i])) * 1.15f, 0.38f, 1.18f);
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

    // 2. Advance the living harmonic chord progression!
    if (blockEnd >= nextChordSec)
        advanceChordProgression (blockEnd, params);

    // 3. Expire finished active notes cleanly
    for (auto& a : activeNotes) {
        if (a.active && a.offTimeSec <= blockStart)
            a.active = false;
    }

    // 4. Tick each of the 4 layers
    for (int l = 0; l < 4; ++l) {
        if (! params.layerEnabled[static_cast<size_t> (l)])
            continue;
        if (blockEnd >= nextLayerSec[static_cast<size_t> (l)]) {
            const double triggerT = std::max (blockStart, nextLayerSec[static_cast<size_t> (l)]);
            switch (params.profile) {
                case AmbientProfile::Eno:     tickEnoLayer     (l, triggerT, arcA, params); break;
                case AmbientProfile::Kankyo:  tickKankyoLayer  (l, triggerT, arcA, params); break;
                case AmbientProfile::Budd:    tickBuddLayer    (l, triggerT, arcA, params); break;
                case AmbientProfile::Radigue: tickRadigueLayer (l, triggerT, arcA, params); break;
            }
        }
    }

    tickBreathingCCs (blockStart, arcA, params);

    // 5. Flush all scheduled events falling within [blockStart, blockEnd)
    for (auto& e : pending) {
        if (! e.used || e.timeSec >= blockEnd)
            continue;

        const int sampleOffset = std::clamp (static_cast<int> (std::lround ((e.timeSec - blockStart) * sr)),
                                             0, std::max (0, numSamples - 1));
        const uint8_t bytes[3] { e.status, e.d1, e.d2 };
        const juce::MidiMessage msg (bytes, 3);
        const int l = std::clamp (e.layer, 0, 3);
        outPartMidi[static_cast<size_t> (l)].addEvent (msg, sampleOffset);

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
                    a.offTimeSec = e.timeSec + 6.0;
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
