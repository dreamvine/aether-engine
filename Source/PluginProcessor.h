#pragma once

#include "Capture/MidiCaptureBuffer.h"
#include "Composer/AmbientGenerativeEngine.h"
#include "Midi/VirtualMidiRouter.h"
#include "Synth/AmbientEnsembleRack.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <vector>

struct ParameterLocks {
    std::array<bool, 4> layer {{ false, false, false, false }};
    std::array<bool, 5> macro {{ false, false, false, false, false }};
    std::array<std::array<bool, 4>, 4> fxPill {{ // [layer][0=Tape,1=Shim,2=Cloud,3=Filt]
        {{ false, false, false, false }},
        {{ false, false, false, false }},
        {{ false, false, false, false }},
        {{ false, false, false, false }}
    }};
    bool mix     = false;
    bool harmony = false;
    bool motion  = false;
};

enum class RandomDomain : int {
    All     = 0,
    Sources = 1,
    Motion  = 2,
    FX      = 3
};

class AetherAmbientProcessor final : public juce::AudioProcessor,
                                     private juce::Timer
{
public:
    AetherAmbientProcessor();
    ~AetherAmbientProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 20.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram.load(); }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    aether_ambient::AmbientEnsembleRack& getRack() noexcept { return rack; }
    aether_ambient::AmbientGenerativeEngine& getGenerativeEngine() noexcept { return genEngine; }
    const aether_ambient::GenerativeTelemetry& getTelemetry() const noexcept { return telemetry; }
    aether::RollingMidiCapture& getRollingCapture() noexcept { return rollingCapture; }
    void drainCaptureNow() { rollingCapture.drainFromFifo (captureFifo); }
    void clearRollingCapture() { rollingCapture.drainFromFifo (captureFifo); rollingCapture.clear(); }

    // Manual Orbit drag override from Main Canvas
    void setManualOrbitOverride (bool active, float x01, float y01) noexcept;
    void setDrawnOrbitPoints (const std::vector<aether_ambient::DrawnOrbitPath::Pt>& pts);

    // World presets, Profile switch, Mutate +-15%, Randomize (3 domains + All), 64-step Undo
    void loadWorldPreset (int worldIndex, bool pushUndoState = true);
    void applyProfileDefault (aether_ambient::AmbientProfile profile);
    void mutate15Percent();
    void randomizeDomain (RandomDomain domain);
    bool canUndo() const noexcept;
    void performUndo();
    void triggerNewPiece();
    void triggerPanic() noexcept;

    ParameterLocks& getLocks() noexcept { return locks; }
    const ParameterLocks& getLocks() const noexcept { return locks; }

    // Pianobook selection & custom drop per layer
    void selectPianobookForLayer (int layerIdx, int catalogIndex);
    void loadCustomPianobookFile (int layerIdx, const juce::File& file);
    juce::String getLayerPianobookPath (int layerIdx) const;

    // Virtual CoreMIDI 4-port output
    void setVirtualMidiPortsEnabled (bool enabled);
    bool isVirtualMidiPortsEnabled() const noexcept { return virtualMidiRouter.isEnabled(); }

    float getCpuLoadPercent() const noexcept { return cpuLoadPct.load (std::memory_order_relaxed); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    static BusesProperties makeBusProperties();
    void timerCallback() override;
    void setParamPlain (const char* id, float plainVal);
    void setParamPlain (const juce::String& id, float plainVal);
    void pushUndoSnapshot();

    aether_ambient::GenerativeParams snapshotGenerativeParams() const noexcept;
    aether_ambient::RackParams snapshotRackParams (const std::array<float, 4>& orbitArcGains,
                                                   float tapeAgeArcBonus) const noexcept;

    juce::AudioProcessorValueTreeState apvts;

    aether_ambient::AmbientGenerativeEngine genEngine;
    aether_ambient::GenerativeTelemetry telemetry;
    aether::MidiCaptureFifo captureFifo;
    aether::RollingMidiCapture rollingCapture;
    aether::VirtualMidiRouter virtualMidiRouter;
    aether_ambient::AmbientEnsembleRack rack;

    std::atomic<int> currentProgram { 0 };
    std::atomic<float> cpuLoadPct { 0.0f };
    double sampleRateHz = 48000.0;

    // Manual canvas orbit drag state (lock-free)
    std::atomic<bool>  manualOrbitActive { false };
    std::atomic<float> manualOrbitX { 0.5f };
    std::atomic<float> manualOrbitY { 0.5f };

    ParameterLocks locks;
    static constexpr size_t kMaxUndo = 64;
    mutable std::mutex undoMutex;
    std::deque<juce::ValueTree> undoStack;

    mutable std::mutex pathMutex;
    std::array<juce::String, 4> layerPianobookPaths;
    std::array<int, 4> lastPreparedJikaseiPreset { { -1, -1, -1, -1 } };

    // Cached atomic parameter pointers
    std::atomic<float>* pProfile = nullptr;
    std::atomic<float>* pMood = nullptr;
    std::atomic<float>* pRootNote = nullptr;
    std::atomic<float>* pFreeRun = nullptr;
    std::atomic<float>* pPrimeLoops = nullptr;
    std::atomic<float>* pOrbitMode = nullptr;
    std::atomic<float>* pOrbitDepth = nullptr;
    std::atomic<float>* pArcMode = nullptr;
    std::atomic<float>* pArcMinutes = nullptr;
    std::atomic<float>* pSplitStems = nullptr;
    std::atomic<float>* pMasterMix = nullptr;
    std::atomic<float>* pMasterGain = nullptr;

    std::atomic<float>* pMacroMa = nullptr;
    std::atomic<float>* pMacroDrift = nullptr;
    std::atomic<float>* pMacroTapeAge = nullptr;
    std::atomic<float>* pMacroSpace = nullptr;
    std::atomic<float>* pMacroArc = nullptr;

    std::atomic<float>* pFirmMode = nullptr;
    std::atomic<float>* pFirmDecay = nullptr;
    std::atomic<float>* pFirmShimmer = nullptr;
    std::atomic<float>* pFirmFreeze = nullptr;

    struct LayerParamPtrs {
        std::atomic<float>* mute = nullptr;
        std::atomic<float>* solo = nullptr;
        std::atomic<float>* engine = nullptr;
        std::atomic<float>* preset = nullptr;
        std::atomic<float>* vol = nullptr;
        std::atomic<float>* pan = nullptr;
        std::atomic<float>* send = nullptr;
        std::atomic<float>* regLo = nullptr;
        std::atomic<float>* regHi = nullptr;

        std::atomic<float>* tapeOn = nullptr;
        std::atomic<float>* tapeMix = nullptr;
        std::atomic<float>* tapeDelay = nullptr;
        std::atomic<float>* tapeFb = nullptr;

        std::atomic<float>* shimOn = nullptr;
        std::atomic<float>* shimMix = nullptr;
        std::atomic<float>* shimDecay = nullptr;
        std::atomic<float>* shimFb = nullptr;
        std::atomic<float>* shimMode = nullptr;

        std::atomic<float>* cloudOn = nullptr;
        std::atomic<float>* cloudMix = nullptr;
        std::atomic<float>* cloudPitch = nullptr;
        std::atomic<float>* cloudFreeze = nullptr;

        std::atomic<float>* filtOn = nullptr;
        std::atomic<float>* filtLp = nullptr;
        std::atomic<float>* filtHp = nullptr;
    };
    std::array<LayerParamPtrs, 4> lp;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AetherAmbientProcessor)
};
