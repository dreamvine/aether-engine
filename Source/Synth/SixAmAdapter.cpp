#include "Synth/SynthAdapters.h"

#include "DSP/Constants.h"
#include "DSP/Engine/SynthEngine.h"
#include "DSP/FX/MasterFxChain.h"
#include "DSP/Generators/ProceduralBank.h"
#include "DSP/Generators/ProceduralWavetableFactory.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace aether_ambient {

namespace {

struct SixAmAmbientPreset {
    const char* name;
    float attack, release;
    float brightness, detune, swell, tail, width;
    int l1Engine, l2Engine, l3Engine, l4Engine;
    float l1Lvl, l2Lvl, l3Lvl, l4Lvl;
    int l1Wt, l2Wt, l3Wt, l1GrSrc, l2GrSrc, l4TxType;
    float l1WtPos, l2WtPos, l3WtPos;
    bool satOn, choOn, dlyOn;
    float satDrive, choMix, dlyMix, dlyFb;
    int filterRoute;
};

constexpr std::array<SixAmAmbientPreset, 10> kSixAmPresets {{
    { "Glass Horizon",   0.75f, 5.2f, 0.78f, 0.34f, 0.52f, 0.62f, 0.74f, 2, 2, 2, 1, 0.72f, 0.40f, 0.22f, 0.16f, 1, 0, 1, 0, 1, 0, 0.24f, 0.36f, 0.74f, false, true,  false, 0.25f, 0.24f, 0.18f, 0.42f, 0 },
    { "Low Ember",       1.05f, 7.0f, 0.22f, 0.14f, 0.56f, 0.66f, 0.42f, 1, 2, 0, 4, 0.64f, 0.76f, 0.00f, 0.26f, 0, 6, 0, 0, 0, 1, 0.16f, 0.18f, 0.35f, true,  false, false, 0.38f, 0.00f, 0.12f, 0.35f, 2 },
    { "Choir Veil",      1.15f, 6.8f, 0.42f, 0.26f, 0.54f, 0.64f, 0.82f, 2, 2, 2, 4, 0.74f, 0.42f, 0.20f, 0.16f, 4, 4, 2, 0, 0, 4, 0.46f, 0.28f, 0.62f, false, true,  false, 0.20f, 0.26f, 0.14f, 0.38f, 0 },
    { "Grain Tide",      0.55f, 5.0f, 0.58f, 0.22f, 0.50f, 0.58f, 0.70f, 3, 3, 0, 1, 0.76f, 0.38f, 0.00f, 0.22f, 0, 0, 0, 0, 1, 0, 0.32f, 0.58f, 0.40f, false, false, true,  0.22f, 0.00f, 0.24f, 0.44f, 0 },
    { "Night Window",    0.95f, 6.5f, 0.20f, 0.12f, 0.54f, 0.64f, 0.48f, 3, 1, 0, 4, 0.72f, 0.42f, 0.00f, 0.24f, 0, 0, 0, 3, 0, 1, 0.18f, 0.30f, 0.30f, true,  false, false, 0.30f, 0.16f, 0.14f, 0.36f, 2 },
    { "Starlight Pluck", 0.015f, 2.8f, 0.74f, 0.18f, 0.45f, 0.52f, 0.68f, 2, 2, 1, 0, 0.78f, 0.38f, 0.24f, 0.00f, 3, 1, 0, 0, 0, 0, 0.62f, 0.48f, 0.25f, false, true,  true,  0.15f, 0.22f, 0.28f, 0.48f, 0 },
    { "Warm Tape Keys",  0.025f, 2.2f, 0.46f, 0.24f, 0.48f, 0.50f, 0.56f, 1, 2, 0, 4, 0.68f, 0.54f, 0.00f, 0.16f, 0, 5, 0, 0, 0, 2, 0.32f, 0.38f, 0.30f, true,  true,  true,  0.34f, 0.28f, 0.22f, 0.42f, 1 },
    { "Deep Drift Sub",  0.85f, 5.8f, 0.24f, 0.16f, 0.56f, 0.62f, 0.35f, 1, 1, 2, 0, 0.80f, 0.55f, 0.22f, 0.00f, 0, 6, 0, 0, 0, 0, 0.12f, 0.20f, 0.20f, true,  false, false, 0.32f, 0.00f, 0.10f, 0.30f, 2 },
    { "Nocturne Bells",  0.010f, 3.6f, 0.82f, 0.20f, 0.46f, 0.58f, 0.76f, 2, 3, 2, 0, 0.70f, 0.34f, 0.30f, 0.00f, 7, 1, 3, 2, 0, 0, 0.58f, 0.42f, 0.70f, false, true,  true,  0.10f, 0.26f, 0.32f, 0.52f, 0 },
    { "Morning Haze",    1.40f, 7.5f, 0.52f, 0.32f, 0.58f, 0.68f, 0.84f, 3, 2, 2, 4, 0.64f, 0.58f, 0.26f, 0.18f, 2, 4, 1, 1, 2, 3, 0.38f, 0.46f, 0.54f, false, true,  true,  0.18f, 0.30f, 0.24f, 0.46f, 0 }
}};

const sixam::dsp::ProceduralBank& sharedSixAmBank()
{
    static const sixam::dsp::ProceduralBank bank = [] {
        sixam::dsp::ProceduralBank built;
        sixam::dsp::buildProceduralBank (built);
        return built;
    }();
    return bank;
}

} // namespace

