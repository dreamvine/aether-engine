#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace {

using namespace juce;

float loadF (const std::atomic<float>* p, float def) noexcept
{
    return p != nullptr ? p->load (std::memory_order_relaxed) : def;
}

std::unique_ptr<AudioParameterFloat> makePct (const String& id, const String& name, float def)
{
    return std::make_unique<AudioParameterFloat> (
        ParameterID { id, 1 }, name,
        NormalisableRange<float> (0.0f, 1.0f, 0.001f), def,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
            return String (roundToInt (v * 100.0f)) + "%";
        }));
}

StringArray makeFirmamentModeChoices()
{
    StringArray out;
    for (int i = 0; i < firmament::modeCount; ++i)
        out.add (firmament::modeNames[i]);
    return out;
}

} // namespace

//==============================================================================
AudioProcessor::BusesProperties AetherAmbientProcessor::makeBusProperties()
{
    return BusesProperties()
        .withOutput ("Main",       AudioChannelSet::stereo(), true)
        .withOutput ("L1 Bed",     AudioChannelSet::stereo(), true)
        .withOutput ("L2 Harmony", AudioChannelSet::stereo(), true)
        .withOutput ("L3 Motif",   AudioChannelSet::stereo(), true)
        .withOutput ("L4 Halo",    AudioChannelSet::stereo(), true);
}

bool AetherAmbientProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (! layouts.inputBuses.isEmpty() && ! layouts.getMainInputChannelSet().isDisabled())
        return false;
    if (layouts.outputBuses.isEmpty())
        return false;
    if (layouts.getMainOutputChannelSet() != AudioChannelSet::stereo())
        return false;
    for (int i = 1; i < layouts.outputBuses.size(); ++i) {
        const auto& set = layouts.outputBuses.getReference (i);
        if (set != AudioChannelSet::stereo() && ! set.isDisabled())
            return false;
    }
    return true;
}

