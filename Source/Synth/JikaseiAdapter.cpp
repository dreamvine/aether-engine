#include "Synth/SynthAdapters.h"

#include "DSP/JikaseiEngine.h"
#include "DSP/SampleBank.h"
#include "Presets.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <vector>

namespace aether_ambient {

namespace {
// Process-wide shared cache of the 18 household field recordings so multiple Jikasei bays share RAM!
std::shared_ptr<const jikasei::SampleData> getSharedHouseholdSample (int idx)
{
    static std::mutex cacheMutex;
    static std::array<std::shared_ptr<const jikasei::SampleData>, jikasei::kBuiltinSampleCount> cache;

    const int clamped = std::clamp (idx, 0, jikasei::kBuiltinSampleCount - 1);
    std::lock_guard lock (cacheMutex);
    auto& slot = cache[static_cast<size_t> (clamped)];
    if (! slot) {
        const auto& info = jikasei::builtinSampleCatalog()[static_cast<size_t> (clamped)];
        const auto path = jikasei::resolveBuiltinSamplePath (clamped);
        if (! path.empty())
            slot = jikasei::loadWavFileNormalized (path, info.displayName);
        if (! slot)
            slot = jikasei::makeProceduralSample (clamped, 48000.0);
    }
    return slot;
}
} // namespace

struct JikaseiAdapter::Impl {
    jikasei::JikaseiEngine engine;
    jikasei::SampleSlotExchange orgSlot, ambSlot;
    std::vector<float> tmpL, tmpR;
    double sr = 48000.0;
    std::atomic<int> presetIdx { 0 };
    std::mutex sampleMutex;
    int loadedOrgIdx = -1;
    int loadedAmbIdx = -1;
    float toneMacro = 0.78f;
    float cc11Expr = 0.88f;
    float cc74Bright = 0.55f;
    float smoothExpr = 0.88f;