struct SixAmAdapter::Impl {
    sixam::dsp::SynthEngine synth;
    sixam::dsp::MasterFxChain fx;
    sixam::dsp::ModMatrixSnapshot emptyMatrix {};
    std::vector<float> tmpL, tmpR;
    double sr = 48000.0;
    int presetIdx = 0;
    float toneMacro = 0.78f;
    float cc11Expr = 0.88f;
    float cc74Bright = 0.55f;
    float smoothExpr = 0.88f;
    bool snapped = false;
};

SixAmAdapter::SixAmAdapter()
    : impl (std::make_unique<Impl>())
{
    prepare (48000.0, 512);
}

SixAmAdapter::~SixAmAdapter() = default;

int SixAmAdapter::numPresets() noexcept { return static_cast<int> (kSixAmPresets.size()); }

const char* SixAmAdapter::presetName (int index) noexcept
{
    const int idx = std::clamp (index, 0, static_cast<int> (kSixAmPresets.size()) - 1);
    return kSixAmPresets[static_cast<size_t> (idx)].name;
}

void SixAmAdapter::prepare (double sampleRate, int maxBlockSize)
{
    impl->sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    const int blk = std::max (512, maxBlockSize);
    impl->tmpL.assign (static_cast<size_t> (blk), 0.0f);
    impl->tmpR.assign (static_cast<size_t> (blk), 0.0f);
    impl->synth.prepare (impl->sr, blk);
    impl->synth.setBank (&sharedSixAmBank());
    impl->synth.setSnapshot (&impl->emptyMatrix);
    impl->fx.prepare (impl->sr, blk);
    impl->snapped = false;
    reset();
}

void SixAmAdapter::reset() noexcept
{
    impl->synth.reset();
    impl->fx.reset();
    impl->cc11Expr = 0.88f;
    impl->cc74Bright = 0.55f;
    impl->smoothExpr = 0.88f;
}

void SixAmAdapter::setPreset (int index) noexcept
{
    impl->presetIdx = std::clamp (index, 0, static_cast<int> (kSixAmPresets.size()) - 1);
}

void SixAmAdapter::setToneMacro (float tone01) noexcept
{
    impl->toneMacro = std::clamp (tone01, 0.0f, 1.0f);
}

int SixAmAdapter::activeVoiceCount() const noexcept
{
    return impl->synth.activeVoiceCount();
}