AudioProcessorValueTreeState::ParameterLayout AetherAmbientProcessor::createParameterLayout()
{
    AudioProcessorValueTreeState::ParameterLayout layout;
    const auto& defW = aether_ambient::getWorldPreset (0); // 01 - Airports (Db maj9)

    // --- Header & Global Controls ---
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "profile", 1 }, "Profile",
        StringArray { "Eno", "Kankyo", "Budd", "Radigue" }, static_cast<int> (defW.profile)));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "mood", 1 }, "Mood",
        StringArray { "Calm", "Bright", "Contemplative" }, static_cast<int> (defW.mood)));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "rootNote", 1 }, "Root",
        StringArray { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" }, defW.rootPc));
    layout.add (std::make_unique<AudioParameterBool>   (ParameterID { "freeRun", 1 }, "Auto Play", false));
    layout.add (std::make_unique<AudioParameterBool>   (ParameterID { "primeLoops", 1 }, "Prime Loops", false));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "orbitMode", 1 }, "Orbit",
        StringArray { "Circle", "Figure-8", "Lissajous 2:3", "Drunk Walk", "Pendulum", "Drawn" },
        static_cast<int> (defW.orbitMode)));
    layout.add (makePct ("orbitDepth", "Orbit Depth", defW.orbitDepth));

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "arcMode", 1 }, "Arc Mode",
        StringArray { "Auto Arc", "Endless", "Day Mode", "Manual" }, 0));
    layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { "arcMinutes", 1 }, "Arc Length",
        NormalisableRange<float> (3.0f, 60.0f, 0.0f, 0.5f), 12.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " m"; })));
    layout.add (std::make_unique<AudioParameterBool>   (ParameterID { "splitStems", 1 }, "Split Stems", false));
    layout.add (makePct ("masterMix", "Master Space Mix", defW.firmReturn));
    layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { "masterGain", 1 }, "Master Gain",
        NormalisableRange<float> (-24.0f, 6.0f, 0.0f), -2.5f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; })));

    // --- 5 Master Macro Dials (Section 3 & 4) ---
    layout.add (makePct ("macroMa",      "Ma / Density",    defW.maDensity));
    layout.add (makePct ("macroDrift",   "Drift",           defW.drift));
    layout.add (makePct ("macroTapeAge", "Tape Age",        defW.tapeAge));
    layout.add (makePct ("macroSpace",   "Space / Shimmer", defW.spaceShimmer));
    layout.add (makePct ("macroArc",     "Arc Progress",    0.18f));

    // --- Shared Firmament Master Space ---
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "firmMode", 1 }, "Space Mode",
        makeFirmamentModeChoices(), defW.firmMode));
    layout.add (makePct ("firmDecay",   "Space Decay",   defW.firmDecay));
    layout.add (makePct ("firmShimmer", "Space Shimmer", defW.firmShimmer));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "firmFreeze", 1 }, "Space Freeze", false));

    // --- 4 Layers + Independent Per-Layer FX Strips ---
    const StringArray layerNames { "L1 Low", "L2 Bed", "L3 Motif", "L4 Halo" };
    const StringArray engineNames { "Pianobook", "Modern Pad", "6AM", "Jikasei", "MIDI Only" };
    const StringArray shimModes { "+12 st", "Dual +-12", "+7 Fifth", "-12 Sub" };
    const StringArray cloudPitches { "Unison", "+12 Air", "-12 Sub", "+7 Fifth" };

    for (int i = 0; i < 4; ++i) {
        const String p = "l" + String (i + 1) + "_";
        const String lbl = layerNames[i] + " ";
        const auto& sl = defW.layers[static_cast<size_t> (i)];

        layout.add (std::make_unique<AudioParameterBool>   (ParameterID { p + "mute", 1 },   lbl + "Mute", false));
        layout.add (std::make_unique<AudioParameterBool>   (ParameterID { p + "solo", 1 },   lbl + "Solo", false));
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { p + "engine", 1 }, lbl + "Engine", engineNames, static_cast<int> (sl.engine)));
        layout.add (std::make_unique<AudioParameterInt>    (ParameterID { p + "preset", 1 }, lbl + "Preset", 0, 29, sl.presetIndex));
        layout.add (makePct (p + "vol",  lbl + "Volume", sl.volume));
        layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { p + "pan", 1 },    lbl + "Pan",
            NormalisableRange<float> (-1.0f, 1.0f, 0.01f), sl.pan));
        layout.add (makePct (p + "send", lbl + "Space Send", sl.reverbSend));
        layout.add (std::make_unique<AudioParameterInt>    (ParameterID { p + "regLo", 1 },  lbl + "Low Note",  24, 96,  sl.loNote));
        layout.add (std::make_unique<AudioParameterInt>    (ParameterID { p + "regHi", 1 },  lbl + "High Note", 36, 108, sl.hiNote));

        // Tape Disintegration FX (Section 5 & 7 exact ranges)
        layout.add (std::make_unique<AudioParameterBool>  (ParameterID { p + "tapeOn", 1 },    lbl + "Tape On", sl.tapeOn));
        layout.add (makePct (p + "tapeMix", lbl + "Tape Mix", sl.tapeMix));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { p + "tapeDelay", 1 }, lbl + "Tape Delay",
            NormalisableRange<float> (2.5f, 16.0f, 0.0f, 0.5f), sl.tapeDelay,
            AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " s"; })));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { p + "tapeFb", 1 },    lbl + "Tape Decay",
            NormalisableRange<float> (0.88f, 1.0f, 0.0f), sl.tapeFb,
            AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
                return v >= 0.999f ? "FRZ" : (String (roundToInt (v * 100.0f)) + "%");
            })));

        // Eno/Lanois Shimmer FX (Section 6 & 7 exact ranges)
        layout.add (std::make_unique<AudioParameterBool>   (ParameterID { p + "shimOn", 1 },    lbl + "Shimmer On", sl.shimmerOn));
        layout.add (makePct (p + "shimMix", lbl + "Shimmer Mix", sl.shimMix));
        layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { p + "shimDecay", 1 }, lbl + "Shimmer Decay",
            NormalisableRange<float> (2.0f, 20.0f, 0.0f, 0.5f), sl.shimDecay,
            AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " s"; })));
        layout.add (std::make_unique<AudioParameterFloat>  (ParameterID { p + "shimFb", 1 },    lbl + "Shimmer Feedback",
            NormalisableRange<float> (0.0f, 0.85f, 0.0f), sl.shimFb,
            AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100.0f)) + "%"; })));
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { p + "shimMode", 1 },  lbl + "Shimmer Shift", shimModes, sl.shimMode));

        // Granular / Spectral Cloud FX
        layout.add (std::make_unique<AudioParameterBool>   (ParameterID { p + "cloudOn", 1 },     lbl + "Cloud On", sl.cloudOn));
        layout.add (makePct (p + "cloudMix", lbl + "Cloud Mix", sl.cloudMix));
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { p + "cloudPitch", 1 },  lbl + "Cloud Pitch", cloudPitches, sl.cloudPitch));
        layout.add (std::make_unique<AudioParameterBool>   (ParameterID { p + "cloudFreeze", 1 }, lbl + "Cloud Freeze", false));

        // Distance Filter FX
        layout.add (std::make_unique<AudioParameterBool>  (ParameterID { p + "filtOn", 1 }, lbl + "Filter On", sl.filterOn));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { p + "filtLp", 1 }, lbl + "Distance LP",
            NormalisableRange<float> (400.0f, 18000.0f, 0.0f, 0.35f), sl.filterLpHz,
            AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) {
                return v >= 1000.0f ? (String (v / 1000.0f, 1) + " kHz") : (String (roundToInt (v)) + " Hz");
            })));
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { p + "filtHp", 1 }, lbl + "Filter HP",
            NormalisableRange<float> (20.0f, 450.0f, 0.0f, 0.5f), sl.filterHpHz,
            AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " Hz"; })));
    }

    return layout;
}

