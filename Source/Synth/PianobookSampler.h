#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace aether_ambient {

// One discovered Pianobook Decent Sampler instrument (.dspreset or .dslibrary)
struct PianobookEntry {
    juce::String displayName;
    juce::String folderName;
    juce::String filePath;
    bool isArchive = false;
};

// Decoded stereo audio file buffer shared across all zones referencing the same WAV/AIFF/FLAC
struct SharedAudioBuffer {
    double sampleRate = 48000.0;
    std::vector<float> left;
    std::vector<float> right;

    int numFrames() const noexcept { return static_cast<int> (left.size()); }
    bool valid() const noexcept { return ! left.empty() && left.size() == right.size(); }

    // Cubic Hermite fractional read with boundary clamping
    float read (double pos, int ch) const noexcept;
};

// One mapped Decent Sampler zone (<sample> inheriting <group> and <groups>)
struct SampleZone {
    std::shared_ptr<const SharedAudioBuffer> buffer;
    int loNote = 0;
    int hiNote = 127;
    int rootNote = 60;
    int loVel = 0;
    int hiVel = 127;
    int loCC64 = 0;
    int hiCC64 = 127;
    int seqPosition = 0;   // 0 = always, >=1 = round robin index
    int seqLength = 1;
    bool isReleaseTrigger = false;

    double startFrame = 0.0;
    double endFrame = 0.0;
    bool loopEnabled = false;
    double loopStart = 0.0;
    double loopEnd = 0.0;
    double loopCrossfade = 0.0;

    float gain = 1.0f;
    float panL = 0.70710678f;
    float panR = 0.70710678f;
    float tuningSemis = 0.0f;

    float attackSec = 0.015f;
    float decaySec = 2.0f;
    float sustainLvl = 0.88f;
    float releaseSec = 0.90f;
};

// Complete loaded .dspreset / .dslibrary instrument ready for lock-free audio rendering
struct LoadedPianobookInstrument {
    juce::String name;
    juce::String sourcePath;
    std::vector<SampleZone> zones;
    float autoNormGain = 1.0f;
    float defaultAttackSec = 0.015f;
    float defaultReleaseSec = 0.90f;
    float defaultCutoffHz = 18000.0f;

    bool valid() const noexcept { return ! zones.empty(); }
};

// Lock-free message-thread -> audio-thread swap for LoadedPianobookInstrument
class InstrumentSlotExchange {
public:
    void publish (std::shared_ptr<const LoadedPianobookInstrument> next);
    const LoadedPianobookInstrument* current() const noexcept
    {
        return activePtr.load (std::memory_order_acquire);
    }

private:
    std::atomic<const LoadedPianobookInstrument*> activePtr { nullptr };
    std::mutex mutex;
    std::shared_ptr<const LoadedPianobookInstrument> held;
    std::vector<std::shared_ptr<const LoadedPianobookInstrument>> retired;
};

// Scans a Pianobook folder recursively for .dspreset and .dslibrary instruments (abortable via cancelFlag)
std::vector<PianobookEntry> scanPianobookFolder (const juce::File& rootFolder,
                                                 const std::atomic<bool>* cancelFlag = nullptr);

// Loads a .dspreset file or .dslibrary/.zip archive off the audio thread (abortable via cancelFlag)
std::shared_ptr<const LoadedPianobookInstrument> loadPianobookInstrument (const juce::File& presetOrArchive,
                                                                          const std::atomic<bool>* cancelFlag = nullptr);

// Default Pianobook library folder path on this machine
juce::File defaultPianobookFolder();

// Real-time 16-voice polyphonic Decent Sampler playback engine with CC1/CC11/CC74 expression
class PianobookSamplerEngine {
public:
    static constexpr int kMaxVoices = 16;

    void prepare (double sampleRate) noexcept;
    void reset() noexcept;

    void setInstrumentExchange (InstrumentSlotExchange* slot) noexcept { exchange = slot; }

    // Optional tonal macros: tone01 (0..1 -> LPF), attackScale (0.25..4x), releaseScale (0.25..4x)
    void setMacros (float tone01, float attackScale, float releaseScale) noexcept;

    void render (float* outL, float* outR, const juce::MidiBuffer& midi, int numSamples) noexcept;
    int activeVoiceCount() const noexcept;

private:
    struct Voice {
        bool active = false;
        bool held = false;
        bool sustained = false;
        int midiNote = 60;
        float velocity = 0.8f;
        uint64_t stamp = 0;

        const SampleZone* zone = nullptr;
        double playPos = 0.0;
        double baseStep = 1.0;

        enum class EnvStage : uint8_t { Idle, Attack, Decay, Sustain, Release };
        EnvStage stage = EnvStage::Idle;
        float env = 0.0f;
        float envInc = 0.001f;
        float decayRate = 0.9999f;
        float relStart = 0.0f;
        float relPhase = 0.0f;
        float relInc = 0.001f;

        // Per-voice ZDF 12dB warm low-pass filter
        float ic1L = 0.0f, ic2L = 0.0f;
        float ic1R = 0.0f, ic2R = 0.0f;

        void reset() noexcept
        {
            active = held = sustained = false;
            zone = nullptr;
            stage = EnvStage::Idle;
            env = 0.0f;
            ic1L = ic2L = ic1R = ic2R = 0.0f;
        }
    };

    void handleMessage (const juce::MidiMessage& msg, const LoadedPianobookInstrument* inst) noexcept;
    void noteOn (int note, float vel01, const LoadedPianobookInstrument* inst) noexcept;
    void noteOff (int note) noexcept;
    void allNotesOff() noexcept;

    double sr = 48000.0;
    InstrumentSlotExchange* exchange = nullptr;
    const LoadedPianobookInstrument* lastSeenInst = nullptr;
    std::array<Voice, kMaxVoices> voices {};
    uint64_t voiceClock = 0;
    std::array<int, 128> rrCounter {};

    bool sustainPedal = false;
    float cc1Mod = 0.55f;
    float cc11Expr = 0.85f;
    float cc74Bright = 0.65f;
    float pitchBendSemis = 0.0f;

    float smoothExpr = 0.85f;
    float smoothCutNorm = 0.85f;
    float macroTone = 0.82f;
    float macroAttackScale = 1.0f;
    float macroReleaseScale = 1.0f;
};

} // namespace aether_ambient
