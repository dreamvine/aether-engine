#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>

namespace aether_ambient {

// ------------------------------------------------------------------------------
// Modern Pad v1.6 Adapter (isolates pad::* headers cleanly)
// ------------------------------------------------------------------------------
class ModernPadAdapter {
public:
    ModernPadAdapter();
    ~ModernPadAdapter();
    ModernPadAdapter (const ModernPadAdapter&) = delete;
    ModernPadAdapter& operator= (const ModernPadAdapter&) = delete;

    static int numPresets() noexcept;
    static const char* presetName (int index) noexcept;

    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;
    void setPreset (int index) noexcept;
    void setToneMacro (float tone01) noexcept;
    void render (float* outL, float* outR, const juce::MidiBuffer& midi, int numSamples) noexcept;
    int activeVoiceCount() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

// ------------------------------------------------------------------------------
// 6AM v0.4 Adapter (isolates sixam::dsp::* headers cleanly)
// ------------------------------------------------------------------------------
class SixAmAdapter {
public:
    SixAmAdapter();
    ~SixAmAdapter();
    SixAmAdapter (const SixAmAdapter&) = delete;
    SixAmAdapter& operator= (const SixAmAdapter&) = delete;

    static int numPresets() noexcept;
    static const char* presetName (int index) noexcept;

    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;
    void setPreset (int index) noexcept;
    void setToneMacro (float tone01) noexcept;
    void render (float* outL, float* outR, const juce::MidiBuffer& midi, int numSamples, double bpm) noexcept;
    int activeVoiceCount() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

// ------------------------------------------------------------------------------
// 自家製 (Jikasei) v2.0 Adapter (isolates jikasei::* headers cleanly)
// ------------------------------------------------------------------------------
class JikaseiAdapter {
public:
    JikaseiAdapter();
    ~JikaseiAdapter();
    JikaseiAdapter (const JikaseiAdapter&) = delete;
    JikaseiAdapter& operator= (const JikaseiAdapter&) = delete;

    static int numPresets() noexcept;
    static const char* presetName (int index) noexcept;

    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;
    void setPreset (int index) noexcept;
    void setToneMacro (float tone01) noexcept;
    void render (float* outL, float* outR, const juce::MidiBuffer& midi, int numSamples, double bpm) noexcept;
    int activeVoiceCount() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace aether_ambient