//==============================================================================
AetherAmbientProcessor::AetherAmbientProcessor()
    : AudioProcessor (makeBusProperties()),
      apvts (*this, nullptr, "AetherAmbientV2State", createParameterLayout())
{
    pProfile    = apvts.getRawParameterValue ("profile");
    pMood       = apvts.getRawParameterValue ("mood");
    pRootNote   = apvts.getRawParameterValue ("rootNote");
    pFreeRun    = apvts.getRawParameterValue ("freeRun");
    pPrimeLoops = apvts.getRawParameterValue ("primeLoops");
    pOrbitMode  = apvts.getRawParameterValue ("orbitMode");
    pOrbitDepth = apvts.getRawParameterValue ("orbitDepth");
    pArcMode    = apvts.getRawParameterValue ("arcMode");
    pArcMinutes = apvts.getRawParameterValue ("arcMinutes");
    pSplitStems = apvts.getRawParameterValue ("splitStems");
    pMasterMix  = apvts.getRawParameterValue ("masterMix");
    pMasterGain = apvts.getRawParameterValue ("masterGain");

    pMacroMa      = apvts.getRawParameterValue ("macroMa");
    pMacroDrift   = apvts.getRawParameterValue ("macroDrift");
    pMacroTapeAge = apvts.getRawParameterValue ("macroTapeAge");
    pMacroSpace   = apvts.getRawParameterValue ("macroSpace");
    pMacroArc     = apvts.getRawParameterValue ("macroArc");

    pFirmMode    = apvts.getRawParameterValue ("firmMode");
    pFirmDecay   = apvts.getRawParameterValue ("firmDecay");
    pFirmShimmer = apvts.getRawParameterValue ("firmShimmer");
    pFirmFreeze  = apvts.getRawParameterValue ("firmFreeze");

    for (size_t i = 0; i < 4; ++i) {
        const String p = "l" + String (static_cast<int> (i + 1)) + "_";
        auto& c = lp[i];
        c.mute        = apvts.getRawParameterValue (p + "mute");
        c.solo        = apvts.getRawParameterValue (p + "solo");
        c.engine      = apvts.getRawParameterValue (p + "engine");
        c.preset      = apvts.getRawParameterValue (p + "preset");
        c.vol         = apvts.getRawParameterValue (p + "vol");
        c.pan         = apvts.getRawParameterValue (p + "pan");
        c.send        = apvts.getRawParameterValue (p + "send");
        c.regLo       = apvts.getRawParameterValue (p + "regLo");
        c.regHi       = apvts.getRawParameterValue (p + "regHi");
        c.tapeOn      = apvts.getRawParameterValue (p + "tapeOn");
        c.tapeMix     = apvts.getRawParameterValue (p + "tapeMix");
        c.tapeDelay   = apvts.getRawParameterValue (p + "tapeDelay");
        c.tapeFb      = apvts.getRawParameterValue (p + "tapeFb");
        c.shimOn      = apvts.getRawParameterValue (p + "shimOn");
        c.shimMix     = apvts.getRawParameterValue (p + "shimMix");
        c.shimDecay   = apvts.getRawParameterValue (p + "shimDecay");
        c.shimFb      = apvts.getRawParameterValue (p + "shimFb");
        c.shimMode    = apvts.getRawParameterValue (p + "shimMode");
        c.cloudOn     = apvts.getRawParameterValue (p + "cloudOn");
        c.cloudMix    = apvts.getRawParameterValue (p + "cloudMix");
        c.cloudPitch  = apvts.getRawParameterValue (p + "cloudPitch");
        c.cloudFreeze = apvts.getRawParameterValue (p + "cloudFreeze");
        c.filtOn      = apvts.getRawParameterValue (p + "filtOn");
        c.filtLp      = apvts.getRawParameterValue (p + "filtLp");
        c.filtHp      = apvts.getRawParameterValue (p + "filtHp");
    }

    if (wrapperType == wrapperType_Standalone) {
        if (auto* p = apvts.getParameter ("freeRun"))
            p->setValue (1.0f); // Auto-play immediately in Standalone without host notification
    }

    // Zero host notifications & zero disk I/O in constructor!
    if (MessageManager::getInstanceWithoutCreating() != nullptr)
        startTimerHz (12);
}

AetherAmbientProcessor::~AetherAmbientProcessor()
{
    stopTimer();
    virtualMidiRouter.setEnabled (false);
}

void AetherAmbientProcessor::timerCallback()
{
    rollingCapture.drainFromFifo (captureFifo);

    for (int i = 0; i < 4; ++i) {
        const auto rackPath = rack.getBayPianobookPath (i);
        if (rackPath.isNotEmpty()) {
            std::lock_guard lock (pathMutex);
            if (layerPianobookPaths[static_cast<size_t> (i)].isEmpty())
                layerPianobookPaths[static_cast<size_t> (i)] = rackPath;
        }

        const int eng = static_cast<int> (std::lround (loadF (lp[static_cast<size_t> (i)].engine, 1.0f)));
        const int pr  = static_cast<int> (std::lround (loadF (lp[static_cast<size_t> (i)].preset, 0.0f)));
        if (eng == static_cast<int> (aether_ambient::BayEngine::Jikasei)
            && lastPreparedJikaseiPreset[static_cast<size_t> (i)] != pr)
        {
            rack.setJikaseiPreset (i, pr);
            lastPreparedJikaseiPreset[static_cast<size_t> (i)] = pr;
        }
    }
}

void AetherAmbientProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sampleRateHz = sampleRate > 1000.0 ? sampleRate : 48000.0;
    captureFifo.reset();
    genEngine.prepare (sampleRateHz);
    rack.prepare (sampleRateHz, samplesPerBlock);
    rack.ensureBackgroundReady (true);
}

void AetherAmbientProcessor::releaseResources()
{
    genEngine.resetPlayback();
    rack.reset();
}

aether_ambient::GenerativeParams AetherAmbientProcessor::snapshotGenerativeParams() const noexcept
{
    aether_ambient::GenerativeParams g;
    g.profile       = static_cast<aether_ambient::AmbientProfile> (static_cast<int> (std::lround (loadF (pProfile, 0.0f))));
    g.mood          = static_cast<aether_ambient::AmbientMood>    (static_cast<int> (std::lround (loadF (pMood, 0.0f))));
    g.rootPc        = static_cast<int> (std::lround (loadF (pRootNote, 1.0f)));
    g.freeRun       = loadF (pFreeRun, 0.0f) >= 0.5f;
    g.usePrimeLoops = loadF (pPrimeLoops, 0.0f) >= 0.5f;

    g.maDensity     = loadF (pMacroMa, 0.44f);
    g.drift         = loadF (pMacroDrift, 0.36f);
    g.tapeAge       = loadF (pMacroTapeAge, 0.22f);
    g.spaceShimmer  = loadF (pMacroSpace, 0.58f);
    g.manualArc     = loadF (pMacroArc, 0.20f);

    g.arcMode       = static_cast<aether_ambient::ArcMode> (static_cast<int> (std::lround (loadF (pArcMode, 0.0f))));
    g.arcMinutes    = loadF (pArcMinutes, 12.0f);

    g.orbitMode     = static_cast<aether_ambient::OrbitMode> (static_cast<int> (std::lround (loadF (pOrbitMode, 1.0f))));
    g.orbitDepth    = loadF (pOrbitDepth, 0.52f);
    g.manualOrbit   = manualOrbitActive.load (std::memory_order_relaxed);
    g.manualOrbitX  = manualOrbitX.load (std::memory_order_relaxed);
    g.manualOrbitY  = manualOrbitY.load (std::memory_order_relaxed);

    for (size_t i = 0; i < 4; ++i) {
        g.layerEnabled[i] = true; // Silent/muted layers keep generating cleanly per Section 4!
        const int lo = static_cast<int> (std::lround (loadF (lp[i].regLo, 48.0f)));
        const int hi = static_cast<int> (std::lround (loadF (lp[i].regHi, 72.0f)));
        g.registers[i] = { std::min (lo, hi - 4), std::max (hi, lo + 4) };
    }
    return g;
}

