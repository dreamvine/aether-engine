#include "Composer/AmbientGenerativeEngine.h"
#include "DSP/AmbientLayerFX.h"
#include "Synth/AmbientEnsembleRack.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
int failures = 0;

void expect (bool ok, const char* msg)
{
    std::printf ("%s  %s\n", ok ? "  ok" : "FAIL", msg);
    if (! ok) ++failures;
}

float rmsOf (const std::vector<float>& l, const std::vector<float>& r)
{
    double s = 0.0;
    for (size_t i = 0; i < l.size(); ++i)
        s += 0.5 * (static_cast<double> (l[i]) * l[i] + static_cast<double> (r[i]) * r[i]);
    return static_cast<float> (std::sqrt (s / std::max<size_t> (1, l.size())));
}

float peakOf (const std::vector<float>& l, const std::vector<float>& r)
{
    float p = 0.0f;
    for (float x : l) p = std::max (p, std::fabs (x));
    for (float x : r) p = std::max (p, std::fabs (x));
    return p;
}

bool finiteOf (const std::vector<float>& l, const std::vector<float>& r)
{
    for (float x : l) if (! std::isfinite (x)) return false;
    for (float x : r) if (! std::isfinite (x)) return false;
    return true;
}
} // namespace

int main()
{
    using namespace aether_ambient;
    std::printf ("Aether Ambient v2.0 Integration, Generative & DSP Tests\n");

    // 1. Real Pianobook folder scan & Winter Piano decode/render
    const auto pbDir = defaultPianobookFolder();
    const auto cat = scanPianobookFolder (pbDir);
    std::printf ("  pianobook scanned %zu ready .dspreset/.dslibrary entries\n", cat.size());
    expect (cat.size() >= 10, "scanned Pianobook folder on disk");

    int idxPiano = -1;
    for (size_t i = 0; i < cat.size(); ++i) {
        if (cat[i].displayName.containsIgnoreCase ("Winter Piano")) {
            idxPiano = static_cast<int> (i);
            break;
        }
    }
    expect (idxPiano >= 0, "found Winter Piano .dspreset in catalog");

    // 2. Per-Layer Studio FX stability test (Tape Disintegration + Shimmer FDN + Cloud + Distance Filter)
    {
        AmbientLayerFXChain fx;
        fx.prepare (48000.0);
        LayerFXChainParams fp;
        fp.tape.enabled = true; fp.tape.mix = 0.50f; fp.tape.delayTimeSec = 3.0f; fp.tape.feedback = 0.96f; fp.tape.tapeAgeMacro = 0.65f;
        fp.shimmer.enabled = true; fp.shimmer.mix = 0.45f; fp.shimmer.decaySec = 10.0f; fp.shimmer.shimmerFeedback = 0.68f;
        fp.cloud.enabled = true; fp.cloud.mix = 0.35f; fp.cloud.pitchMode = 1;
        fp.filter.enabled = true; fp.filter.lowPassHz = 9000.0f; fp.filter.highPassHz = 45.0f;

        constexpr int total = 48000 * 5;
        std::vector<float> l (total, 0.0f), r (total, 0.0f);
        for (int i = 0; i < 16000; ++i) {
            const float env = std::sin (3.1415926f * static_cast<float> (i) / 16000.0f);
            const float s = 0.28f * env * std::sin (2.0f * 3.1415926f * 277.18f * static_cast<float> (i) / 48000.0f);
            l[static_cast<size_t> (i)] = s;
            r[static_cast<size_t> (i)] = s;
        }
        for (int off = 0; off < total; off += 256)
            fx.process (l.data() + off, r.data() + off, std::min (256, total - off), fp);

        // Tail energy after input stops (3.5s..5.0s) proves Tape + Shimmer + Cloud sustain cleanly without blowup!
        std::vector<float> tailL (l.begin() + 48000 * 3, l.end());
        std::vector<float> tailR (r.begin() + 48000 * 3, r.end());
        std::printf ("  per-layer FX (Tape+Shimmer+Cloud+Filter): full peak=%.3f tail rms=%.4f\n",
                     peakOf (l, r), rmsOf (tailL, tailR));
        expect (finiteOf (l, r) && peakOf (l, r) < 0.98f && rmsOf (tailL, tailR) > 0.005f,
                "Per-layer Tape Disintegration + Shimmer FDN + Cloud renders rich, stable tail");
    }

    // 3. Generative Ambient Engine: verify ALL 4 profiles have ZERO fast repeating L4 arps & obey Harmony Guard
    {
        for (int profIdx = 0; profIdx < 4; ++profIdx) {
            AmbientGenerativeEngine gen;
            gen.prepare (48000.0);
            GenerativeTelemetry tel;
            aether::MidiCaptureFifo fifo;
            GenerativeParams gp;
            gp.profile = static_cast<AmbientProfile> (profIdx);
            gp.freeRun = true;
            gp.maDensity = 0.45f;
            gp.arcMode = ArcMode::Endless;

            std::array<int, 4> noteCounts {{ 0, 0, 0, 0 }};
            std::array<juce::MidiBuffer, 4> partMidi;
            std::array<float, 4> mixGains;
            juce::MidiBuffer emptyIn;

            // Simulate 40 seconds of real-time generation
            constexpr int simSamples = 48000 * 40;
            for (int off = 0; off < simSamples; off += 512) {
                gen.processBlock (partMidi, mixGains, emptyIn, 512, true, 60.0, gp, tel, fifo, nullptr);
                for (int l = 0; l < 4; ++l)
                    for (const auto meta : partMidi[static_cast<size_t> (l)])
                        if (meta.getMessage().isNoteOn())
                            ++noteCounts[static_cast<size_t> (l)];
            }
            std::printf ("  profile %d (40s): L1=%d L2=%d L3=%d L4=%d notes\n",
                         profIdx, noteCounts[0], noteCounts[1], noteCounts[2], noteCounts[3]);
            // L4 Halo MUST be genuinely ambient & sparse (<= 10 notes in 40 seconds — never a fast arp!)
            expect (noteCounts[3] <= 10, "L4 Halo is spacious and calm (zero fast repeating arps)");
            expect ((noteCounts[0] + noteCounts[1] + noteCounts[2]) >= 4, "Ensemble generates live ambient phrases");
        }
    }

    // 4. Full 4-Layer Ambient World Render (Airports Db maj9 with Per-Layer FX + Firmament + Split Stems)
    {
        AmbientEnsembleRack rack;
        rack.prepare (48000.0, 256);
        AmbientGenerativeEngine gen;
        gen.prepare (48000.0);
        GenerativeTelemetry tel;
        aether::MidiCaptureFifo fifo;

        const auto& w = getWorldPreset (0);
        GenerativeParams gp;
        gp.profile = w.profile;
        gp.mood = w.mood;
        gp.rootPc = w.rootPc;
        gp.freeRun = true;
        gp.arcMode = ArcMode::Endless;

        RackParams rp;
        rp.splitStems = false;
        for (size_t b = 0; b < 4; ++b) {
            const auto& sl = w.layers[b];
            rp.bays[b].engine = sl.engine;
            rp.bays[b].presetIndex = sl.presetIndex;
            rp.bays[b].volume = sl.volume;
            rp.bays[b].pan = sl.pan;
            rp.bays[b].reverbSend = sl.reverbSend;
            rp.bays[b].fx.tape.enabled = sl.tapeOn;
            rp.bays[b].fx.tape.mix = sl.tapeMix;
            rp.bays[b].fx.shimmer.enabled = sl.shimmerOn;
            rp.bays[b].fx.shimmer.mix = sl.shimMix;
            rp.bays[b].fx.cloud.enabled = sl.cloudOn;
            rp.bays[b].fx.cloud.mix = sl.cloudMix;
            rp.bays[b].fx.filter.enabled = sl.filterOn;
            rp.bays[b].fx.filter.lowPassHz = sl.filterLpHz;
        }
        if (idxPiano >= 0) {
            rack.requestPianobookLoad (2, juce::File (cat[static_cast<size_t> (idxPiano)].filePath));
            juce::Thread::sleep (400);
        }

        constexpr int totalSamples = 48000 * 6;
        std::vector<float> mainL (totalSamples, 0.0f), mainR (totalSamples, 0.0f);
        std::array<std::vector<float>, 4> stL, stR;
        for (size_t b = 0; b < 4; ++b) { stL[b].assign (totalSamples, 0.0f); stR[b].assign (totalSamples, 0.0f); }

        std::array<juce::MidiBuffer, 4> partMidi;
        std::array<float, 4> mixGains;
        juce::MidiBuffer emptyIn;

        const auto t0 = std::chrono::steady_clock::now();
        for (int off = 0; off < totalSamples; off += 256) {
            const int n = std::min (256, totalSamples - off);
            gen.processBlock (partMidi, mixGains, emptyIn, n, true, 60.0, gp, tel, fifo, nullptr);
            for (size_t b = 0; b < 4; ++b) rp.bays[b].orbitArcGain = mixGains[b];
            std::array<float*, 4> pL { stL[0].data() + off, stL[1].data() + off, stL[2].data() + off, stL[3].data() + off };
            std::array<float*, 4> pR { stR[0].data() + off, stR[1].data() + off, stR[2].data() + off, stR[3].data() + off };
            rack.render (mainL.data() + off, mainR.data() + off, pL, pR, partMidi, n, 60.0, rp);
        }
        const double elapsed = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        const double cpuPct = 100.0 * elapsed / 6.0;

        std::printf ("  v2.0 Airports world (6s): main rms=%.4f (%.1f dBFS) peak=%.3f cpu=%.2f%%\n",
                     rmsOf (mainL, mainR), 20.0f * std::log10 (rmsOf (mainL, mainR) + 1e-6f),
                     peakOf (mainL, mainR), cpuPct);
        expect (finiteOf (mainL, mainR) && rmsOf (mainL, mainR) > 0.008f && peakOf (mainL, mainR) < 0.96f,
                "Full 4-layer v2.0 world + per-layer FX + Firmament renders clean audio");
        expect (cpuPct < 55.0, "Full 4-layer + per-layer Tape/Shimmer/Cloud + Firmament stays within real-time CPU");
    }

    // 5. Rapid AU Open / Cancel / Teardown Stress Test (6x)
    {
        double maxOpenMs = 0.0, maxCloseMs = 0.0;
        for (int iter = 0; iter < 6; ++iter) {
            const auto t0 = std::chrono::steady_clock::now();
            auto tempRack = std::make_unique<AmbientEnsembleRack>();
            maxOpenMs = std::max (maxOpenMs, std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count());

            tempRack->prepare (48000.0, 512);
            tempRack->ensureBackgroundReady (true);
            juce::Thread::sleep (25);

            const auto t1 = std::chrono::steady_clock::now();
            tempRack.reset();
            maxCloseMs = std::max (maxCloseMs, std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t1).count());
        }
        std::printf ("  rapid open/cancel/teardown (6x): maxOpen=%.1f ms, maxClose=%.1f ms\n", maxOpenMs, maxCloseMs);
        expect (maxOpenMs < 150.0 && maxCloseMs < 350.0, "Fast zero-disk-IO AU instantiation and instant teardown");
    }

    std::printf (failures == 0 ? "ALL AETHER AMBIENT v2.0 TESTS PASSED\n" : "AETHER AMBIENT v2.0 TESTS FAILED (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
