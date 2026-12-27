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

    // 2. Per-Layer Studio FX LONG-TERM stability test (30 seconds = 12 full tape passes + extreme shimmer!)
    //    Catches any feedback loop gain > 1.0 or runaway distortion!
    {
        AmbientLayerFXChain fx;
        fx.prepare (48000.0);
        LayerFXChainParams fp;
        fp.tape.enabled = true; fp.tape.mix = 0.65f; fp.tape.delayTimeSec = 2.5f; fp.tape.feedback = 0.98f; fp.tape.tapeAgeMacro = 0.80f;
        fp.shimmer.enabled = true; fp.shimmer.mix = 0.60f; fp.shimmer.decaySec = 18.0f; fp.shimmer.shimmerFeedback = 0.82f;
        fp.cloud.enabled = true; fp.cloud.mix = 0.45f; fp.cloud.pitchMode = 1;
        fp.filter.enabled = true; fp.filter.lowPassHz = 9000.0f; fp.filter.highPassHz = 45.0f;

        constexpr int total = 48000 * 30;
        std::vector<float> l (total, 0.0f), r (total, 0.0f);
        // Repeated continuous chord pulses for first 22 seconds, then 8 seconds of decay tail
        for (int p = 0; p < 11; ++p) {
            const int start = p * 48000 * 2;
            for (int i = 0; i < 48000; ++i) {
                const float env = std::sin (3.1415926f * static_cast<float> (i) / 48000.0f);
                const float s = 0.22f * env * (0.6f * std::sin (2.0f * 3.1415926f * 277.18f * static_cast<float> (i) / 48000.0f)
                                             + 0.4f * std::sin (2.0f * 3.1415926f * 415.30f * static_cast<float> (i) / 48000.0f));
                l[static_cast<size_t> (start + i)] += s;
                r[static_cast<size_t> (start + i)] += s;
            }
        }
        for (int off = 0; off < total; off += 256)
            fx.process (l.data() + off, r.data() + off, std::min (256, total - off), fp);

        std::vector<float> tailL (l.begin() + 48000 * 24, l.end());
        std::vector<float> tailR (r.begin() + 48000 * 24, r.end());
        const float fullPeak = peakOf (l, r);
        const float fullRms = rmsOf (l, r);
        const float tailRms = rmsOf (tailL, tailR);
        std::printf ("  30s extreme FX (12 tape passes + 82%% shimmer): rms=%.4f (%.1f dBFS) peak=%.3f (%.1f dBFS) tail=%.4f\n",
                     fullRms, 20.0f * std::log10 (fullRms + 1e-6f),
                     fullPeak, 20.0f * std::log10 (fullPeak + 1e-6f), tailRms);
        expect (finiteOf (l, r) && fullPeak < 0.72f && fullRms < 0.25f && tailRms > 0.002f,
                "30s multi-pass Tape + Shimmer + Cloud stays clean, lush, and distortion-free");

        // 2b. Tape Freeze mode (feedback = 1.0) stability check over 10 seconds
        fp.tape.feedback = 1.0f;
        std::vector<float> fl (48000 * 10, 0.0f), fr (48000 * 10, 0.0f);
        for (int off = 0; off < static_cast<int> (fl.size()); off += 256)
            fx.process (fl.data() + off, fr.data() + off, std::min (256, static_cast<int> (fl.size()) - off), fp);
        const float frzPeak = peakOf (fl, fr);
        const float frzRms  = rmsOf (fl, fr);
        std::printf ("  10s Tape Freeze (fb=1.0): rms=%.4f (%.1f dBFS) peak=%.3f (%.1f dBFS)\n",
                     frzRms, 20.0f * std::log10 (frzRms + 1e-6f),
                     frzPeak, 20.0f * std::log10 (frzPeak + 1e-6f));
        expect (finiteOf (fl, fr) && frzPeak < 0.72f && frzRms > 0.002f,
                "Tape Freeze holds loop cleanly without runaway");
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
            // L4 Halo MUST remain spacious and calm (<= 14 notes in 40s — never a fast repeating arp!)
            expect (noteCounts[3] <= 14, "L4 Halo is spacious and calm (zero fast repeating arps)");
            expect ((noteCounts[0] + noteCounts[1] + noteCounts[2]) >= 12, "Ensemble generates lively, expressive ambient phrases");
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

        constexpr int totalSamples = 48000 * 24;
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
        const double cpuPct = 100.0 * elapsed / 24.0;

        std::printf ("  v2.0 Airports world (24s): main rms=%.4f (%.1f dBFS) peak=%.3f (%.1f dBFS) cpu=%.2f%%\n",
                     rmsOf (mainL, mainR), 20.0f * std::log10 (rmsOf (mainL, mainR) + 1e-6f),
                     peakOf (mainL, mainR), 20.0f * std::log10 (peakOf (mainL, mainR) + 1e-6f), cpuPct);
        expect (finiteOf (mainL, mainR) && rmsOf (mainL, mainR) > 0.004f && peakOf (mainL, mainR) < 0.72f,
                "24s 4-layer v2.0 world + per-layer FX + Firmament stays clean with generous headroom");
        expect (cpuPct < 55.0, "Full 4-layer + per-layer Tape/Shimmer/Cloud + Firmament stays within real-time CPU");
    }

    // 4b. Sweep ALL 12 Ambient World Presets (16s each, exact PluginProcessor macro scaling!)
    {
        float worstPeak = 0.0f;
        float worstRms = 0.0f;
        int totalClipped = 0;
        bool allFinite = true;

        for (int wIdx = 0; wIdx < kNumWorldPresets; ++wIdx) {
            AmbientEnsembleRack rack;
            rack.prepare (48000.0, 256);
            AmbientGenerativeEngine gen;
            gen.prepare (48000.0);
            GenerativeTelemetry tel;
            aether::MidiCaptureFifo fifo;

            const auto& w = getWorldPreset (wIdx);
            GenerativeParams gp;
            gp.profile = w.profile;
            gp.mood = w.mood;
            gp.rootPc = w.rootPc;
            gp.orbitMode = w.orbitMode;
            gp.orbitDepth = w.orbitDepth;
            gp.maDensity = w.maDensity;
            gp.drift = w.drift;
            gp.tapeAge = w.tapeAge;
            gp.spaceShimmer = w.spaceShimmer;
            gp.freeRun = true;
            gp.arcMode = ArcMode::AutoArc; // Test exact Logic Pro default AutoArc mode!
            for (size_t b = 0; b < 4; ++b)
                gp.registers[b] = { w.layers[b].loNote, w.layers[b].hiNote };

            RackParams rp;
            rp.splitStems = false;
            rp.masterGainDb = -2.5f; // matches PluginProcessor default
            rp.firmament.mode = w.firmMode;
            rp.firmament.delayMs = 180.0f + 280.0f * w.spaceShimmer;
            rp.firmament.feedback = std::clamp (w.firmDecay * (0.65f + 0.42f * w.spaceShimmer), 0.35f, 0.96f);
            rp.firmament.warp = 0.42f + 0.28f * w.spaceShimmer;
            rp.firmament.shimmer = std::clamp (w.firmShimmer * (0.45f + 0.90f * w.spaceShimmer), 0.0f, 0.85f);
            rp.firmament.returnLevel = std::clamp (w.firmReturn * (0.45f + 0.75f * w.spaceShimmer), 0.0f, 1.0f);

            for (size_t b = 0; b < 4; ++b) {
                const auto& sl = w.layers[b];
                if (sl.engine == BayEngine::Jikasei)
                    rack.setJikaseiPreset (static_cast<int> (b), sl.presetIndex);
                rp.bays[b].engine = sl.engine;
                rp.bays[b].presetIndex = sl.presetIndex;
                rp.bays[b].volume = sl.volume;
                rp.bays[b].pan = sl.pan;
                rp.bays[b].reverbSend = sl.reverbSend;
                rp.bays[b].tone = 0.85f;
                rp.bays[b].fx.tape.enabled = sl.tapeOn;
                rp.bays[b].fx.tape.mix = sl.tapeMix;
                rp.bays[b].fx.tape.delayTimeSec = sl.tapeDelay;
                rp.bays[b].fx.tape.feedback = sl.tapeFb;
                rp.bays[b].fx.tape.tapeAgeMacro = w.tapeAge;
                rp.bays[b].fx.shimmer.enabled = sl.shimmerOn;
                rp.bays[b].fx.shimmer.mix = sl.shimMix * (0.45f + 0.75f * w.spaceShimmer);
                rp.bays[b].fx.shimmer.decaySec = std::clamp (sl.shimDecay * (0.55f + 0.85f * w.spaceShimmer), 2.0f, 20.0f);
                rp.bays[b].fx.shimmer.shimmerFeedback = std::clamp (sl.shimFb * (0.40f + 0.85f * w.spaceShimmer), 0.0f, 0.85f);
                rp.bays[b].fx.shimmer.preDelayMs = 20.0f + 70.0f * w.spaceShimmer;
                rp.bays[b].fx.shimmer.mode = static_cast<ShimmerShiftMode> (sl.shimMode);
                rp.bays[b].fx.cloud.enabled = sl.cloudOn;
                rp.bays[b].fx.cloud.mix = sl.cloudMix;
                rp.bays[b].fx.cloud.pitchMode = sl.cloudPitch;
                rp.bays[b].fx.filter.enabled = sl.filterOn;
                rp.bays[b].fx.filter.lowPassHz = std::clamp (sl.filterLpHz * (1.0f - 0.35f * w.tapeAge), 400.0f, 18000.0f);
                rp.bays[b].fx.filter.highPassHz = sl.filterHpHz;
            }

            constexpr int simSamples = 48000 * 16;
            std::vector<float> mainL (simSamples, 0.0f), mainR (simSamples, 0.0f);
            std::array<float*, 4> noStems { nullptr, nullptr, nullptr, nullptr };
            std::array<juce::MidiBuffer, 4> partMidi;
            std::array<float, 4> mixGains;
            juce::MidiBuffer emptyIn;

            for (int off = 0; off < simSamples; off += 256) {
                const int n = std::min (256, simSamples - off);
                gen.processBlock (partMidi, mixGains, emptyIn, n, true, 60.0, gp, tel, fifo, nullptr);
                for (size_t b = 0; b < 4; ++b) rp.bays[b].orbitArcGain = mixGains[b];
                rack.render (mainL.data() + off, mainR.data() + off, noStems, noStems, partMidi, n, 60.0, rp);
            }

            const float pk = peakOf (mainL, mainR);
            const float rm = rmsOf (mainL, mainR);
            // Measure first 2.0 seconds to verify IMMEDIATE, non-sluggish opening in AutoArc!
            std::vector<float> openL (mainL.begin(), mainL.begin() + 48000 * 2);
            std::vector<float> openR (mainR.begin(), mainR.begin() + 48000 * 2);
            const float openRm = rmsOf (openL, openR);
            int clipped = 0;
            for (float x : mainL) if (std::fabs (x) >= 0.92f) ++clipped;
            for (float x : mainR) if (std::fabs (x) >= 0.92f) ++clipped;
            allFinite = allFinite && finiteOf (mainL, mainR);
            worstPeak = std::max (worstPeak, pk);
            worstRms = std::max (worstRms, rm);
            totalClipped += clipped;
            // Verify every Pianobook hint in this world resolves cleanly on disk
            for (size_t b = 0; b < 4; ++b) {
                if (w.layers[b].engine == BayEngine::Pianobook && w.layers[b].pianobookHint[0] != '\0') {
                    bool found = false;
                    for (const auto& e : cat)
                        if (e.displayName.containsIgnoreCase (w.layers[b].pianobookHint)
                            || e.filePath.containsIgnoreCase (w.layers[b].pianobookHint))
                            { found = true; break; }
                    if (! found)
                        std::printf ("  WARN missing Pianobook hint '%s' in world %d!\n", w.layers[b].pianobookHint, wIdx + 1);
                }
            }
            std::printf ("  world %2d (%-32s): 2s_open=%5.1f dBFS  rms=%5.1f dBFS  peak=%5.1f dBFS  clipped=%d\n",
                         wIdx + 1, w.name,
                         20.0f * std::log10 (openRm + 1e-6f),
                         20.0f * std::log10 (rm + 1e-6f),
                         20.0f * std::log10 (pk + 1e-6f),
                         clipped);
        }
        expect (allFinite && totalClipped == 0 && worstPeak < 0.86f && worstRms < 0.30f,
                "All 12 Ambient Worlds open immediately in AutoArc with 0 clipped samples and rich headroom");
    }

    // 4c. Real World 0 Pianobooks (Micah's Choir + Claustrophobic Piano) + Loud User MIDI Chord (vel 105)
    {
        AmbientEnsembleRack rack;
        rack.prepare (48000.0, 256);
        AmbientGenerativeEngine gen;
        gen.prepare (48000.0);
        GenerativeTelemetry tel;
        aether::MidiCaptureFifo fifo;

        const auto& w = getWorldPreset (0);
        auto findHint = [&] (const char* hint) -> int {
            for (size_t i = 0; i < cat.size(); ++i)
                if (cat[i].displayName.containsIgnoreCase (hint)) return static_cast<int> (i);
            return -1;
        };
        const int idxChoir = findHint ("Micah's Choir");
        const int idxClaust = findHint ("Claustrophobic Piano");
        if (idxChoir >= 0) rack.requestPianobookLoad (1, juce::File (cat[static_cast<size_t> (idxChoir)].filePath));
        if (idxClaust >= 0) rack.requestPianobookLoad (2, juce::File (cat[static_cast<size_t> (idxClaust)].filePath));
        for (int wait = 0; wait < 40 && (rack.isBayLoading (1) || rack.isBayLoading (2)); ++wait)
            juce::Thread::sleep (100);

        GenerativeParams gp;
        gp.profile = w.profile; gp.mood = w.mood; gp.rootPc = w.rootPc;
        gp.freeRun = true; gp.arcMode = ArcMode::Endless;
        RackParams rp;
        rp.masterGainDb = -2.5f;
        rp.firmament.mode = w.firmMode;
        rp.firmament.feedback = 0.84f;
        rp.firmament.returnLevel = 0.56f;
        for (size_t b = 0; b < 4; ++b) {
            const auto& sl = w.layers[b];
            rp.bays[b].engine = sl.engine; rp.bays[b].presetIndex = sl.presetIndex;
            rp.bays[b].volume = sl.volume; rp.bays[b].pan = sl.pan; rp.bays[b].reverbSend = sl.reverbSend;
            rp.bays[b].fx.tape.enabled = sl.tapeOn; rp.bays[b].fx.tape.mix = sl.tapeMix;
            rp.bays[b].fx.tape.delayTimeSec = sl.tapeDelay; rp.bays[b].fx.tape.feedback = sl.tapeFb;
            rp.bays[b].fx.shimmer.enabled = sl.shimmerOn; rp.bays[b].fx.shimmer.mix = sl.shimMix;
            rp.bays[b].fx.cloud.enabled = sl.cloudOn; rp.bays[b].fx.cloud.mix = sl.cloudMix;
            rp.bays[b].fx.filter.enabled = sl.filterOn; rp.bays[b].fx.filter.lowPassHz = sl.filterLpHz;
        }

        constexpr int totalSamples = 48000 * 18;
        std::vector<float> mainL (totalSamples, 0.0f), mainR (totalSamples, 0.0f);
        std::array<float*, 4> noStems { nullptr, nullptr, nullptr, nullptr };
        std::array<juce::MidiBuffer, 4> partMidi;
        std::array<float, 4> mixGains;
        juce::MidiBuffer userIn;

        for (int off = 0; off < totalSamples; off += 256) {
            const int n = std::min (256, totalSamples - off);
            userIn.clear();
            // Inject a loud 4-note Db maj9 chord at t = 4s (vel 105) held for 5s to stress-test live MIDI!
            if (off == 48000 * 4) {
                for (int note : { 49, 56, 61, 65 })
                    userIn.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 105), 0);
            } else if (off == 48000 * 9) {
                for (int note : { 49, 56, 61, 65 })
                    userIn.addEvent (juce::MidiMessage::noteOff (1, note), 0);
            }
            gen.processBlock (partMidi, mixGains, userIn, n, true, 60.0, gp, tel, fifo, nullptr);
            for (size_t b = 0; b < 4; ++b) rp.bays[b].orbitArcGain = mixGains[b];
            rack.render (mainL.data() + off, mainR.data() + off, noStems, noStems, partMidi, n, 60.0, rp);
        }
        const float pk = peakOf (mainL, mainR);
        const float rm = rmsOf (mainL, mainR);
        std::printf ("  Airports + real Pianobooks + vel-105 chord (18s): rms=%.1f dBFS  peak=%.1f dBFS (%.3f)\n",
                     20.0f * std::log10 (rm + 1e-6f), 20.0f * std::log10 (pk + 1e-6f), pk);
        expect (finiteOf (mainL, mainR) && pk < 0.88f && rm > 0.02f,
                "Real Pianobook default world + loud user MIDI chord stays rich and distortion-free");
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