aether_ambient::RackParams AetherAmbientProcessor::snapshotRackParams (
    const std::array<float, 4>& orbitArcGains,
    float tapeAgeArcBonus) const noexcept
{
    aether_ambient::RackParams r;
    const float macroAge   = std::clamp (loadF (pMacroTapeAge, 0.22f) + tapeAgeArcBonus, 0.0f, 1.0f);
    const float macroSpace = std::clamp (loadF (pMacroSpace, 0.58f), 0.0f, 1.0f);
    const float masterMix  = std::clamp (loadF (pMasterMix, 0.56f), 0.0f, 1.0f);

    bool anySolo = false;
    for (size_t i = 0; i < 4; ++i)
        if (loadF (lp[i].solo, 0.0f) >= 0.5f)
            anySolo = true;

    for (size_t i = 0; i < 4; ++i) {
        auto& b = r.bays[i];
        const auto& c = lp[i];
        b.engine       = static_cast<aether_ambient::BayEngine> (static_cast<int> (std::lround (loadF (c.engine, 1.0f))));
        b.presetIndex  = static_cast<int> (std::lround (loadF (c.preset, 0.0f)));
        b.volume       = loadF (c.vol, 0.78f);
        b.pan          = loadF (c.pan, 0.0f);
        b.reverbSend   = loadF (c.send, 0.42f);
        b.tone         = 0.92f;
        b.orbitArcGain = orbitArcGains[i];

        const bool muted = loadF (c.mute, 0.0f) >= 0.5f;
        const bool solo  = loadF (c.solo, 0.0f) >= 0.5f;
        b.muted = muted || (anySolo && ! solo);

        // Per-Layer Tape Disintegration FX (modulated cleanly by Tape Age macro!)
        b.fx.tape.enabled        = loadF (c.tapeOn, 0.0f) >= 0.5f;
        b.fx.tape.mix            = loadF (c.tapeMix, 0.34f);
        b.fx.tape.delayTimeSec   = loadF (c.tapeDelay, 6.0f);
        b.fx.tape.feedback       = loadF (c.tapeFb, 0.94f);
        b.fx.tape.tapeAgeMacro   = macroAge;

        // Per-Layer Shimmer FX (modulated cleanly by Space/Shimmer macro!)
        b.fx.shimmer.enabled         = loadF (c.shimOn, 0.0f) >= 0.5f;
        b.fx.shimmer.mix             = loadF (c.shimMix, 0.34f) * (0.45f + 0.75f * macroSpace);
        b.fx.shimmer.decaySec        = std::clamp (loadF (c.shimDecay, 8.0f) * (0.55f + 0.85f * macroSpace), 2.0f, 20.0f);
        b.fx.shimmer.shimmerFeedback = std::clamp (loadF (c.shimFb, 0.52f) * (0.40f + 0.85f * macroSpace), 0.0f, 0.85f);
        b.fx.shimmer.preDelayMs      = 20.0f + 70.0f * macroSpace;
        b.fx.shimmer.mode            = static_cast<aether_ambient::ShimmerShiftMode> (static_cast<int> (std::lround (loadF (c.shimMode, 0.0f))));

        // Per-Layer Granular Cloud FX
        b.fx.cloud.enabled   = loadF (c.cloudOn, 0.0f) >= 0.5f;
        b.fx.cloud.mix       = loadF (c.cloudMix, 0.28f);
        b.fx.cloud.pitchMode = static_cast<int> (std::lround (loadF (c.cloudPitch, 0.0f)));
        b.fx.cloud.freeze    = loadF (c.cloudFreeze, 0.0f) >= 0.5f;

        // Per-Layer Distance Filter FX (subtle warmth darkening from Tape Age macro)
        b.fx.filter.enabled    = loadF (c.filtOn, 1.0f) >= 0.5f;
        b.fx.filter.lowPassHz  = std::clamp (loadF (c.filtLp, 12000.0f) * (1.0f - 0.35f * macroAge), 400.0f, 18000.0f);
        b.fx.filter.highPassHz = loadF (c.filtHp, 35.0f);
        b.fx.filter.width      = 1.05f;
    }

    // Shared Firmament Master Space Bus
    r.firmament.mode        = static_cast<int> (std::lround (loadF (pFirmMode, 1.0f)));
    r.firmament.delayMs     = 180.0f + 280.0f * macroSpace;
    r.firmament.feedback    = std::clamp (loadF (pFirmDecay, 0.84f) * (0.65f + 0.42f * macroSpace), 0.35f, 0.96f);
    r.firmament.warp        = 0.42f + 0.28f * macroSpace;
    r.firmament.shimmer     = std::clamp (loadF (pFirmShimmer, 0.22f) * (0.45f + 0.90f * macroSpace), 0.0f, 0.85f);
    r.firmament.returnLevel = std::clamp (masterMix * (0.45f + 0.75f * macroSpace), 0.0f, 1.0f);
    r.firmament.freeze      = loadF (pFirmFreeze, 0.0f) >= 0.5f;

    r.masterGainDb = loadF (pMasterGain, -2.5f);
    r.splitStems   = loadF (pSplitStems, 0.0f) >= 0.5f;
    return r;
}

void AetherAmbientProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midiMessages)
{
    ScopedNoDenormals noDenormals;
    const auto tStart = std::chrono::steady_clock::now();

    buffer.clear();
    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    bool hostPlaying = false;
    double hostBpm = 60.0;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            hostPlaying = pos->getIsPlaying();
            if (const auto b = pos->getBpm()) hostBpm = *b;
        }
    }

    const auto genParams = snapshotGenerativeParams();
    aether::MidiCaptureFifo* liveFifo = virtualMidiRouter.isEnabled() ? &virtualMidiRouter.getFifo() : nullptr;

    std::array<MidiBuffer, 4> partMidi;
    std::array<float, 4> orbitArcGains {{ 1.0f, 1.0f, 1.0f, 1.0f }};
    genEngine.processBlock (partMidi, orbitArcGains, midiMessages, numSamples,
                            hostPlaying, hostBpm, genParams, telemetry, captureFifo, liveFifo);
    midiMessages.clear();

    auto mainBus = getBusBuffer (buffer, false, 0);
    if (mainBus.getNumChannels() < 2)
        return;

    std::array<float*, 4> stemL { nullptr, nullptr, nullptr, nullptr };
    std::array<float*, 4> stemR { nullptr, nullptr, nullptr, nullptr };
    const int totalOutBuses = getBusCount (false);
    for (int b = 0; b < 4; ++b) {
        const int busIdx = b + 1;
        if (busIdx < totalOutBuses && getBus (false, busIdx)->isEnabled()) {
            auto sb = getBusBuffer (buffer, false, busIdx);
            if (sb.getNumChannels() >= 2) {
                stemL[static_cast<size_t> (b)] = sb.getWritePointer (0);
                stemR[static_cast<size_t> (b)] = sb.getWritePointer (1);
            }
        }
    }

    const float tapeAgeBonus = telemetry.tapeAgeBonus.load (std::memory_order_relaxed);
    const auto rackParams = snapshotRackParams (orbitArcGains, tapeAgeBonus);
    rack.render (mainBus.getWritePointer (0), mainBus.getWritePointer (1),
                 stemL, stemR, partMidi, numSamples, hostBpm, rackParams);

    const double elapsedSec = std::chrono::duration<double> (std::chrono::steady_clock::now() - tStart).count();
    const double budgetSec = static_cast<double> (numSamples) / std::max (8000.0, sampleRateHz);
    const float instPct = static_cast<float> (std::clamp (100.0 * elapsedSec / budgetSec, 0.0, 200.0));
    const float prev = cpuLoadPct.load (std::memory_order_relaxed);
    cpuLoadPct.store (prev * 0.90f + instPct * 0.10f, std::memory_order_relaxed);
}

//==============================================================================
void AetherAmbientProcessor::setParamPlain (const char* id, float plainVal)
{
    if (auto* p = apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (plainVal));
}

void AetherAmbientProcessor::setParamPlain (const String& id, float plainVal)
{
    if (auto* p = apvts.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (plainVal));
}

void AetherAmbientProcessor::pushUndoSnapshot()
{
    std::lock_guard lock (undoMutex);
    undoStack.push_back (apvts.copyState());
    while (undoStack.size() > kMaxUndo)
        undoStack.pop_front();
}

bool AetherAmbientProcessor::canUndo() const noexcept
{
    std::lock_guard lock (undoMutex);
    return ! undoStack.empty();
}

void AetherAmbientProcessor::performUndo()
{
    ValueTree prev;
    {
        std::lock_guard lock (undoMutex);
        if (undoStack.empty()) return;
        prev = undoStack.back();
        undoStack.pop_back();
    }
    apvts.replaceState (prev);
}

void AetherAmbientProcessor::setManualOrbitOverride (bool active, float x01, float y01) noexcept
{
    manualOrbitX.store (std::clamp (x01, 0.0f, 1.0f), std::memory_order_relaxed);
    manualOrbitY.store (std::clamp (y01, 0.0f, 1.0f), std::memory_order_relaxed);
    manualOrbitActive.store (active, std::memory_order_relaxed);
}

void AetherAmbientProcessor::setDrawnOrbitPoints (const std::vector<aether_ambient::DrawnOrbitPath::Pt>& pts)
{
    genEngine.getDrawnOrbit().setPoints (pts);
    setParamPlain ("orbitMode", static_cast<float> (static_cast<int> (aether_ambient::OrbitMode::Drawn)));
}

