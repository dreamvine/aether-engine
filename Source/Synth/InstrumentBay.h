#pragma once

#include "DSP/AmbientLayerFX.h"
#include "Synth/PianobookSampler.h"
#include "Synth/SynthAdapters.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>

namespace aether_ambient {

enum class BayEngine : int {
    Pianobook = 0,
    ModernPad = 1,
    SixAM     = 2,
    Jikasei   = 3,
    MidiOnly  = 4
};

inline const char* bayEngineName (BayEngine e) noexcept
{
    switch (e) {
        case BayEngine::Pianobook: return "Pianobook";
        case BayEngine::ModernPad: return "Modern Pad";
        case BayEngine::SixAM:     return "6AM";
        case BayEngine::Jikasei:   return "Jikasei";
        case BayEngine::MidiOnly:  return "MIDI Only";
    }
    return "Modern Pad";
}

struct BayParams {
    BayEngine engine = BayEngine::ModernPad;
    int presetIndex = 0;      // Preset index for ModernPad / 6AM / Jikasei (Pianobook uses slot exchange)
    float volume = 0.78f;     // 0..1
    float pan = 0.0f;         // -1..+1
    float reverbSend = 0.35f; // 0..1 send to shared Firmament master space bus
    float tone = 0.80f;       // 0..1 tonal brightness macro
    float orbitArcGain = 1.0f;// Smooth 2D Orbit corner gain * Piece Arc gate
    bool muted = false;

    // Dedicated Per-Layer FX Strip (Filter -> Cloud -> Tape Disintegration -> Shimmer)
    LayerFXChainParams fx {};
};

// One polyphonic Instrument Layer with its own independent Per-Layer FX Strip.
class InstrumentBay {
public:
    InstrumentBay();
    ~InstrumentBay() = default;

    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;

    // Message/worker-thread methods
    void publishPianobookInstrument (std::shared_ptr<const LoadedPianobookInstrument> inst);
    void prepareJikaseiPreset (int presetIndex);
    bool hasLoadedPianobook() const noexcept { return pianobookSlot.current() != nullptr; }

    // Audio-thread rendering (writes processed stereo layer to outL/outR, adds send to sendL/sendR)
    void render (float* outL, float* outR, float* sendL, float* sendR,
                 const juce::MidiBuffer& midi, int numSamples, double bpm,
                 const BayParams& params) noexcept;

    float lastPeak() const noexcept { return peakMeter.load (std::memory_order_relaxed); }

private:
    PianobookSamplerEngine pianobook;
    InstrumentSlotExchange pianobookSlot;
    ModernPadAdapter modernPad;
    SixAmAdapter sixAm;
    JikaseiAdapter jikasei;
    AmbientLayerFXChain layerFx;

    std::vector<float> dryL, dryR;
    double sr = 48000.0;
    BayEngine lastEngine = BayEngine::ModernPad;
    float smoothVol = 0.78f;
    float smoothPan = 0.0f;
    float smoothSend = 0.35f;
    float smoothOrbitArc = 1.0f;
    std::atomic<float> peakMeter { 0.0f };
};

} // namespace aether_ambient
