#pragma once

#include "PluginProcessor.h"
#include <array>
#include <deque>
#include <memory>
#include <vector>

class AetherAmbientEditor final : public juce::AudioProcessorEditor,
                                  public juce::FileDragAndDropTarget,
                                  private juce::Timer
{
public:
    explicit AetherAmbientEditor (AetherAmbientProcessor&);
    ~AetherAmbientEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

private:
    class AmbientLookAndFeel;

    // Interactive 2D Orbit Canvas (4 corners = L1..L4, 8s trail, note rings, drawn Catmull-Rom path, Arc ribbon)
    class OrbitCanvas final : public juce::Component
    {
    public:
        explicit OrbitCanvas (AetherAmbientProcessor& p);
        void tick30Hz();
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        struct TrailPt { float x = 0.5f, y = 0.5f; };
        struct NoteRing { int layer = 0; float radius = 0.0f; float maxRadius = 40.0f; float alpha = 1.0f; };

        juce::Rectangle<float> squareArea() const noexcept;
        juce::Rectangle<float> arcRibbonArea() const noexcept;
        bool isDrawMode() const noexcept;

        AetherAmbientProcessor& proc;
        static constexpr size_t kTrailCap = 240; // 8 s @ 30 fps
        std::deque<TrailPt> trail;
        std::vector<NoteRing> rings;
        std::array<uint32_t, 4> lastSerials {{ 0, 0, 0, 0 }};

        bool draggingNode = false;
        bool drawingPath  = false;
        bool scrubbingArc = false;
        std::vector<aether_ambient::DrawnOrbitPath::Pt> drawScratch;
    };

    // Draggable 4-Track MIDI Capture Tile for Logic Pro Arrange
    class MidiDragTile final : public juce::Component
    {
    public:
        explicit MidiDragTile (AetherAmbientProcessor& p) : proc (p) {}
        void paint (juce::Graphics&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override { dragStarted = false; }
    private:
        AetherAmbientProcessor& proc;
        bool dragStarted = false;
    };

    enum class DrawerTab : int { LayerFX = 0, StudioMidi = 1 };

    struct LayerCardUI {
        juce::ToggleButton muteBtn { "M" };
        juce::ToggleButton soloBtn { "S" };
        juce::TextButton   lockBtn { "L" };
        std::array<juce::TextButton, 4> fxPills {
            juce::TextButton { "Tape" },
            juce::TextButton { "Shim" },
            juce::TextButton { "Cloud" },
            juce::TextButton { "Filt" }
        };
    };

    using SliderAttach = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttach  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttach = juce::AudioProcessorValueTreeState::ButtonAttachment;

    void setupKnob (juce::Slider& s, const juce::String& tip, juce::Colour accent, bool small = false);
    void selectLayerAndFx (int layerIdx, int fxPillIdx);
    void setDrawerTab (DrawerTab tab);
    void rebindDrawerForSelectedLayer();
    void refreshDrawerPatchList();
    void syncProfileButtons();
    void syncOrbitButtons();
    void openPianobookFolderChooser();
    void openPianobookFileChooser (int layerIdx);
    void timerCallback() override;

    AetherAmbientProcessor& processor;
    std::unique_ptr<AmbientLookAndFeel> skin;
    std::vector<aether_ambient::PianobookEntry> cachedCatalog;
    int lastCatalogVersion = -1;

    // Header (48 px)
    juce::TextButton prevPresetBtn { "<" }, nextPresetBtn { ">" };
    juce::ComboBox   presetBox;
    std::array<juce::TextButton, 4> profileBtns {
        juce::TextButton { "Eno" },
        juce::TextButton { "Kankyo" },
        juce::TextButton { "Budd" },
        juce::TextButton { "Radigue" }
    };
    juce::ComboBox   moodBox;
    juce::TextButton mutateBtn { "Mutate 15%" };
    juce::TextButton randomBtn { "Randomize" };
    juce::TextButton undoBtn   { "Undo" };
    juce::ToggleButton freeRunBtn { "Auto" };
    juce::TextButton mixLockBtn { "L" };
    juce::Slider     masterMixK;

    // Middle Split: Left Main Canvas + Orbit pills, Right 4 Layer Cards
    OrbitCanvas orbitCanvas;
    std::array<juce::TextButton, 6> orbitBtns {
        juce::TextButton { "Circle" },
        juce::TextButton { "Fig-8" },
        juce::TextButton { "2:3" },
        juce::TextButton { "Drift" },
        juce::TextButton { "Pend" },
        juce::TextButton { "Draw" }
    };
    juce::TextButton newPieceBtn { "New Piece" };
    std::array<LayerCardUI, 4> layerCards;
    std::array<juce::Rectangle<int>, 4> cardRects;

    // Macro Bar (5 big 64px knobs + lock toggles + Drawer switch)
    std::array<juce::Slider, 5> macroKnobs;
    std::array<juce::TextButton, 5> macroLocks {
        juce::TextButton { "L" }, juce::TextButton { "L" }, juce::TextButton { "L" },
        juce::TextButton { "L" }, juce::TextButton { "L" }
    };
    juce::TextButton layerTabBtn  { "Layer & FX" };
    juce::TextButton studioTabBtn { "Studio & MIDI" };

    // Inline Drawer — Mode A: Selected Layer & Active FX Pill Inspector
    int selectedLayer = 2; // Start focused on L3 Motif (or clicked layer)
    int selectedFxPill = 0; // 0=Tape, 1=Shimmer, 2=Cloud, 3=Filter
    DrawerTab drawerTab = DrawerTab::LayerFX;

    juce::ComboBox   drwEngineBox, drwPatchBox;
    juce::TextButton drwBrowsePbBtn { "..." };
    juce::Slider     drwVolK, drwPanK, drwSendK, drwRegLoK, drwRegHiK;

    juce::ToggleButton drwFxOnBtn   { "Active" };
    juce::TextButton   drwFxLockBtn { "Lock FX" };
    juce::Slider       drwTapeMixK, drwTapeDelayK, drwTapeFbK;
    juce::Slider       drwShimMixK, drwShimDecayK, drwShimFbK;
    juce::ComboBox     drwShimModeBox;
    juce::Slider       drwCloudMixK;
    juce::ComboBox     drwCloudPitchBox;
    juce::ToggleButton drwCloudFreezeBtn { "Freeze" };
    juce::Slider       drwFiltLpK, drwFiltHpK;

    // Inline Drawer — Mode B: Studio, Firmament Space & MIDI Export
    juce::ComboBox     stRootBox, stArcModeBox, stFirmModeBox;
    juce::Slider       stArcMinK, stOrbitDepthK, stFirmDecayK, stFirmShimK, stMasterGainK;
    juce::ToggleButton stPrimeLoopsBtn { "Prime Loops" };
    juce::ToggleButton stSplitStemsBtn { "Split Stems" };
    juce::ToggleButton stFirmFreezeBtn { "Freeze Space" };
    juce::ToggleButton stPortsBtn      { "MIDI Ports" };
    juce::TextButton   stPbDirBtn      { "PB Folder" };
    juce::TextButton   stDiceSrcBtn    { "Dice: Sources" };
    juce::TextButton   stDiceMotBtn    { "Dice: Motion" };
    juce::TextButton   stDiceFxBtn     { "Dice: FX" };
    juce::TextButton   stPanicBtn      { "Panic" };
    MidiDragTile       midiDragTile;
    juce::TextButton   stClearCapBtn   { "Clear" };

    // Persistent & dynamic APVTS attachments
    std::vector<std::unique_ptr<SliderAttach>> fixedSliderAtts;
    std::vector<std::unique_ptr<ComboAttach>>  fixedComboAtts;
    std::vector<std::unique_ptr<ButtonAttach>> fixedButtonAtts;

    std::vector<std::unique_ptr<SliderAttach>> drwSliderAtts;
    std::vector<std::unique_ptr<ComboAttach>>  drwComboAtts;
    std::vector<std::unique_ptr<ButtonAttach>> drwButtonAtts;

    bool dragHover = false;
    int dragHoverLayer = -1;
    bool closing = false;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tips { this, 550 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AetherAmbientEditor)
};