void AetherAmbientProcessor::loadWorldPreset (int worldIndex, bool pushUndoState)
{
    const int idx = std::clamp (worldIndex, 0, aether_ambient::kNumWorldPresets - 1);
    if (pushUndoState)
        pushUndoSnapshot();

    currentProgram.store (idx);
    const auto& w = aether_ambient::getWorldPreset (idx);

    if (! locks.harmony) {
        setParamPlain ("profile",  static_cast<float> (static_cast<int> (w.profile)));
        setParamPlain ("mood",     static_cast<float> (static_cast<int> (w.mood)));
        setParamPlain ("rootNote", static_cast<float> (w.rootPc));
    }
    if (! locks.motion) {
        setParamPlain ("orbitMode",  static_cast<float> (static_cast<int> (w.orbitMode)));
        setParamPlain ("orbitDepth", w.orbitDepth);
    }

    if (! locks.macro[0]) setParamPlain ("macroMa",      w.maDensity);
    if (! locks.macro[1]) setParamPlain ("macroDrift",   w.drift);
    if (! locks.macro[2]) setParamPlain ("macroTapeAge", w.tapeAge);
    if (! locks.macro[3]) setParamPlain ("macroSpace",   w.spaceShimmer);

    if (! locks.mix)
        setParamPlain ("masterMix", w.firmReturn);

    setParamPlain ("firmMode",    static_cast<float> (w.firmMode));
    setParamPlain ("firmDecay",   w.firmDecay);
    setParamPlain ("firmShimmer", w.firmShimmer);

    for (int i = 0; i < 4; ++i) {
        if (locks.layer[static_cast<size_t> (i)])
            continue;
        const String p = "l" + String (i + 1) + "_";
        const auto& sl = w.layers[static_cast<size_t> (i)];
        setParamPlain (p + "mute",   0.0f);
        setParamPlain (p + "solo",   0.0f);
        setParamPlain (p + "engine", static_cast<float> (static_cast<int> (sl.engine)));
        setParamPlain (p + "preset", static_cast<float> (sl.presetIndex));
        setParamPlain (p + "vol",    sl.volume);
        setParamPlain (p + "pan",    sl.pan);
        setParamPlain (p + "send",   sl.reverbSend);
        setParamPlain (p + "regLo",  static_cast<float> (sl.loNote));
        setParamPlain (p + "regHi",  static_cast<float> (sl.hiNote));

        if (! locks.fxPill[static_cast<size_t> (i)][0]) {
            setParamPlain (p + "tapeOn",    sl.tapeOn ? 1.0f : 0.0f);
            setParamPlain (p + "tapeMix",   sl.tapeMix);
            setParamPlain (p + "tapeDelay", sl.tapeDelay);
            setParamPlain (p + "tapeFb",    sl.tapeFb);
        }
        if (! locks.fxPill[static_cast<size_t> (i)][1]) {
            setParamPlain (p + "shimOn",    sl.shimmerOn ? 1.0f : 0.0f);
            setParamPlain (p + "shimMix",   sl.shimMix);
            setParamPlain (p + "shimDecay", sl.shimDecay);
            setParamPlain (p + "shimFb",    sl.shimFb);
            setParamPlain (p + "shimMode",  static_cast<float> (sl.shimMode));
        }
        if (! locks.fxPill[static_cast<size_t> (i)][2]) {
            setParamPlain (p + "cloudOn",    sl.cloudOn ? 1.0f : 0.0f);
            setParamPlain (p + "cloudMix",   sl.cloudMix);
            setParamPlain (p + "cloudPitch", static_cast<float> (sl.cloudPitch));
            setParamPlain (p + "cloudFreeze", 0.0f);
        }
        if (! locks.fxPill[static_cast<size_t> (i)][3]) {
            setParamPlain (p + "filtOn", sl.filterOn ? 1.0f : 0.0f);
            setParamPlain (p + "filtLp", sl.filterLpHz);
            setParamPlain (p + "filtHp", sl.filterHpHz);
        }

        if (sl.engine == aether_ambient::BayEngine::Pianobook && sl.pianobookHint[0] != '\0') {
            std::lock_guard lock (pathMutex);
            layerPianobookPaths[static_cast<size_t> (i)] = {};
        } else if (sl.engine == aether_ambient::BayEngine::Jikasei) {
            lastPreparedJikaseiPreset[static_cast<size_t> (i)] = -1;
        }
    }

    rack.reset();
    rack.queueWorldPianobooks (idx);
    genEngine.reseed (w.seed);
}

void AetherAmbientProcessor::applyProfileDefault (aether_ambient::AmbientProfile profile)
{
    loadWorldPreset (aether_ambient::defaultWorldIndexForProfile (profile), true);
}

// Section 3: Mutate +-15% — unlocked continuous p' = clamp(p + U(-0.15, 0.15)); discrete steps with p = 0.15
void AetherAmbientProcessor::mutate15Percent()
{
    pushUndoSnapshot();
    auto& rng = Random::getSystemRandom();

    auto mutateNorm = [&] (const String& id) {
        if (auto* p = apvts.getParameter (id)) {
            const float cur = p->getValue();
            const float delta = (rng.nextFloat() * 2.0f - 1.0f) * 0.15f;
            p->setValueNotifyingHost (std::clamp (cur + delta, 0.0f, 1.0f));
        }
    };

    if (! locks.macro[0]) mutateNorm ("macroMa");
    if (! locks.macro[1]) mutateNorm ("macroDrift");
    if (! locks.macro[2]) mutateNorm ("macroTapeAge");
    if (! locks.macro[3]) mutateNorm ("macroSpace");
    if (! locks.motion)   mutateNorm ("orbitDepth");
    if (! locks.mix)      mutateNorm ("masterMix");

    for (int i = 0; i < 4; ++i) {
        if (locks.layer[static_cast<size_t> (i)]) continue;
        const String p = "l" + String (i + 1) + "_";
        mutateNorm (p + "vol");
        mutateNorm (p + "pan");
        mutateNorm (p + "send");
        if (! locks.fxPill[static_cast<size_t> (i)][0]) {
            mutateNorm (p + "tapeMix");
            mutateNorm (p + "tapeDelay");
            mutateNorm (p + "tapeFb");
        }
        if (! locks.fxPill[static_cast<size_t> (i)][1]) {
            mutateNorm (p + "shimMix");
            mutateNorm (p + "shimDecay");
            mutateNorm (p + "shimFb");
        }
        if (! locks.fxPill[static_cast<size_t> (i)][2]) {
            mutateNorm (p + "cloudMix");
        }
        if (! locks.fxPill[static_cast<size_t> (i)][3]) {
            mutateNorm (p + "filtLp");
        }
        // Discrete preset step with p = 0.15
        if (rng.nextFloat() < 0.15f) {
            const int eng = static_cast<int> (std::lround (loadF (lp[static_cast<size_t> (i)].engine, 1.0f)));
            if (eng >= 1 && eng <= 3) {
                const int maxP = (eng == 1) ? aether_ambient::ModernPadAdapter::numPresets()
                               : (eng == 2) ? aether_ambient::SixAmAdapter::numPresets()
                                            : aether_ambient::JikaseiAdapter::numPresets();
                const int cur = static_cast<int> (std::lround (loadF (lp[static_cast<size_t> (i)].preset, 0.0f)));
                const int nxt = std::clamp (cur + (rng.nextBool() ? 1 : -1), 0, std::max (0, maxP - 1));
                setParamPlain (p + "preset", static_cast<float> (nxt));
            }
        }
    }
    genEngine.reseed (static_cast<uint64_t> (rng.nextInt64()));
}

