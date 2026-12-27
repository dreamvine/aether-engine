#pragma once

#include "Composer/AmbientGenerativeEngine.h"
#include "FirmamentDSP.h"
#include "Synth/InstrumentBay.h"

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

namespace aether_ambient {

struct FirmamentBusParams {
    int mode = 1;            // 0..7 (Halo, Bloom, Echo, Nave, Plate, Abyss, Cloud, Orbit)
    float delayMs = 260.0f;
    float warp = 0.48f;
    float feedback = 0.80f;
    float density = 0.76f;
    float shimmer = 0.22f;
    float lowCutHz = 110.0f;
    float highCutHz = 7200.0f;
    float returnLevel = 0.56f;
    bool freeze = false;
};

struct RackParams {
    std::array<BayParams, 4> bays {};
    FirmamentBusParams firmament {};
    float masterGainDb = -3.0f;
    bool splitStems = false; // When true, enabled Multi-Output stem buses unroute from Main bus!
};

struct LayerWorldSpec {
    BayEngine engine = BayEngine::ModernPad;
    int presetIndex = 0;            // Fallback or native synth preset index
    const char* pianobookHint = ""; // Substring hint in Pianobook library
    float volume = 0.78f;
    float pan = 0.0f;
    float reverbSend = 0.42f;
    int loNote = 48;
    int hiNote = 72;

    // Per-layer FX pill defaults
    bool tapeOn = false;     float tapeMix = 0.34f; float tapeDelay = 6.0f; float tapeFb = 0.94f;
    bool shimmerOn = false;  float shimMix = 0.34f; float shimDecay = 8.0f; float shimFb = 0.52f; int shimMode = 0;
    bool cloudOn = false;    float cloudMix = 0.28f; int cloudPitch = 0;
    bool filterOn = true;    float filterLpHz = 12000.0f; float filterHpHz = 35.0f;
};

struct AmbientWorldPreset {
    const char* name;
    AmbientProfile profile;
    AmbientMood    mood;
    int rootPc;
    OrbitMode orbitMode;
    float orbitDepth;
    float maDensity, drift, tapeAge, spaceShimmer;
    std::array<LayerWorldSpec, 4> layers;
    int firmMode;
    float firmDecay, firmShimmer, firmReturn;
    uint64_t seed;
};

// 12 Curated Non-Dark Ambient World Presets faithful to Ralph's 28-page Guide & UX/DSP Blueprint!
constexpr int kNumWorldPresets = 12;
const AmbientWorldPreset& getWorldPreset (int index) noexcept;

// Default world index for each of the 4 Profiles (Eno / Kankyo / Budd / Radigue)
int defaultWorldIndexForProfile (AmbientProfile profile) noexcept;

// 4-Layer Multi-Engine Ambient Rack + Per-Layer FX + Shared Firmament v2.0 Bloom Bus + Abortable Pianobook Loader
class AmbientEnsembleRack final : private juce::Thread {
public:
    AmbientEnsembleRack();
    ~AmbientEnsembleRack() override;

    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;

    // Pianobook library catalog & background loading (message thread safe; zero I/O in constructor)
    void ensureBackgroundReady (bool autoLoadDefaultWorld = false);
    void setPianobookFolder (const juce::File& folder);
    juce::File getPianobookFolder() const;
    std::vector<PianobookEntry> getCatalogSnapshot() const;
    int getCatalogVersion() const noexcept { return catalogVersion.load (std::memory_order_acquire); }
    int findCatalogIndexByHint (const juce::String& hint) const;
    void queueWorldPianobooks (int worldIndex);
    void requestPianobookLoad (int bayIndex, const juce::File& file);
    void requestPianobookCatalogIndex (int bayIndex, int catalogIndex);
    void setJikaseiPreset (int bayIndex, int presetIndex);
    juce::String getBayPianobookName (int bayIndex) const;
    juce::String getBayPianobookPath (int bayIndex) const;
    bool isBayLoading (int bayIndex) const noexcept;

    // Multi-output real-time render
    void render (float* mainL, float* mainR,
                 const std::array<float*, 4>& stemL,
                 const std::array<float*, 4>& stemR,
                 const std::array<juce::MidiBuffer, 4>& partMidi,
                 int numSamples, double bpm,
                 const RackParams& params) noexcept;

    float bayPeak (int bayIndex) const noexcept;
    float masterPeakL() const noexcept { return meterPeakL.load (std::memory_order_relaxed); }
    float masterPeakR() const noexcept { return meterPeakR.load (std::memory_order_relaxed); }

private:
    void run() override;

    std::array<InstrumentBay, 4> bays;
    firmament::Engine firmament;

    std::array<std::vector<float>, 4> bayBufL, bayBufR;
    std::vector<float> sendBufL, sendBufR;
    double sr = 48000.0;
    float smoothMasterGain = 0.707f;
    float smoothReturn = 0.56f;

    std::atomic<float> meterPeakL { 0.0f };
    std::atomic<float> meterPeakR { 0.0f };

    // Background Pianobook loader state
    mutable std::mutex catalogMutex;
    juce::File libraryFolder;
    std::vector<PianobookEntry> catalog;
    std::atomic<int> catalogVersion { 0 };
    std::atomic<bool> scanRequested { false };
    std::atomic<bool> workerStarted { false };
    std::atomic<bool> defaultWorldQueued { false };
    std::atomic<bool> cancelRequested { false };
    std::mutex startMutex;

    struct LoadRequest {
        int bay = 0;
        juce::File file;
        juce::String hint;
    };
    mutable std::mutex queueMutex;
    std::vector<LoadRequest> loadQueue;
    std::array<juce::String, 4> loadedNames;
    std::array<juce::String, 4> loadedPaths;
    std::array<std::atomic<bool>, 4> loadingFlags { { false, false, false, false } };
};

} // namespace aether_ambient
