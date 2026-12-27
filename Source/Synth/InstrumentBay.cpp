#include "Synth/InstrumentBay.h"

#include <algorithm>
#include <cmath>

namespace aether_ambient {
namespace {
constexpr float kHalfPi = 1.5707963267948966f;
}

InstrumentBay::InstrumentBay()
{
    pianobook.setInstrumentExchange (&pianobookSlot);
}

void InstrumentBay::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    const size_t cap = static_cast<size_t> (std::max (512, maxBlockSize));
    dryL.assign (cap, 0.0f);
    dryR.assign (cap, 0.0f);

    pianobook.prepare (sr);
    modernPad.prepare (sr, maxBlockSize);
    sixAm.prepare (sr, maxBlockSize);
    jikasei.prepare (sr, maxBlockSize);
    layerFx.prepare (sr);
    reset();
}

void InstrumentBay::reset() noexcept
{
    pianobook.reset();
    modernPad.reset();
    sixAm.reset();
    jikasei.reset();
    layerFx.reset();
    peakMeter.store (0.0f, std::memory_order_relaxed);
}

void InstrumentBay::publishPianobookInstrument (std::shared_ptr<const LoadedPianobookInstrument> inst)
{
    pianobookSlot.publish (std::move (inst));
}

void InstrumentBay::prepareJikaseiPreset (int presetIndex)
{
    jikasei.setPreset (presetIndex);
}

void InstrumentBay::render (float* outL, float* outR, float* sendL, float* sendR,
                            const juce::MidiBuffer& midi, int numSamples, double bpm,
                            const BayParams& p) noexcept
{
    if (outL == nullptr || outR == nullptr || numSamples <= 0)
        return;

    if (p.engine == BayEngine::MidiOnly || p.muted) {
        if (lastEngine != BayEngine::MidiOnly) {
            reset();
            lastEngine = BayEngine::MidiOnly;
        }
        peakMeter.store (0.0f, std::memory_order_relaxed);
        return;
    }

    // If Pianobook is selected but still decoding (or T7 unplugged), fall back seamlessly to matched 6AM voice!
    BayEngine activeEng = p.engine;
    if (activeEng == BayEngine::Pianobook && ! hasLoadedPianobook())
        activeEng = BayEngine::SixAM;

    if (activeEng != lastEngine) {
        if (lastEngine == BayEngine::Pianobook) pianobook.reset();
        else if (lastEngine == BayEngine::ModernPad) modernPad.reset();
        else if (lastEngine == BayEngine::SixAM) sixAm.reset();
        else if (lastEngine == BayEngine::Jikasei) jikasei.reset();
        lastEngine = activeEng;
    }

    if (static_cast<int> (dryL.size()) < numSamples) {
        dryL.resize (static_cast<size_t> (numSamples), 0.0f);
        dryR.resize (static_cast<size_t> (numSamples), 0.0f);
    }
    std::fill_n (dryL.data(), numSamples, 0.0f);
    std::fill_n (dryR.data(), numSamples, 0.0f);

    switch (activeEng) {
        case BayEngine::Pianobook:
            pianobook.setMacros (p.tone, 1.0f, 1.0f);
            pianobook.render (dryL.data(), dryR.data(), midi, numSamples);
            break;
        case BayEngine::ModernPad:
            modernPad.setPreset (p.presetIndex);
            modernPad.setToneMacro (p.tone);
            modernPad.render (dryL.data(), dryR.data(), midi, numSamples);
            break;
        case BayEngine::SixAM:
            sixAm.setPreset (p.presetIndex);
            sixAm.setToneMacro (p.tone);
            sixAm.render (dryL.data(), dryR.data(), midi, numSamples, bpm);
            break;
        case BayEngine::Jikasei:
            jikasei.setToneMacro (p.tone);
            jikasei.render (dryL.data(), dryR.data(), midi, numSamples, bpm);
            break;
        case BayEngine::MidiOnly:
            break;
    }

    // Per-Layer FX Strip (Distance Filter -> Granular Cloud -> Tape Disintegration -> Shimmer)
    // Runs on the layer BEFORE volume/orbit gain so tape loops & shimmer tails keep evolving even when silent!
    layerFx.process (dryL.data(), dryR.data(), numSamples, p.fx);

    const float alpha = 1.0f - std::exp (-1.0f / (0.025f * static_cast<float> (sr)));
    const float targetVol  = std::clamp (p.volume, 0.0f, 1.25f);
    const float targetPan  = std::clamp (p.pan, -1.0f, 1.0f);
    const float targetSend = std::clamp (p.reverbSend, 0.0f, 1.0f);
    const float targetOA   = std::clamp (p.orbitArcGain, 0.0f, 1.25f);

    float pk = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        smoothVol      += alpha * (targetVol - smoothVol);
        smoothPan      += alpha * (targetPan - smoothPan);
        smoothSend     += alpha * (targetSend - smoothSend);
        smoothOrbitArc += alpha * (targetOA - smoothOrbitArc);

        const float ang = (0.5f + 0.5f * smoothPan) * kHalfPi;
        const float panL = std::cos (ang) * 1.41421356f;
        const float panR = std::sin (ang) * 1.41421356f;

        const float gain = smoothVol * smoothOrbitArc;
        const float l = dryL[static_cast<size_t> (i)] * gain * panL;
        const float r = dryR[static_cast<size_t> (i)] * gain * panR;

        outL[i] = l;
        outR[i] = r;
        if (sendL != nullptr && sendR != nullptr) {
            sendL[i] += l * smoothSend;
            sendR[i] += r * smoothSend;
        }
        pk = std::max (pk, std::max (std::fabs (l), std::fabs (r)));
    }
    peakMeter.store (pk, std::memory_order_relaxed);
}

} // namespace aether_ambient