// Section 3: Domain-scoped musical Randomize (Sources / Motion / FX / All) respecting Locks & Mood!
void AetherAmbientProcessor::randomizeDomain (RandomDomain domain)
{
    pushUndoSnapshot();
    auto& rng = Random::getSystemRandom();
    auto randRange = [&] (float lo, float hi) { return lo + rng.nextFloat() * (hi - lo); };

    const bool doSources = (domain == RandomDomain::All || domain == RandomDomain::Sources);
    const bool doMotion  = (domain == RandomDomain::All || domain == RandomDomain::Motion);
    const bool doFx      = (domain == RandomDomain::All || domain == RandomDomain::FX);

    if (doMotion && ! locks.motion) {
        setParamPlain ("orbitMode",  static_cast<float> (rng.nextInt (5))); // Circle..Pendulum
        setParamPlain ("orbitDepth", randRange (0.35f, 0.72f));
        if (! locks.macro[0]) setParamPlain ("macroMa",    randRange (0.28f, 0.56f));
        if (! locks.macro[1]) setParamPlain ("macroDrift", randRange (0.25f, 0.65f));
    }

    if (doMotion && ! locks.harmony) {
        static constexpr int kMusicalRoots[6] = { 0, 1, 2, 5, 7, 9 }; // C, Db, D, F, G, A
        setParamPlain ("rootNote", static_cast<float> (kMusicalRoots[rng.nextInt (6)]));
    }

    const auto cat = rack.getCatalogSnapshot();
    for (int i = 0; i < 4; ++i) {
        if (locks.layer[static_cast<size_t> (i)]) continue;
        const String p = "l" + String (i + 1) + "_";

        if (doSources) {
            // Pick musical source per role (L1 favors pads/Jikasei; L2/L3 favor Pianobook/pads; L4 favors airy 6AM/Jikasei/PB)
            int eng = 1;
            if (i == 0) eng = rng.nextBool() ? 1 : (rng.nextBool() ? 2 : 3);
            else if (i == 1 || i == 2) eng = (! cat.empty() && rng.nextFloat() < 0.65f) ? 0 : (1 + rng.nextInt (2));
            else eng = rng.nextBool() ? 2 : (rng.nextBool() ? 3 : 1);

            setParamPlain (p + "engine", static_cast<float> (eng));
            if (eng == 0 && ! cat.empty()) {
                selectPianobookForLayer (i, rng.nextInt (static_cast<int> (cat.size())));
            } else {
                const int maxP = (eng == 1) ? aether_ambient::ModernPadAdapter::numPresets()
                               : (eng == 2) ? aether_ambient::SixAmAdapter::numPresets()
                                            : aether_ambient::JikaseiAdapter::numPresets();
                setParamPlain (p + "preset", static_cast<float> (rng.nextInt (std::max (1, maxP))));
            }
            setParamPlain (p + "vol",  i == 3 ? randRange (0.45f, 0.66f) : randRange (0.68f, 0.86f));
            setParamPlain (p + "pan",  i == 0 ? 0.0f : randRange (-0.28f, 0.28f));
        }

        if (doFx) {
            if (! locks.fxPill[static_cast<size_t> (i)][0]) {
                const bool on = rng.nextFloat() < 0.55f;
                setParamPlain (p + "tapeOn",    on ? 1.0f : 0.0f);
                setParamPlain (p + "tapeMix",   randRange (0.22f, 0.48f));
                setParamPlain (p + "tapeDelay", randRange (4.0f, 10.5f));
                setParamPlain (p + "tapeFb",    randRange (0.91f, 0.965f));
            }
            if (! locks.fxPill[static_cast<size_t> (i)][1]) {
                const bool on = (i >= 2) ? (rng.nextFloat() < 0.68f) : (rng.nextFloat() < 0.35f);
                setParamPlain (p + "shimOn",    on ? 1.0f : 0.0f);
                setParamPlain (p + "shimMix",   randRange (0.22f, 0.46f));
                setParamPlain (p + "shimDecay", randRange (6.0f, 14.0f));
                setParamPlain (p + "shimFb",    randRange (0.38f, 0.62f));
                setParamPlain (p + "shimMode",  static_cast<float> (i == 0 ? 3 : rng.nextInt (3)));
            }
            if (! locks.fxPill[static_cast<size_t> (i)][2]) {
                const bool on = (i == 3) ? (rng.nextFloat() < 0.72f) : (rng.nextFloat() < 0.28f);
                setParamPlain (p + "cloudOn",    on ? 1.0f : 0.0f);
                setParamPlain (p + "cloudMix",   randRange (0.22f, 0.42f));
                setParamPlain (p + "cloudPitch", static_cast<float> (rng.nextInt (2)));
            }
            if (! locks.fxPill[static_cast<size_t> (i)][3]) {
                setParamPlain (p + "filtOn", 1.0f);
                setParamPlain (p + "filtLp", i == 0 ? randRange (3500.0f, 6800.0f) : randRange (6200.0f, 13500.0f));
            }
            setParamPlain (p + "send", randRange (0.32f, 0.62f));
        }
    }

    if (doFx) {
        if (! locks.macro[2]) setParamPlain ("macroTapeAge", randRange (0.14f, 0.56f));
        if (! locks.macro[3]) setParamPlain ("macroSpace",   randRange (0.45f, 0.76f));
        if (! locks.mix)      setParamPlain ("masterMix",    randRange (0.44f, 0.68f));
        setParamPlain ("firmMode", static_cast<float> (rng.nextInt (firmament::modeCount)));
    }

    genEngine.reseed (static_cast<uint64_t> (rng.nextInt64()));
}