    void ensurePresetSamplesLoaded (int idx)
    {
        std::lock_guard lock (sampleMutex);
        const auto& pr = jikasei::factoryPresets()[static_cast<size_t> (idx)];
        if (loadedOrgIdx != pr.organicSampleIdx) {
            orgSlot.publish (getSharedHouseholdSample (pr.organicSampleIdx));
            loadedOrgIdx = pr.organicSampleIdx;
        }
        if (loadedAmbIdx != pr.ambienceSampleIdx) {
            ambSlot.publish (getSharedHouseholdSample (pr.ambienceSampleIdx));
            loadedAmbIdx = pr.ambienceSampleIdx;
        }
    }
};

JikaseiAdapter::JikaseiAdapter()
    : impl (std::make_unique<Impl>())
{
    impl->engine.setSampleExchanges (&impl->orgSlot, &impl->ambSlot);
    // Defer household WAV disk loading until setPreset() on the message thread so AU instantiation stays instant & disk-free!
    prepare (48000.0, 512);
}

JikaseiAdapter::~JikaseiAdapter() = default;

int JikaseiAdapter::numPresets() noexcept { return jikasei::kPresetCount; }

const char* JikaseiAdapter::presetName (int index) noexcept
{
    const int idx = std::clamp (index, 0, jikasei::kPresetCount - 1);
    return jikasei::factoryPresets()[static_cast<size_t> (idx)].name;
}

void JikaseiAdapter::prepare (double sampleRate, int maxBlockSize)
{
    impl->sr = sampleRate > 1000.0 ? sampleRate : 48000.0;
    const size_t cap = static_cast<size_t> (std::max (512, maxBlockSize));
    impl->tmpL.assign (cap, 0.0f);
    impl->tmpR.assign (cap, 0.0f);
    impl->engine.prepare (impl->sr, maxBlockSize);
    reset();
}

void JikaseiAdapter::reset() noexcept
{
    impl->engine.reset();
    impl->cc11Expr = 0.88f;
    impl->cc74Bright = 0.55f;
    impl->smoothExpr = 0.88f;
}

void JikaseiAdapter::setPreset (int index) noexcept
{
    const int idx = std::clamp (index, 0, jikasei::kPresetCount - 1);
    impl->presetIdx.store (idx, std::memory_order_relaxed);
    // Sample publishing happens safely from the message thread (timerCallback)
    impl->ensurePresetSamplesLoaded (idx);
}

void JikaseiAdapter::setToneMacro (float tone01) noexcept
{
    impl->toneMacro = std::clamp (tone01, 0.0f, 1.0f);
}

int JikaseiAdapter::activeVoiceCount() const noexcept
{
    return impl->engine.metering().activeVoices;
}

void JikaseiAdapter::render (float* outL, float* outR, const juce::MidiBuffer& midi, int numSamples, double bpm) noexcept
{
    if (outL == nullptr || outR == nullptr || numSamples <= 0)
        return;

    if (static_cast<int> (impl->tmpL.size()) < numSamples) {
        impl->tmpL.resize (static_cast<size_t> (numSamples), 0.0f);
        impl->tmpR.resize (static_cast<size_t> (numSamples), 0.0f);
    }

    impl->engine.setTransport (bpm, 0.0);

    // Clone preset params and trim internal reverb slightly so shared Firmament glues the 4 bays
    const int pIdx = std::clamp (impl->presetIdx.load (std::memory_order_relaxed), 0, jikasei::kPresetCount - 1);
    jikasei::EngineParams p = jikasei::factoryPresets()[static_cast<size_t> (pIdx)].params;
    p.tone = std::clamp (p.tone * (0.45f + 0.65f * impl->toneMacro) + (impl->cc74Bright - 0.5f) * 0.25f, 0.08f, 0.98f);
    p.reverb *= 0.40f;
    p.masterGainDb = -3.5f;

    int cursor = 0;
    for (const auto meta : midi) {
        const int pos = std::clamp (meta.samplePosition, cursor, numSamples);
        if (pos > cursor) {
            impl->engine.render (impl->tmpL.data() + cursor, impl->tmpR.data() + cursor, pos - cursor, p);
            cursor = pos;
        }
        const auto msg = meta.getMessage();
        if (msg.isNoteOn())
            impl->engine.noteOn (msg.getNoteNumber(), msg.getFloatVelocity());
        else if (msg.isNoteOff())
            impl->engine.noteOff (msg.getNoteNumber());
        else if (msg.isPitchWheel())
            impl->engine.setPitchBend (static_cast<float> (msg.getPitchWheelValue() - 8192) / 8192.0f);
        else if (msg.isChannelPressure())
            impl->engine.setChannelAftertouch (static_cast<float> (msg.getChannelPressureValue()) / 127.0f);
        else if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const float val = static_cast<float> (msg.getControllerValue()) / 127.0f;
            if (cc == 1) impl->engine.setModWheel (val);
            else if (cc == 11) impl->cc11Expr = 0.25f + 0.75f * val;
            else if (cc == 74) impl->cc74Bright = val;
            else if (cc == 64) impl->engine.setSustainPedal (msg.getControllerValue() >= 64);
            else if (cc == 120 || cc == 123) impl->engine.allNotesOff();
        }
    }
    if (cursor < numSamples)
        impl->engine.render (impl->tmpL.data() + cursor, impl->tmpR.data() + cursor, numSamples - cursor, p);

    const float alpha = 1.0f - std::exp (-1.0f / (0.025f * static_cast<float> (impl->sr)));
    for (int i = 0; i < numSamples; ++i) {
        impl->smoothExpr += alpha * (impl->cc11Expr - impl->smoothExpr);
        const float g = impl->smoothExpr * 0.92f;
        outL[i] += impl->tmpL[static_cast<size_t> (i)] * g;
        outR[i] += impl->tmpR[static_cast<size_t> (i)] * g;
    }
}

} // namespace aether_ambient
