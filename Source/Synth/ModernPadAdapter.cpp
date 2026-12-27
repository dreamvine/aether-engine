#include "Synth/SynthAdapters.h"

#include "Presets.h"
#include "dsp/Space.h"
#include "dsp/VoicePool.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

namespace aether_ambient {

namespace {
constexpr int kModernPadPresetCount = static_cast<int> (std::size (factoryPresets));

pad::Targets targetsFromPreset (const PadPreset& pr, float toneMacro, float cc74Bright) noexcept
{
    pad::Targets t;
    const float toneScale = std::clamp (0.35f + toneMacro * 0.85f + (cc74Bright - 0.5f) * 0.45f, 0.15f, 1.45f);
    t.tone = static_cast<int> (std::lround (pr.tone));
    t.filter = static_cast<int> (std::lround (pr.filter));
    t.brightness = std::clamp (pr.brightness * toneScale, 0.04f, 0.98f);
    t.warmth = pr.warmth;
    t.movement = pr.movement;
    t.cutoff = std::clamp (pr.cutoff * toneScale, 120.0f, 16000.0f);
    t.resonance = pr.resonance;
    t.attack = pr.attack;
    t.decay = pr.decay;
    t.sustain = pr.sustain;
    t.release = pr.release;
    t.detune = pr.detune;
    t.drift = pr.drift;
    t.sub = pr.sub;
    t.air = pr.air;
    t.noise = pr.noise;
    t.envAmount = pr.filterEnv;
    t.filterAttack = pr.filterAttack;
    t.lfoRate = pr.lfoRate;
    t.drive = pr.drive;
    return t;
}
} // namespace

struct ModernPadAdapter::Impl {
    pad::VoicePool voices;
    pad::Space space;
    std::vector<float> tmpL, tmpR;
    double sr = 48000.0;
    int presetIdx = 0;
    float toneMacro = 0.78f;
    float cc11Expr = 0.88f;
    float cc74Bright = 0.55f;
    float smoothExpr = 0.88f;
    bool snapped = false;
};

ModernPadAdapter::ModernPadAdapter()
    : impl (std::make_unique<Impl>())
{
    prepare (48000.0, 512);
}

ModernPadAdapter::~ModernPadAdapter() = default;

int ModernPadAdapter::numPresets() noexcept { return kModernPadPresetCount; }

const char* ModernPadAdapter::presetName (int index) noexcept
{
    const int idx = std::clamp (index, 0, kModernPadPresetCount - 1);
    return factoryPresets[idx].name;
}

void ModernPadAdapter::prepare (double sampleRate, int maxBlockSize)
{
    impl->sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    const size_t cap = static_cast<size_t> (std::max (512, maxBlockSize));
    impl->tmpL.assign (cap, 0.0f);
    impl->tmpR.assign (cap, 0.0f);
    impl->voices.prepare (impl->sr);
    impl->space.prepare (impl->sr);
    impl->snapped = false;
    reset();
}

void ModernPadAdapter::reset() noexcept
{
    impl->voices.reset();
    impl->space.reset();
    impl->cc11Expr = 0.88f;
    impl->cc74Bright = 0.55f;
    impl->smoothExpr = 0.88f;
}

void ModernPadAdapter::setPreset (int index) noexcept
{
    impl->presetIdx = std::clamp (index, 0, kModernPadPresetCount - 1);
}

void ModernPadAdapter::setToneMacro (float tone01) noexcept
{
    impl->toneMacro = std::clamp (tone01, 0.0f, 1.0f);
}

int ModernPadAdapter::activeVoiceCount() const noexcept
{
    return 0; // Pad VoicePool manages voice lifecycle internally
}

void ModernPadAdapter::render (float* outL, float* outR, const juce::MidiBuffer& midi, int numSamples) noexcept
{
    if (outL == nullptr || outR == nullptr || numSamples <= 0)
        return;

    if (static_cast<int> (impl->tmpL.size()) < numSamples) {
        impl->tmpL.resize (static_cast<size_t> (numSamples), 0.0f);
        impl->tmpR.resize (static_cast<size_t> (numSamples), 0.0f);
    }
    std::fill_n (impl->tmpL.data(), numSamples, 0.0f);
    std::fill_n (impl->tmpR.data(), numSamples, 0.0f);

    const auto& pr = factoryPresets[impl->presetIdx];
    const auto targets = targetsFromPreset (pr, impl->toneMacro, impl->cc74Bright);
    if (! impl->snapped) {
        impl->voices.snap (targets);
        impl->snapped = true;
    } else {
        impl->voices.setTargets (targets);
    }
    impl->space.setAmount (pr.space * 0.72f);

    int cursor = 0;
    for (const auto meta : midi) {
        const int pos = std::clamp (meta.samplePosition, cursor, numSamples);
        if (pos > cursor) {
            impl->voices.render (impl->tmpL.data() + cursor, impl->tmpR.data() + cursor, pos - cursor);
            cursor = pos;
        }
        const auto msg = meta.getMessage();
        if (msg.isNoteOn())
            impl->voices.noteOn (msg.getNoteNumber(), msg.getFloatVelocity());
        else if (msg.isNoteOff())
            impl->voices.noteOff (msg.getNoteNumber());
        else if (msg.isPitchWheel())
            impl->voices.setPitchBend ((static_cast<float> (msg.getPitchWheelValue()) - 8192.0f) / 8192.0f * 2.0f);
        else if (msg.isChannelPressure())
            impl->voices.setAftertouch (static_cast<float> (msg.getChannelPressureValue()) / 127.0f);
        else if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const float val = static_cast<float> (msg.getControllerValue()) / 127.0f;
            if (cc == 1) impl->voices.setModWheel (val);
            else if (cc == 11) impl->cc11Expr = 0.25f + 0.75f * val;
            else if (cc == 74) impl->cc74Bright = val;
            else if (cc == 64) impl->voices.setPedal (msg.getControllerValue() >= 64);
            else if (cc == 120 || cc == 123) impl->voices.allNotesOff();
        }
    }
    if (cursor < numSamples)
        impl->voices.render (impl->tmpL.data() + cursor, impl->tmpR.data() + cursor, numSamples - cursor);

    impl->space.process (impl->tmpL.data(), impl->tmpR.data(), numSamples);

    const float alpha = 1.0f - std::exp (-1.0f / (0.025f * static_cast<float> (impl->sr)));
    for (int i = 0; i < numSamples; ++i) {
        impl->smoothExpr += alpha * (impl->cc11Expr - impl->smoothExpr);
        const float g = impl->smoothExpr * 0.52f;
        outL[i] += impl->tmpL[static_cast<size_t> (i)] * g;
        outR[i] += impl->tmpR[static_cast<size_t> (i)] * g;
    }
}

} // namespace aether_ambient