void AetherAmbientProcessor::triggerNewPiece()
{
    genEngine.reseed (static_cast<uint64_t> (Random::getSystemRandom().nextInt64()));
    genEngine.restartArc();
}

void AetherAmbientProcessor::triggerPanic() noexcept
{
    genEngine.requestPanic();
    rack.reset();
}

void AetherAmbientProcessor::selectPianobookForLayer (int layerIdx, int catalogIndex)
{
    if (layerIdx < 0 || layerIdx >= 4) return;
    const auto cat = rack.getCatalogSnapshot();
    if (catalogIndex >= 0 && catalogIndex < static_cast<int> (cat.size())) {
        const File f (cat[static_cast<size_t> (catalogIndex)].filePath);
        if (f.existsAsFile()) {
            {
                std::lock_guard lock (pathMutex);
                layerPianobookPaths[static_cast<size_t> (layerIdx)] = f.getFullPathName();
            }
            rack.requestPianobookLoad (layerIdx, f);
        }
    }
}

void AetherAmbientProcessor::loadCustomPianobookFile (int layerIdx, const File& file)
{
    if (layerIdx < 0 || layerIdx >= 4 || ! file.existsAsFile()) return;
    {
        std::lock_guard lock (pathMutex);
        layerPianobookPaths[static_cast<size_t> (layerIdx)] = file.getFullPathName();
    }
    setParamPlain ("l" + String (layerIdx + 1) + "_engine", 0.0f);
    rack.requestPianobookLoad (layerIdx, file);
}

String AetherAmbientProcessor::getLayerPianobookPath (int layerIdx) const
{
    if (layerIdx < 0 || layerIdx >= 4) return {};
    std::lock_guard lock (pathMutex);
    return layerPianobookPaths[static_cast<size_t> (layerIdx)];
}

void AetherAmbientProcessor::setVirtualMidiPortsEnabled (bool enabled)
{
    virtualMidiRouter.setEnabled (enabled);
}

//==============================================================================
int AetherAmbientProcessor::getNumPrograms() { return aether_ambient::kNumWorldPresets; }

const String AetherAmbientProcessor::getProgramName (int index)
{
    if (index < 0 || index >= aether_ambient::kNumWorldPresets) return {};
    return aether_ambient::getWorldPreset (index).name;
}

void AetherAmbientProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= aether_ambient::kNumWorldPresets) return;
    loadWorldPreset (index, false);
}

AudioProcessorEditor* AetherAmbientProcessor::createEditor()
{
    return new AetherAmbientEditor (*this);
}

void AetherAmbientProcessor::getStateInformation (MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("program", currentProgram.load(), nullptr);
    state.setProperty ("seed", String (static_cast<int64> (telemetry.activeSeed.load (std::memory_order_relaxed))), nullptr);
    state.setProperty ("pbFolder", rack.getPianobookFolder().getFullPathName(), nullptr);
    {
        std::lock_guard lock (pathMutex);
        for (size_t i = 0; i < 4; ++i)
            state.setProperty ("pbPath" + String (static_cast<int> (i + 1)), layerPianobookPaths[i], nullptr);
    }
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void AetherAmbientProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes)) {
        if (! xml->hasTagName (apvts.state.getType()))
            return;
        auto restored = ValueTree::fromXml (*xml);
        const int prog = std::clamp (static_cast<int> (restored.getProperty ("program", 0)), 0, getNumPrograms() - 1);
        const String folder = restored.getProperty ("pbFolder", "").toString();
        if (folder.isNotEmpty() && File (folder).isDirectory())
            rack.setPianobookFolder (File (folder));

        apvts.replaceState (restored);
        currentProgram.store (prog);

        const uint64_t seed = static_cast<uint64_t> (restored.getProperty ("seed", "0").toString().getLargeIntValue());
        if (seed != 0)
            genEngine.reseed (seed);

        for (int i = 0; i < 4; ++i) {
            const String p = restored.getProperty ("pbPath" + String (i + 1), "").toString();
            if (p.isNotEmpty() && File (p).existsAsFile()) {
                {
                    std::lock_guard lock (pathMutex);
                    layerPianobookPaths[static_cast<size_t> (i)] = p;
                }
                rack.requestPianobookLoad (i, File (p));
            }
        }
    }
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AetherAmbientProcessor();
}