void SixAmAdapter::render (float* outL, float* outR, const juce::MidiBuffer& midi, int numSamples, double bpm) noexcept
{
    if (outL == nullptr || outR == nullptr || numSamples <= 0)
        return;

    if (static_cast<int> (impl->tmpL.size()) < numSamples) {
        impl->tmpL.resize (static_cast<size_t> (numSamples), 0.0f);
        impl->tmpR.resize (static_cast<size_t> (numSamples), 0.0f);
    }
    std::fill_n (impl->tmpL.data(), numSamples, 0.0f);
    std::fill_n (impl->tmpR.data(), numSamples, 0.0f);

    for (const auto meta : midi) {
        const auto msg = meta.getMessage();
        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const float val = static_cast<float> (msg.getControllerValue()) / 127.0f;
            if (cc == 11) impl->cc11Expr = 0.25f + 0.75f * val;
            else if (cc == 74) impl->cc74Bright = val;
        }
    }

    const auto& pr = kSixAmPresets[static_cast<size_t> (impl->presetIdx)];
    sixam::dsp::BlockTargets t;
    t.attack = pr.attack;
    t.release = pr.release;
    t.macro[sixam::kMacroMorphX]     = 0.50f;
    t.macro[sixam::kMacroMorphY]     = 0.50f;
    t.macro[sixam::kMacroBrightness] = std::clamp (pr.brightness * (0.45f + 0.65f * impl->toneMacro) + (impl->cc74Bright - 0.5f) * 0.25f, 0.05f, 0.96f);
    t.macro[sixam::kMacroDetune]     = pr.detune;
    t.macro[sixam::kMacroSwell]      = pr.swell;
    t.macro[sixam::kMacroTail]       = pr.tail;
    t.macro[sixam::kMacroVelocity]   = 0.65f;
    t.macro[sixam::kMacroWidth]      = pr.width;

    t.level[0] = pr.l1Lvl; t.pan[0] = -0.15f;
    t.level[1] = pr.l2Lvl; t.pan[1] =  0.18f;
    t.level[2] = pr.l3Lvl; t.pan[2] = -0.35f;
    t.level[3] = pr.l4Lvl; t.pan[3] =  0.30f;

    t.ctrl[0].engine = pr.l1Engine; t.ctrl[0].wtTable = pr.l1Wt; t.ctrl[0].wtPos = pr.l1WtPos; t.ctrl[0].grainSource = pr.l1GrSrc; t.ctrl[0].grSize = 0.80f; t.ctrl[0].grDensity = 0.52f;
    t.ctrl[1].engine = pr.l2Engine; t.ctrl[1].wtTable = pr.l2Wt; t.ctrl[1].wtPos = pr.l2WtPos; t.ctrl[1].grainSource = pr.l2GrSrc; t.ctrl[1].grSize = 0.72f; t.ctrl[1].grDensity = 0.44f;
    t.ctrl[2].engine = pr.l3Engine; t.ctrl[2].wtTable = pr.l3Wt; t.ctrl[2].wtPos = pr.l3WtPos;
    t.ctrl[3].engine = pr.l4Engine; t.ctrl[3].txType = pr.l4TxType; t.ctrl[3].txColor = 0.35f; t.ctrl[3].txDensity = 0.30f;
    t.filterRoute = pr.filterRoute;

    sixam::dsp::FxParams fxP;
    fxP.satEnable = pr.satOn; fxP.satDrive = pr.satDrive; fxP.satBias = 0.14f; fxP.satTone = 0.52f; fxP.satMix = 0.48f;
    fxP.choEnable = pr.choOn; fxP.choMode = 0; fxP.choRate = 0.24f; fxP.choDepth = 0.40f; fxP.choMix = pr.choMix;
    fxP.dlyEnable = pr.dlyOn; fxP.dlyMode = 1; fxP.dlySync = true; fxP.dlyFeedback = pr.dlyFb; fxP.dlySend = 0.35f; fxP.dlyMix = pr.dlyMix;
    fxP.revEnable = false; // Shared Firmament bloom bus handles the master ambient space!
    fxP.clip = false;
    fxP.masterGainDb = -8.0f;

    impl->synth.setTransport (bpm, 0.0);
    impl->synth.setTargets (t);
    impl->fx.setTargets (fxP);
    if (! impl->snapped) {
        impl->synth.snapTargets();
        impl->fx.snap();
        impl->snapped = true;
    }

    impl->synth.render (impl->tmpL.data(), impl->tmpR.data(), midi, 0, numSamples);
    impl->fx.process (impl->tmpL.data(), impl->tmpR.data(), numSamples, bpm);

    const float alpha = 1.0f - std::exp (-1.0f / (0.025f * static_cast<float> (impl->sr)));
    for (int i = 0; i < numSamples; ++i) {
        impl->smoothExpr += alpha * (impl->cc11Expr - impl->smoothExpr);
        const float g = impl->smoothExpr * 0.68f;
        outL[i] += impl->tmpL[static_cast<size_t> (i)] * g;
        outR[i] += impl->tmpR[static_cast<size_t> (i)] * g;
    }
}

} // namespace aether_ambient
