#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace {

// Calm dark-obsidian studio palette (Valhalla / Spitfire / Teenage Engineering clarity)
const auto bgDeep    = juce::Colour (0xff0b0e14);
const auto bgHeader  = juce::Colour (0xff10141d);
const auto bgCard    = juce::Colour (0xff141925);
const auto bgCardSel = juce::Colour (0xff1a2233);
const auto bgInset   = juce::Colour (0xff090c11);
const auto borderCol = juce::Colour (0xff232d40);
const auto borderLit = juce::Colour (0xff3c4f70);

const auto txtBright = juce::Colour (0xfff1efe9);
const auto txtDim    = juce::Colour (0xff8c97aa);
const auto txtMuted  = juce::Colour (0xff556074);

const auto colCyan   = juce::Colour (0xff5ec6de); // L1 / Motion / Orbit
const auto colAmber  = juce::Colour (0xffe6b566); // L2 / Tape Age / Warmth
const auto colJade   = juce::Colour (0xff63d3a8); // L3 / Motif / Ma
const auto colViolet = juce::Colour (0xffa88bfa); // L4 / Shimmer / Space
const auto colCoral  = juce::Colour (0xffe07a64); // Solo / Freeze / Lock

const std::array<juce::Colour, 4> kLayerColors {{ colCyan, colAmber, colJade, colViolet }};
constexpr const char* kLayerRoles[4] = { "L1  LOW / BED", "L2  HARMONY", "L3  MOTIF / VOICE", "L4  HALO / AIR" };
constexpr const char* kNoteNames[12] = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };

constexpr int kW = 1180;
constexpr int kH = 760;
constexpr int kHdrH = 50;

bool isPianobookFile (const juce::String& path)
{
    const auto ext = juce::File (path).getFileExtension().toLowerCase();
    return ext == ".dspreset" || ext == ".dslibrary" || ext == ".zip";
}

juce::String noteName (int midiNote)
{
    const int n = std::clamp (midiNote, 0, 127);
    return juce::String (kNoteNames[n % 12]) + juce::String ((n / 12) - 1);
}

} // namespace

//==============================================================================
// AmbientLookAndFeel
//==============================================================================
class AetherAmbientEditor::AmbientLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    AmbientLookAndFeel()
    {
        setColour (juce::Slider::textBoxTextColourId, txtDim);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::ComboBox::backgroundColourId, bgInset);
        setColour (juce::ComboBox::textColourId, txtBright);
        setColour (juce::ComboBox::outlineColourId, borderCol);
        setColour (juce::ComboBox::arrowColourId, colCyan);
        setColour (juce::PopupMenu::backgroundColourId, bgCard);
        setColour (juce::PopupMenu::textColourId, txtBright);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, borderCol);
        setColour (juce::PopupMenu::highlightedTextColourId, colCyan);
        setColour (juce::TextButton::buttonColourId, bgInset);
        setColour (juce::TextButton::buttonOnColourId, colCyan.withAlpha (0.24f));
        setColour (juce::TextButton::textColourOffId, txtDim);
        setColour (juce::TextButton::textColourOnId, txtBright);
        setColour (juce::TooltipWindow::backgroundColourId, bgCard);
        setColour (juce::TooltipWindow::textColourId, txtBright);
        setColour (juce::TooltipWindow::outlineColourId, borderCol);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                               bool hl, bool down) override
    {
        const auto r = b.getLocalBounds().toFloat().reduced (0.8f);
        const bool on = b.getToggleState();
        const auto accent = b.findColour (juce::TextButton::buttonOnColourId).withAlpha (1.0f);
        g.setColour (on ? accent.withAlpha (0.22f)
                        : (down ? bgCard.brighter (0.12f) : (hl ? bgCard.brighter (0.06f) : bgInset)));
        g.fillRoundedRectangle (r, 5.5f);
        g.setColour (on ? accent.withAlpha (0.90f) : (hl ? borderLit : borderCol));
        g.drawRoundedRectangle (r, 5.5f, 1.0f);
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool hl, bool) override
    {
        const auto r = b.getLocalBounds().toFloat().reduced (0.8f);
        const bool on = b.getToggleState();
        const auto txt = b.getButtonText();
        const auto accent = (txt == "S" || txt == "M") ? colCoral
                          : (txt.contains ("Freeze") ? colViolet : colJade);

        g.setColour (on ? accent.withAlpha (0.24f) : (hl ? bgCard.brighter (0.06f) : bgInset));
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (on ? accent : borderCol);
        g.drawRoundedRectangle (r, 5.0f, 1.0f);
        g.setColour (on ? txtBright : txtDim);
        g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
        g.drawText (txt, r, juce::Justification::centred);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h,
                           float pos, float startA, float endA, juce::Slider& s) override
    {
        const auto b = juce::Rectangle<float> (static_cast<float> (x), static_cast<float> (y),
                                               static_cast<float> (w), static_cast<float> (h)).reduced (2.5f);
        const float r = juce::jmin (b.getWidth(), b.getHeight()) * 0.44f;
        const auto c = b.getCentre();
        const float ang = startA + pos * (endA - startA);
        const auto accent = s.findColour (juce::Slider::rotarySliderFillColourId);
        const float thick = r > 20.0f ? 2.8f : 2.0f;

        juce::Path track;
        track.addCentredArc (c.x, c.y, r, r, 0.0f, startA, endA, true);
        g.setColour (juce::Colour (0xff242e42));
        g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (pos > 0.002f) {
            juce::Path arc;
            arc.addCentredArc (c.x, c.y, r, r, 0.0f, startA, ang, true);
            g.setColour (accent.withAlpha (0.18f));
            g.strokePath (arc, juce::PathStrokeType (thick + 3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (accent);
            g.strokePath (arc, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        const float inner = std::max (5.0f, r - 4.8f);
        const juce::Rectangle<float> cap (c.x - inner, c.y - inner, inner * 2.0f, inner * 2.0f);
        juce::ColourGradient grad (
            s.isMouseOverOrDragging() ? juce::Colour (0xff2b3548) : juce::Colour (0xff1d2433),
            c.x, cap.getY(), juce::Colour (0xff0f131d), c.x, cap.getBottom(), false);
        g.setGradientFill (grad);
        g.fillEllipse (cap);
        g.setColour (s.isMouseOverOrDragging() ? accent.withAlpha (0.85f) : borderCol);
        g.drawEllipse (cap, 0.9f);

        g.setColour (txtBright);
        g.drawLine ({ c.getPointOnCircumference (inner * 0.28f, ang),
                      c.getPointOnCircumference (inner * 0.86f, ang) }, 1.7f);
    }
};

//==============================================================================
// OrbitCanvas (Section 3 & 4: 4 corners L1..L4, 8s trail, note rings, Draw mode, Arc ribbon)
//==============================================================================
AetherAmbientEditor::OrbitCanvas::OrbitCanvas (AetherAmbientProcessor& p)
    : proc (p)
{
}

juce::Rectangle<float> AetherAmbientEditor::OrbitCanvas::squareArea() const noexcept
{
    auto b = getLocalBounds().toFloat().reduced (10.0f);
    b.removeFromTop (34.0f);    // Orbit mode pills bar
    b.removeFromBottom (46.0f); // Arc ribbon
    return b;
}

juce::Rectangle<float> AetherAmbientEditor::OrbitCanvas::arcRibbonArea() const noexcept
{
    auto b = getLocalBounds().toFloat().reduced (10.0f);
    return b.removeFromBottom (38.0f);
}

bool AetherAmbientEditor::OrbitCanvas::isDrawMode() const noexcept
{
    if (auto* p = proc.getAPVTS().getRawParameterValue ("orbitMode"))
        return static_cast<int> (std::lround (p->load())) == static_cast<int> (aether_ambient::OrbitMode::Drawn);
    return false;
}

void AetherAmbientEditor::OrbitCanvas::tick30Hz()
{
    const auto& tel = proc.getTelemetry();
    const float ox = tel.orbitX.load (std::memory_order_relaxed);
    const float oy = tel.orbitY.load (std::memory_order_relaxed);

    trail.push_back ({ ox, oy });
    while (trail.size() > kTrailCap)
        trail.pop_front();

    for (int i = 0; i < 4; ++i) {
        const uint32_t s = tel.noteTriggerSerial[static_cast<size_t> (i)].load (std::memory_order_relaxed);
        if (s != lastSerials[static_cast<size_t> (i)]) {
            lastSerials[static_cast<size_t> (i)] = s;
            const float vel = std::clamp (tel.lastVel[static_cast<size_t> (i)].load (std::memory_order_relaxed), 0.15f, 1.0f);
            rings.push_back ({ i, 6.0f, 26.0f + vel * 48.0f, 0.90f });
        }
    }

    for (auto& rg : rings) {
        rg.radius += 1.25f;
        rg.alpha = std::max (0.0f, 1.0f - (rg.radius / rg.maxRadius));
    }
    rings.erase (std::remove_if (rings.begin(), rings.end(),
                                 [] (const NoteRing& r) { return r.alpha <= 0.01f; }),
                 rings.end());
}

void AetherAmbientEditor::OrbitCanvas::paint (juce::Graphics& g)
{
    const auto full = getLocalBounds().toFloat();
    g.setColour (bgCard);
    g.fillRoundedRectangle (full, 10.0f);
    g.setColour (borderCol);
    g.drawRoundedRectangle (full.reduced (0.5f), 10.0f, 1.0f);

    const auto sq = squareArea();
    g.setColour (bgInset);
    g.fillRoundedRectangle (sq, 8.0f);

    // Subtle atmospheric crosshair & inner frame
    g.setColour (borderCol.withAlpha (0.35f));
    g.drawLine (sq.getCentreX(), sq.getY() + 12.0f, sq.getCentreX(), sq.getBottom() - 12.0f, 1.0f);
    g.drawLine (sq.getX() + 12.0f, sq.getCentreY(), sq.getRight() - 12.0f, sq.getCentreY(), 1.0f);
    g.drawRoundedRectangle (sq.reduced (0.5f), 8.0f, 1.0f);

    const auto& tel = proc.getTelemetry();
    const std::array<juce::Point<float>, 4> corners {{
        { sq.getX() + 26.0f,     sq.getY() + 26.0f },     // L1 Top-Left
        { sq.getRight() - 26.0f, sq.getY() + 26.0f },     // L2 Top-Right
        { sq.getX() + 26.0f,     sq.getBottom() - 26.0f },// L3 Bottom-Left
        { sq.getRight() - 26.0f, sq.getBottom() - 26.0f } // L4 Bottom-Right
    }};

    // Corner glow halos weighted by live corner gain * arc gate
    for (int i = 0; i < 4; ++i) {
        const float w = std::clamp (tel.cornerGain[static_cast<size_t> (i)].load (std::memory_order_relaxed) * 0.75f, 0.1f, 1.0f);
        const float gate = std::clamp (tel.arcLayerGate[static_cast<size_t> (i)].load (std::memory_order_relaxed), 0.0f, 1.0f);
        const auto c = corners[static_cast<size_t> (i)];
        const float rad = 36.0f + 26.0f * w * gate;
        juce::ColourGradient glow (kLayerColors[static_cast<size_t> (i)].withAlpha (0.22f * w * gate), c.x, c.y,
                                   kLayerColors[static_cast<size_t> (i)].withAlpha (0.0f), c.x + rad, c.y, true);
        g.setGradientFill (glow);
        g.fillEllipse (c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f);
    }

    // Expanding per-layer note spark rings at corners (radius proportional to velocity)
    for (const auto& rg : rings) {
        const auto c = corners[static_cast<size_t> (rg.layer)];
        g.setColour (kLayerColors[static_cast<size_t> (rg.layer)].withAlpha (rg.alpha * 0.85f));
        g.drawEllipse (c.x - rg.radius, c.y - rg.radius, rg.radius * 2.0f, rg.radius * 2.0f, 1.6f);
    }

    // 8-second fading orbit trail
    if (trail.size() >= 2) {
        const auto mapPt = [&] (const TrailPt& tp) {
            return juce::Point<float> (
                sq.getX() + 24.0f + tp.x * (sq.getWidth() - 48.0f),
                sq.getY() + 24.0f + tp.y * (sq.getHeight() - 48.0f));
        };
        const size_t n = trail.size();
        for (size_t i = 1; i < n; ++i) {
            const float u = static_cast<float> (i) / static_cast<float> (n);
            g.setColour (colCyan.interpolatedWith (colViolet, u).withAlpha (u * u * 0.65f));
            g.drawLine ({ mapPt (trail[i - 1]), mapPt (trail[i]) }, 1.2f + u * 1.4f);
        }
    }

    // Drawn scratch preview while dragging in Draw mode
    if (drawingPath && drawScratch.size() >= 2) {
        juce::Path dp;
        for (size_t i = 0; i < drawScratch.size(); ++i) {
            const float px = sq.getX() + 24.0f + drawScratch[i].x * (sq.getWidth() - 48.0f);
            const float py = sq.getY() + 24.0f + drawScratch[i].y * (sq.getHeight() - 48.0f);
            if (i == 0) dp.startNewSubPath (px, py);
            else dp.lineTo (px, py);
        }
        g.setColour (colAmber.withAlpha (0.85f));
        g.strokePath (dp, juce::PathStrokeType (1.8f));
    }

    // Corner dots + labels
    static constexpr const char* kShortCorner[4] = { "L1 BED", "L2 HARM", "L3 MOTIF", "L4 HALO" };
    for (int i = 0; i < 4; ++i) {
        const auto c = corners[static_cast<size_t> (i)];
        g.setColour (kLayerColors[static_cast<size_t> (i)]);
        g.fillEllipse (c.x - 4.5f, c.y - 4.5f, 9.0f, 9.0f);
        g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
        const bool right = (i == 1 || i == 3);
        const float tx = right ? (c.x - 74.0f) : (c.x + 10.0f);
        g.drawText (kShortCorner[i], tx, c.y - 7.0f, 64.0f, 14.0f,
                    right ? juce::Justification::centredRight : juce::Justification::centredLeft);
    }

    // Glowing Orbit Node
    const float ox = tel.orbitX.load (std::memory_order_relaxed);
    const float oy = tel.orbitY.load (std::memory_order_relaxed);
    const float nx = sq.getX() + 24.0f + ox * (sq.getWidth() - 48.0f);
    const float ny = sq.getY() + 24.0f + oy * (sq.getHeight() - 48.0f);
    g.setColour (colCyan.withAlpha (0.28f));
    g.fillEllipse (nx - 14.0f, ny - 14.0f, 28.0f, 28.0f);
    g.setColour (txtBright);
    g.fillEllipse (nx - 6.0f, ny - 6.0f, 12.0f, 12.0f);
    g.setColour (colCyan);
    g.drawEllipse (nx - 8.5f, ny - 8.5f, 17.0f, 17.0f, 1.6f);

    if (isDrawMode()) {
        g.setColour (colAmber.withAlpha (0.70f));
        g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        g.drawText ("DRAW CUSTOM ORBIT PATH", sq.getCentreX() - 90.0f, sq.getY() + 6.0f, 180.0f, 14.0f, juce::Justification::centred);
    }

    // --- Bottom Arc Ribbon: Intro > Bloom > Drift > Decay ---
    const auto arcR = arcRibbonArea();
    g.setColour (bgInset);
    g.fillRoundedRectangle (arcR, 6.0f);
    g.setColour (borderCol);
    g.drawRoundedRectangle (arcR.reduced (0.5f), 6.0f, 1.0f);

    const float arcP = std::clamp (tel.arcProgress.load (std::memory_order_relaxed), 0.0f, 1.0f);
    const int stage = tel.arcStage.load (std::memory_order_relaxed);

    // Draw smooth A(t) density silhouette inside ribbon
    const auto curveR = arcR.reduced (6.0f, 5.0f);
    juce::Path arcCurve;
    arcCurve.startNewSubPath (curveR.getX(), curveR.getBottom());
    for (int k = 0; k <= 64; ++k) {
        const float u = static_cast<float> (k) / 64.0f;
        float a = 0.2f;
        if (u < 0.15f)      a = 0.20f + 0.40f * (u / 0.15f);
        else if (u < 0.45f) a = 0.60f + 0.40f * ((u - 0.15f) / 0.30f);
        else if (u < 0.80f) a = 0.85f + 0.10f * std::sin (((u - 0.45f) / 0.35f) * 9.42f);
        else                a = 0.15f + 0.70f * std::exp (-3.2f * ((u - 0.80f) / 0.20f));
        const float px = curveR.getX() + u * curveR.getWidth();
        const float py = curveR.getBottom() - a * (curveR.getHeight() - 4.0f);
        arcCurve.lineTo (px, py);
    }
    arcCurve.lineTo (curveR.getRight(), curveR.getBottom());
    arcCurve.closeSubPath();
    g.setColour (colCyan.withAlpha (0.14f));
    g.fillPath (arcCurve);
    g.setColour (colCyan.withAlpha (0.55f));
    g.strokePath (arcCurve, juce::PathStrokeType (1.2f));

    // Stage labels
    static constexpr const char* kStageLbl[4] = { "INTRO", "BLOOM", "DRIFT", "DECAY" };
    static constexpr float kStageFrac[5] = { 0.0f, 0.15f, 0.45f, 0.80f, 1.0f };
    for (int s = 0; s < 4; ++s) {
        const float x0 = curveR.getX() + kStageFrac[s] * curveR.getWidth();
        const float x1 = curveR.getX() + kStageFrac[s + 1] * curveR.getWidth();
        g.setColour (s == stage ? txtBright : txtMuted);
        g.setFont (juce::Font (juce::FontOptions (9.5f, s == stage ? juce::Font::bold : juce::Font::plain)));
        g.drawText (kStageLbl[s], x0, arcR.getY() + 3.0f, x1 - x0, 14.0f, juce::Justification::centred);
    }

    // Playhead cursor on Arc Ribbon
    const float phX = curveR.getX() + arcP * curveR.getWidth();
    g.setColour (colAmber);
    g.drawLine (phX, arcR.getY() + 2.0f, phX, arcR.getBottom() - 2.0f, 2.0f);
    g.fillEllipse (phX - 3.5f, arcR.getBottom() - 8.0f, 7.0f, 7.0f);
}

void AetherAmbientEditor::OrbitCanvas::mouseDown (const juce::MouseEvent& e)
{
    const auto pt = e.position;
    if (arcRibbonArea().contains (pt)) {
        scrubbingArc = true;
        const auto cr = arcRibbonArea().reduced (6.0f, 0.0f);
        const float p = std::clamp ((pt.x - cr.getX()) / std::max (1.0f, cr.getWidth()), 0.0f, 1.0f);
        if (auto* am = proc.getAPVTS().getParameter ("arcMode"))
            am->setValueNotifyingHost (am->convertTo0to1 (3.0f)); // Manual scrub
        if (auto* ma = proc.getAPVTS().getParameter ("macroArc"))
            ma->setValueNotifyingHost (p);
        return;
    }

    const auto sq = squareArea();
    if (! sq.contains (pt)) return;
    const float x01 = std::clamp ((pt.x - (sq.getX() + 24.0f)) / std::max (1.0f, sq.getWidth() - 48.0f), 0.02f, 0.98f);
    const float y01 = std::clamp ((pt.y - (sq.getY() + 24.0f)) / std::max (1.0f, sq.getHeight() - 48.0f), 0.02f, 0.98f);

    if (isDrawMode()) {
        drawingPath = true;
        drawScratch.clear();
        drawScratch.push_back ({ x01, y01 });
    } else {
        draggingNode = true;
        proc.setManualOrbitOverride (true, x01, y01);
    }
}

void AetherAmbientEditor::OrbitCanvas::mouseDrag (const juce::MouseEvent& e)
{
    const auto pt = e.position;
    if (scrubbingArc) {
        const auto cr = arcRibbonArea().reduced (6.0f, 0.0f);
        const float p = std::clamp ((pt.x - cr.getX()) / std::max (1.0f, cr.getWidth()), 0.0f, 1.0f);
        if (auto* ma = proc.getAPVTS().getParameter ("macroArc"))
            ma->setValueNotifyingHost (p);
        return;
    }

    const auto sq = squareArea();
    const float x01 = std::clamp ((pt.x - (sq.getX() + 24.0f)) / std::max (1.0f, sq.getWidth() - 48.0f), 0.02f, 0.98f);
    const float y01 = std::clamp ((pt.y - (sq.getY() + 24.0f)) / std::max (1.0f, sq.getHeight() - 48.0f), 0.02f, 0.98f);

    if (drawingPath) {
        if (drawScratch.size() < aether_ambient::DrawnOrbitPath::kMaxPoints) {
            const auto& last = drawScratch.back();
            if (std::hypot (x01 - last.x, y01 - last.y) >= 0.015f)
                drawScratch.push_back ({ x01, y01 });
        }
        repaint();
    } else if (draggingNode) {
        proc.setManualOrbitOverride (true, x01, y01);
    }
}

void AetherAmbientEditor::OrbitCanvas::mouseUp (const juce::MouseEvent&)
{
    if (drawingPath) {
        drawingPath = false;
        if (drawScratch.size() >= 3)
            proc.setDrawnOrbitPoints (drawScratch);
        drawScratch.clear();
        repaint();
    }
    if (draggingNode) {
        draggingNode = false;
        proc.setManualOrbitOverride (false, 0.5f, 0.5f);
    }
    scrubbingArc = false;
}

//==============================================================================
// MidiDragTile
//==============================================================================
void AetherAmbientEditor::MidiDragTile::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setColour (bgInset);
    g.fillRoundedRectangle (b, 7.0f);
    g.setColour (colCyan.withAlpha (0.55f));
    g.drawRoundedRectangle (b.reduced (0.5f), 7.0f, 1.1f);

    const auto& cap = proc.getRollingCapture();
    const int notes = cap.getCapturedNoteCount();
    const double spanSec = cap.getDurationSec();

    g.setColour (colCyan);
    g.setFont (juce::Font (juce::FontOptions (11.5f, juce::Font::bold)));
    g.drawText ("DRAG 4-TRACK MIDI TO LOGIC PRO",
                b.reduced (8.0f, 5.0f).removeFromTop (20.0f), juce::Justification::centred);

    g.setColour (txtDim);
    g.setFont (juce::Font (juce::FontOptions (10.5f)));
    const juce::String stats = notes > 0
        ? (juce::String (notes) + " notes  -  " + juce::String (spanSec, 1) + " s captured")
        : juce::String ("Play to capture rolling 4-layer ambient MIDI");
    g.drawText (stats, b.reduced (8.0f, 5.0f).removeFromBottom (18.0f), juce::Justification::centred);
}

void AetherAmbientEditor::MidiDragTile::mouseDrag (const juce::MouseEvent& e)
{
    if (dragStarted || e.getDistanceFromDragStart() < 6) return;
    proc.drainCaptureNow();
    if (proc.getRollingCapture().empty()) return;

    dragStarted = true;
    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory);
    const auto outFile = tmpDir.getChildFile ("AetherAmbient_" + juce::String (juce::Time::currentTimeMillis()) + ".mid");
    const std::array<aether::TrackExportMeta, 4> meta {{
        { "L1 Low Bed", 1 },
        { "L2 Harmony", 2 },
        { "L3 Motif", 3 },
        { "L4 Halo", 4 }
    }};
    if (proc.getRollingCapture().exportMultiTrackMidiFile (outFile, 60.0, meta))
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ outFile.getFullPathName() }, false, this);
}

//==============================================================================
// AetherAmbientEditor
//==============================================================================
AetherAmbientEditor::AetherAmbientEditor (AetherAmbientProcessor& p)
    : AudioProcessorEditor (&p),
      processor (p),
      skin (std::make_unique<AmbientLookAndFeel>()),
      orbitCanvas (p),
      midiDragTile (p)
{
    setLookAndFeel (skin.get());
    processor.getRack().ensureBackgroundReady (true);
    cachedCatalog = processor.getRack().getCatalogSnapshot();
    lastCatalogVersion = processor.getRack().getCatalogVersion();

    auto attachSlider = [&] (const char* id, juce::Slider& s) {
        fixedSliderAtts.push_back (std::make_unique<SliderAttach> (processor.getAPVTS(), id, s));
    };
    auto attachCombo = [&] (const char* id, juce::ComboBox& c) {
        if (auto* param = processor.getAPVTS().getParameter (id))
            c.addItemList (param->getAllValueStrings(), 1);
        fixedComboAtts.push_back (std::make_unique<ComboAttach> (processor.getAPVTS(), id, c));
    };
    auto attachBtn = [&] (const char* id, juce::Button& b) {
        fixedButtonAtts.push_back (std::make_unique<ButtonAttach> (processor.getAPVTS(), id, b));
    };

    // --- Header Controls ---
    for (int i = 0; i < processor.getNumPrograms(); ++i)
        presetBox.addItem (processor.getProgramName (i), i + 1);
    presetBox.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification);
    presetBox.onChange = [this] {
        if (closing) return;
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0) {
            processor.loadWorldPreset (idx, true);
            syncProfileButtons();
            syncOrbitButtons();
            refreshDrawerPatchList();
        }
    };
    prevPresetBtn.onClick = [this] {
        const int n = processor.getNumPrograms();
        const int nxt = (processor.getCurrentProgram() - 1 + n) % n;
        presetBox.setSelectedId (nxt + 1, juce::sendNotificationSync);
    };
    nextPresetBtn.onClick = [this] {
        const int n = processor.getNumPrograms();
        const int nxt = (processor.getCurrentProgram() + 1) % n;
        presetBox.setSelectedId (nxt + 1, juce::sendNotificationSync);
    };
    addAndMakeVisible (prevPresetBtn);
    addAndMakeVisible (presetBox);
    addAndMakeVisible (nextPresetBtn);

    for (int i = 0; i < 4; ++i) {
        auto& b = profileBtns[static_cast<size_t> (i)];
        b.setColour (juce::TextButton::buttonOnColourId, kLayerColors[static_cast<size_t> (i)]);
        b.onClick = [this, i] {
            if (closing) return;
            processor.applyProfileDefault (static_cast<aether_ambient::AmbientProfile> (i));
            presetBox.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification);
            syncProfileButtons();
            syncOrbitButtons();
            refreshDrawerPatchList();
        };
        addAndMakeVisible (b);
    }

    addAndMakeVisible (moodBox); attachCombo ("mood", moodBox);

    mutateBtn.setTooltip ("Mutate unlocked parameters +-15% (with 64-step Undo).");
    mutateBtn.onClick = [this] { processor.mutate15Percent(); refreshDrawerPatchList(); };
    randomBtn.setTooltip ("Randomize all unlocked Sources, Motion & FX within musical ranges.");
    randomBtn.setColour (juce::TextButton::buttonOnColourId, colAmber);
    randomBtn.onClick = [this] { processor.randomizeDomain (RandomDomain::All); syncOrbitButtons(); refreshDrawerPatchList(); };
    undoBtn.setTooltip ("Undo last preset, Mutate, or Randomize step (64-step history).");
    undoBtn.onClick = [this] { processor.performUndo(); syncProfileButtons(); syncOrbitButtons(); refreshDrawerPatchList(); };
    addAndMakeVisible (mutateBtn);
    addAndMakeVisible (randomBtn);
    addAndMakeVisible (undoBtn);

    freeRunBtn.setTooltip ("Auto-play continuously even when Logic Pro transport is stopped.");
    addAndMakeVisible (freeRunBtn); attachBtn ("freeRun", freeRunBtn);

    mixLockBtn.setClickingTogglesState (true);
    mixLockBtn.setColour (juce::TextButton::buttonOnColourId, colCoral);
    mixLockBtn.setTooltip ("Lock Master Space Mix while browsing presets (Valhalla-style).");
    mixLockBtn.onClick = [this] { processor.getLocks().mix = mixLockBtn.getToggleState(); };
    addAndMakeVisible (mixLockBtn);

    masterMixK.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    masterMixK.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    masterMixK.setColour (juce::Slider::rotarySliderFillColourId, colViolet);
    masterMixK.setTooltip ("Master Firmament Space Mix (click L to lock across presets).");
    addAndMakeVisible (masterMixK); attachSlider ("masterMix", masterMixK);

    // --- Main Orbit Canvas + Orbit Mode Pills ---
    addAndMakeVisible (orbitCanvas);
    for (int i = 0; i < 6; ++i) {
        auto& b = orbitBtns[static_cast<size_t> (i)];
        b.setColour (juce::TextButton::buttonOnColourId, colCyan);
        b.onClick = [this, i] {
            if (auto* param = processor.getAPVTS().getParameter ("orbitMode"))
                param->setValueNotifyingHost (param->convertTo0to1 (static_cast<float> (i)));
            syncOrbitButtons();
        };
        addAndMakeVisible (b);
    }
    newPieceBtn.setTooltip ("Generate a fresh ambient piece seed and restart the Piece Arc.");
    newPieceBtn.onClick = [this] { processor.triggerNewPiece(); };
    addAndMakeVisible (newPieceBtn);

    // --- 4 Calm Layer Cards ---
    for (int i = 0; i < 4; ++i) {
        auto& lc = layerCards[static_cast<size_t> (i)];
        const juce::String pfx = "l" + juce::String (i + 1) + "_";

        addAndMakeVisible (lc.muteBtn); attachBtn ((pfx + "mute").toRawUTF8(), lc.muteBtn);
        addAndMakeVisible (lc.soloBtn); attachBtn ((pfx + "solo").toRawUTF8(), lc.soloBtn);

        lc.lockBtn.setClickingTogglesState (true);
        lc.lockBtn.setColour (juce::TextButton::buttonOnColourId, colCoral);
        lc.lockBtn.setTooltip ("Lock this layer against Preset / Mutate / Randomize changes.");
        lc.lockBtn.onClick = [this, i] {
            processor.getLocks().layer[static_cast<size_t> (i)] = layerCards[static_cast<size_t> (i)].lockBtn.getToggleState();
        };
        addAndMakeVisible (lc.lockBtn);

        static constexpr const char* kFxColorsHint[4] = {
            "Tape Disintegration FX (click to inspect/edit in drawer)",
            "Eno/Lanois Shimmer FX (click to inspect/edit in drawer)",
            "Granular / Spectral Cloud FX (click to inspect/edit in drawer)",
            "Distance Low-Pass / High-Pass Filter (click to inspect/edit in drawer)"
        };
        const std::array<juce::Colour, 4> fxCols {{ colAmber, colViolet, colCyan, colJade }};
        for (int f = 0; f < 4; ++f) {
            auto& pill = lc.fxPills[static_cast<size_t> (f)];
            pill.setColour (juce::TextButton::buttonOnColourId, fxCols[static_cast<size_t> (f)]);
            pill.setTooltip (kFxColorsHint[f]);
            pill.onClick = [this, i, f] {
                if (closing) return;
                // Clicking an already-selected pill toggles bypass; clicking another pill selects it into the drawer!
                if (drawerTab == DrawerTab::LayerFX && selectedLayer == i && selectedFxPill == f) {
                    static constexpr const char* kOnSuffix[4] = { "tapeOn", "shimOn", "cloudOn", "filtOn" };
                    const juce::String pid = "l" + juce::String (i + 1) + "_" + kOnSuffix[f];
                    if (auto* param = processor.getAPVTS().getParameter (pid))
                        param->setValueNotifyingHost (param->getValue() >= 0.5f ? 0.0f : 1.0f);
                } else {
                    selectLayerAndFx (i, f);
                }
            };
            addAndMakeVisible (pill);
        }
    }

    // --- 5 Master Macro Dials (64px) + Locks ---
    static constexpr const char* kMacroIds[5] = { "macroMa", "macroDrift", "macroTapeAge", "macroSpace", "macroArc" };
    static constexpr const char* kMacroTips[5] = {
        "Ma / Density: note probability (0.25x-1.5x) & breathing silence.",
        "Drift: 2D orbit speed, pool mutation & organic rubato.",
        "Tape Age: per-pass high-cut (16->4 kHz), wow, oxide dropouts & hiss.",
        "Space / Shimmer: shimmer decay (2-20 s), shimmer feedback & Firmament immersion.",
        "Arc Progress: Intro -> Bloom -> Drift -> Decay (scrub manually or run Auto Arc)."
    };
    const std::array<juce::Colour, 5> kMacroCols {{ colJade, colCyan, colAmber, colViolet, colCyan }};
    for (int i = 0; i < 5; ++i) {
        setupKnob (macroKnobs[static_cast<size_t> (i)], kMacroTips[i], kMacroCols[static_cast<size_t> (i)], false);
        attachSlider (kMacroIds[i], macroKnobs[static_cast<size_t> (i)]);

        auto& lb = macroLocks[static_cast<size_t> (i)];
        lb.setClickingTogglesState (true);
        lb.setColour (juce::TextButton::buttonOnColourId, colCoral);
        lb.setTooltip ("Lock macro across Presets / Mutate / Randomize.");
        lb.onClick = [this, i] {
            processor.getLocks().macro[static_cast<size_t> (i)] = macroLocks[static_cast<size_t> (i)].getToggleState();
        };
        addAndMakeVisible (lb);
    }

    layerTabBtn.setColour (juce::TextButton::buttonOnColourId, colCyan);
    studioTabBtn.setColour (juce::TextButton::buttonOnColourId, colViolet);
    layerTabBtn.onClick  = [this] { setDrawerTab (DrawerTab::LayerFX); };
    studioTabBtn.onClick = [this] { setDrawerTab (DrawerTab::StudioMidi); };
    addAndMakeVisible (layerTabBtn);
    addAndMakeVisible (studioTabBtn);

    // --- Inline Drawer Mode A: Selected Layer & Per-Layer FX ---
    addAndMakeVisible (drwEngineBox);
    drwEngineBox.addItemList (juce::StringArray { "Pianobook", "Modern Pad", "6AM", "Jikasei", "MIDI Only" }, 1);
    drwEngineBox.onChange = [this] { if (! closing) refreshDrawerPatchList(); };

    addAndMakeVisible (drwPatchBox);
    drwPatchBox.onChange = [this] {
        if (closing) return;
        const int eng = drwEngineBox.getSelectedId() - 1;
        const int sel = drwPatchBox.getSelectedId() - 1;
        if (sel < 0) return;
        if (eng == 0) {
            processor.selectPianobookForLayer (selectedLayer, sel);
        } else if (eng >= 1 && eng <= 3) {
            const juce::String pid = "l" + juce::String (selectedLayer + 1) + "_preset";
            if (auto* param = processor.getAPVTS().getParameter (pid))
                param->setValueNotifyingHost (param->convertTo0to1 (static_cast<float> (sel)));
        }
    };

    drwBrowsePbBtn.setTooltip ("Load any .dspreset / .dslibrary Pianobook instrument into this layer.");
    drwBrowsePbBtn.onClick = [this] { openPianobookFileChooser (selectedLayer); };
    addAndMakeVisible (drwBrowsePbBtn);

    setupKnob (drwVolK,   "Layer output volume.", colJade, true);
    setupKnob (drwPanK,   "Layer stereo pan.", colCyan, true);
    setupKnob (drwSendK,  "Send level to shared Firmament master space.", colViolet, true);
    setupKnob (drwRegLoK, "Lowest MIDI note in this layer's register.", colAmber, true);
    setupKnob (drwRegHiK, "Highest MIDI note in this layer's register.", colAmber, true);

    addAndMakeVisible (drwFxOnBtn);
    drwFxLockBtn.setClickingTogglesState (true);
    drwFxLockBtn.setColour (juce::TextButton::buttonOnColourId, colCoral);
    drwFxLockBtn.onClick = [this] {
        processor.getLocks().fxPill[static_cast<size_t> (selectedLayer)][static_cast<size_t> (selectedFxPill)]
            = drwFxLockBtn.getToggleState();
    };
    addAndMakeVisible (drwFxLockBtn);

    setupKnob (drwTapeMixK,   "Tape Disintegration equal-power Dry/Wet mix.", colAmber, true);
    setupKnob (drwTapeDelayK, "Two-machine tape loop length (2.5-16 s).", colAmber, true);
    setupKnob (drwTapeFbK,    "Tape feedback (0.88-0.992 disintegrate, 1.0 freeze).", colAmber, true);

    setupKnob (drwShimMixK,   "Eno/Lanois Shimmer equal-power Dry/Wet mix.", colViolet, true);
    setupKnob (drwShimDecayK, "8-line FDN tank RT60 decay (2-20 s).", colViolet, true);
    setupKnob (drwShimFbK,    "Shimmer pitch-shifter feedback (sweet spot 45-75%).", colViolet, true);
    drwShimModeBox.addItemList (juce::StringArray { "+12 st", "Dual +-12", "+7 Fifth", "-12 Sub" }, 1);
    addAndMakeVisible (drwShimModeBox);

    setupKnob (drwCloudMixK, "Granular / Spectral Cloud mix.", colCyan, true);
    drwCloudPitchBox.addItemList (juce::StringArray { "Unison", "+12 Air", "-12 Sub", "+7 Fifth" }, 1);
    addAndMakeVisible (drwCloudPitchBox);
    addAndMakeVisible (drwCloudFreezeBtn);

    setupKnob (drwFiltLpK, "Distance Low-Pass cutoff (lower = further away).", colJade, true);
    setupKnob (drwFiltHpK, "High-Pass cleanup filter (20-450 Hz).", colJade, true);

    // --- Inline Drawer Mode B: Studio, Firmament & MIDI ---
    addAndMakeVisible (stRootBox);     attachCombo ("rootNote", stRootBox);
    addAndMakeVisible (stArcModeBox);  attachCombo ("arcMode",  stArcModeBox);
    addAndMakeVisible (stFirmModeBox); attachCombo ("firmMode", stFirmModeBox);

    setupKnob (stArcMinK,     "Auto Arc full piece duration (3-60 min).", colCyan, true);
    setupKnob (stOrbitDepthK, "How deeply the 2D Orbit node crossfades the 4 corners.", colCyan, true);
    setupKnob (stFirmDecayK,  "Shared Firmament bloom decay.", colViolet, true);
    setupKnob (stFirmShimK,   "Shared Firmament octave shimmer.", colViolet, true);
    setupKnob (stMasterGainK, "Master output trim (dB).", colAmber, true);
    attachSlider ("arcMinutes",  stArcMinK);
    attachSlider ("orbitDepth",  stOrbitDepthK);
    attachSlider ("firmDecay",   stFirmDecayK);
    attachSlider ("firmShimmer", stFirmShimK);
    attachSlider ("masterGain",  stMasterGainK);

    addAndMakeVisible (stPrimeLoopsBtn); attachBtn ("primeLoops", stPrimeLoopsBtn);
    addAndMakeVisible (stSplitStemsBtn); attachBtn ("splitStems", stSplitStemsBtn);
    addAndMakeVisible (stFirmFreezeBtn); attachBtn ("firmFreeze", stFirmFreezeBtn);

    stPortsBtn.setTooltip ("Expose 4 Virtual CoreMIDI Output Ports to route live into other Logic tracks.");
    stPortsBtn.onClick = [this] { processor.setVirtualMidiPortsEnabled (stPortsBtn.getToggleState()); };
    addAndMakeVisible (stPortsBtn);

    stPbDirBtn.onClick = [this] { openPianobookFolderChooser(); };
    stDiceSrcBtn.onClick = [this] { processor.randomizeDomain (RandomDomain::Sources); refreshDrawerPatchList(); };
    stDiceMotBtn.onClick = [this] { processor.randomizeDomain (RandomDomain::Motion); syncOrbitButtons(); };
    stDiceFxBtn.onClick  = [this] { processor.randomizeDomain (RandomDomain::FX); };
    stPanicBtn.setColour (juce::TextButton::buttonOnColourId, colCoral);
    stPanicBtn.onClick = [this] { processor.triggerPanic(); };
    stClearCapBtn.onClick = [this] { processor.clearRollingCapture(); midiDragTile.repaint(); };
    for (auto* b : { &stPbDirBtn, &stDiceSrcBtn, &stDiceMotBtn, &stDiceFxBtn, &stPanicBtn, &stClearCapBtn })
        addAndMakeVisible (*b);
    addAndMakeVisible (midiDragTile);

    setSize (kW, kH);
    setResizable (false, false);

    syncProfileButtons();
    syncOrbitButtons();
    rebindDrawerForSelectedLayer();
    setDrawerTab (DrawerTab::LayerFX);
    startTimerHz (30);
}

AetherAmbientEditor::~AetherAmbientEditor()
{
    closing = true;
    stopTimer();
    chooser.reset();
    drwSliderAtts.clear();
    drwComboAtts.clear();
    drwButtonAtts.clear();
    fixedSliderAtts.clear();
    fixedComboAtts.clear();
    fixedButtonAtts.clear();
    setLookAndFeel (nullptr);
}

void AetherAmbientEditor::setupKnob (juce::Slider& s, const juce::String& tip, juce::Colour accent, bool small)
{
    s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, small ? 56 : 70, 14);
    s.setColour (juce::Slider::rotarySliderFillColourId, accent);
    s.setTooltip (tip);
    addAndMakeVisible (s);
}

void AetherAmbientEditor::selectLayerAndFx (int layerIdx, int fxPillIdx)
{
    selectedLayer = std::clamp (layerIdx, 0, 3);
    selectedFxPill = std::clamp (fxPillIdx, 0, 3);
    drawerTab = DrawerTab::LayerFX;
    rebindDrawerForSelectedLayer();
    setDrawerTab (DrawerTab::LayerFX);
    repaint();
}

void AetherAmbientEditor::setDrawerTab (DrawerTab tab)
{
    drawerTab = tab;
    const bool isLayer = (tab == DrawerTab::LayerFX);
    layerTabBtn.setToggleState (isLayer, juce::dontSendNotification);
    studioTabBtn.setToggleState (! isLayer, juce::dontSendNotification);

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &drwEngineBox, &drwPatchBox, &drwBrowsePbBtn, &drwVolK, &drwPanK, &drwSendK,
             &drwRegLoK, &drwRegHiK, &drwFxOnBtn, &drwFxLockBtn })
        c->setVisible (isLayer);

    // Valhalla principle: hide inactive FX controls, show ONLY the selected FX pill's parameters!
    const bool showTape  = isLayer && selectedFxPill == 0;
    const bool showShim  = isLayer && selectedFxPill == 1;
    const bool showCloud = isLayer && selectedFxPill == 2;
    const bool showFilt  = isLayer && selectedFxPill == 3;

    drwTapeMixK.setVisible (showTape);
    drwTapeDelayK.setVisible (showTape);
    drwTapeFbK.setVisible (showTape);

    drwShimMixK.setVisible (showShim);
    drwShimDecayK.setVisible (showShim);
    drwShimFbK.setVisible (showShim);
    drwShimModeBox.setVisible (showShim);

    drwCloudMixK.setVisible (showCloud);
    drwCloudPitchBox.setVisible (showCloud);
    drwCloudFreezeBtn.setVisible (showCloud);

    drwFiltLpK.setVisible (showFilt);
    drwFiltHpK.setVisible (showFilt);

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &stRootBox, &stArcModeBox, &stFirmModeBox, &stArcMinK, &stOrbitDepthK,
             &stFirmDecayK, &stFirmShimK, &stMasterGainK, &stPrimeLoopsBtn, &stSplitStemsBtn,
             &stFirmFreezeBtn, &stPortsBtn, &stPbDirBtn, &stDiceSrcBtn, &stDiceMotBtn,
             &stDiceFxBtn, &stPanicBtn, &midiDragTile, &stClearCapBtn })
        c->setVisible (! isLayer);

    repaint();
}

void AetherAmbientEditor::rebindDrawerForSelectedLayer()
{
    drwSliderAtts.clear();
    drwComboAtts.clear();
    drwButtonAtts.clear();

    const juce::String p = "l" + juce::String (selectedLayer + 1) + "_";
    auto& ap = processor.getAPVTS();

    drwComboAtts.push_back  (std::make_unique<ComboAttach>  (ap, p + "engine", drwEngineBox));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "vol",    drwVolK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "pan",    drwPanK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "send",   drwSendK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "regLo",  drwRegLoK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "regHi",  drwRegHiK));

    static constexpr const char* kOnSuffix[4] = { "tapeOn", "shimOn", "cloudOn", "filtOn" };
    drwButtonAtts.push_back (std::make_unique<ButtonAttach> (ap, p + kOnSuffix[selectedFxPill], drwFxOnBtn));
    drwFxLockBtn.setToggleState (
        processor.getLocks().fxPill[static_cast<size_t> (selectedLayer)][static_cast<size_t> (selectedFxPill)],
        juce::dontSendNotification);

    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "tapeMix",   drwTapeMixK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "tapeDelay", drwTapeDelayK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "tapeFb",    drwTapeFbK));

    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "shimMix",   drwShimMixK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "shimDecay", drwShimDecayK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "shimFb",    drwShimFbK));
    drwComboAtts.push_back  (std::make_unique<ComboAttach>  (ap, p + "shimMode",  drwShimModeBox));

    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "cloudMix",    drwCloudMixK));
    drwComboAtts.push_back  (std::make_unique<ComboAttach>  (ap, p + "cloudPitch",  drwCloudPitchBox));
    drwButtonAtts.push_back (std::make_unique<ButtonAttach> (ap, p + "cloudFreeze", drwCloudFreezeBtn));

    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "filtLp", drwFiltLpK));
    drwSliderAtts.push_back (std::make_unique<SliderAttach> (ap, p + "filtHp", drwFiltHpK));

    refreshDrawerPatchList();
}

void AetherAmbientEditor::refreshDrawerPatchList()
{
    const int eng = std::max (0, drwEngineBox.getSelectedId() - 1);
    drwPatchBox.clear (juce::dontSendNotification);

    if (eng == 0) {
        if (cachedCatalog.empty()) {
            drwPatchBox.addItem ("(Drop .dspreset or set PB Folder)", 1);
            drwPatchBox.setSelectedId (1, juce::dontSendNotification);
        } else {
            const auto curPath = processor.getLayerPianobookPath (selectedLayer);
            int selId = 1;
            for (size_t k = 0; k < cachedCatalog.size(); ++k) {
                drwPatchBox.addItem (cachedCatalog[k].displayName, static_cast<int> (k) + 1);
                if (curPath.isNotEmpty() && cachedCatalog[k].filePath == curPath)
                    selId = static_cast<int> (k) + 1;
            }
            drwPatchBox.setSelectedId (selId, juce::dontSendNotification);
        }
        drwBrowsePbBtn.setEnabled (true);
    } else if (eng >= 1 && eng <= 3) {
        const int n = (eng == 1) ? aether_ambient::ModernPadAdapter::numPresets()
                    : (eng == 2) ? aether_ambient::SixAmAdapter::numPresets()
                                 : aether_ambient::JikaseiAdapter::numPresets();
        for (int k = 0; k < n; ++k) {
            const char* nm = (eng == 1) ? aether_ambient::ModernPadAdapter::presetName (k)
                           : (eng == 2) ? aether_ambient::SixAmAdapter::presetName (k)
                                        : aether_ambient::JikaseiAdapter::presetName (k);
            drwPatchBox.addItem (nm, k + 1);
        }
        const auto* raw = processor.getAPVTS().getRawParameterValue ("l" + juce::String (selectedLayer + 1) + "_preset");
        const int cur = raw != nullptr ? static_cast<int> (std::lround (raw->load())) : 0;
        drwPatchBox.setSelectedId (std::clamp (cur, 0, std::max (0, n - 1)) + 1, juce::dontSendNotification);
        drwBrowsePbBtn.setEnabled (false);
    } else {
        drwPatchBox.addItem ("External MIDI Only", 1);
        drwPatchBox.setSelectedId (1, juce::dontSendNotification);
        drwBrowsePbBtn.setEnabled (false);
    }
}

void AetherAmbientEditor::syncProfileButtons()
{
    const auto* raw = processor.getAPVTS().getRawParameterValue ("profile");
    const int cur = raw != nullptr ? static_cast<int> (std::lround (raw->load())) : 0;
    for (int i = 0; i < 4; ++i)
        profileBtns[static_cast<size_t> (i)].setToggleState (i == cur, juce::dontSendNotification);
}

void AetherAmbientEditor::syncOrbitButtons()
{
    const auto* raw = processor.getAPVTS().getRawParameterValue ("orbitMode");
    const int cur = raw != nullptr ? static_cast<int> (std::lround (raw->load())) : 1;
    for (int i = 0; i < 6; ++i)
        orbitBtns[static_cast<size_t> (i)].setToggleState (i == cur, juce::dontSendNotification);
}

void AetherAmbientEditor::openPianobookFolderChooser()
{
    chooser = std::make_unique<juce::FileChooser> (
        "Select Pianobook Libraries Folder", processor.getRack().getPianobookFolder());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe = juce::Component::SafePointer<AetherAmbientEditor> (this)] (const juce::FileChooser& fc) {
        if (safe == nullptr || safe->closing) return;
        const auto dir = fc.getResult();
        if (dir.isDirectory())
            safe->processor.getRack().setPianobookFolder (dir);
    });
}

void AetherAmbientEditor::openPianobookFileChooser (int layerIdx)
{
    chooser = std::make_unique<juce::FileChooser> (
        "Load Pianobook Instrument (.dspreset / .dslibrary)",
        processor.getRack().getPianobookFolder(),
        "*.dspreset;*.dslibrary;*.zip");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<AetherAmbientEditor> (this), layerIdx] (const juce::FileChooser& fc) {
        if (safe == nullptr || safe->closing) return;
        const auto f = fc.getResult();
        if (f.existsAsFile()) {
            safe->processor.loadCustomPianobookFile (layerIdx, f);
            safe->refreshDrawerPatchList();
        }
    });
}

bool AetherAmbientEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (isPianobookFile (f)) return true;
    return false;
}

void AetherAmbientEditor::fileDragEnter (const juce::StringArray&, int x, int y)
{
    dragHover = true;
    dragHoverLayer = -1;
    for (int i = 0; i < 4; ++i)
        if (cardRects[static_cast<size_t> (i)].contains (x, y)) dragHoverLayer = i;
    repaint();
}

void AetherAmbientEditor::fileDragMove (const juce::StringArray&, int x, int y)
{
    dragHoverLayer = -1;
    for (int i = 0; i < 4; ++i)
        if (cardRects[static_cast<size_t> (i)].contains (x, y)) dragHoverLayer = i;
    repaint();
}

void AetherAmbientEditor::fileDragExit (const juce::StringArray&)
{
    dragHover = false;
    dragHoverLayer = -1;
    repaint();
}

void AetherAmbientEditor::filesDropped (const juce::StringArray& files, int x, int y)
{
    dragHover = false;
    int target = selectedLayer;
    for (int i = 0; i < 4; ++i)
        if (cardRects[static_cast<size_t> (i)].contains (x, y)) { target = i; break; }
    dragHoverLayer = -1;

    for (const auto& f : files) {
        if (isPianobookFile (f)) {
            processor.loadCustomPianobookFile (target, juce::File (f));
            selectLayerAndFx (target, selectedFxPill);
            break;
        }
    }
    repaint();
}

void AetherAmbientEditor::timerCallback()
{
    if (closing) return;

    const int catVer = processor.getRack().getCatalogVersion();
    if (catVer != lastCatalogVersion) {
        lastCatalogVersion = catVer;
        cachedCatalog = processor.getRack().getCatalogSnapshot();
        refreshDrawerPatchList();
    }

    orbitCanvas.tick30Hz();
    orbitCanvas.repaint();
    if (drawerTab == DrawerTab::StudioMidi)
        midiDragTile.repaint();

    undoBtn.setEnabled (processor.canUndo());
    stPortsBtn.setToggleState (processor.isVirtualMidiPortsEnabled(), juce::dontSendNotification);

    // Reflect per-layer FX pill active states cleanly on the 4 Layer Cards
    static constexpr const char* kOnSuffix[4] = { "tapeOn", "shimOn", "cloudOn", "filtOn" };
    for (int i = 0; i < 4; ++i) {
        for (int f = 0; f < 4; ++f) {
            const auto* raw = processor.getAPVTS().getRawParameterValue ("l" + juce::String (i + 1) + "_" + kOnSuffix[f]);
            const bool active = raw != nullptr && raw->load() >= 0.5f;
            layerCards[static_cast<size_t> (i)].fxPills[static_cast<size_t> (f)].setToggleState (active, juce::dontSendNotification);
        }
    }

    // Keep Arc Progress knob visually tracking Auto Arc when not in Manual mode
    const auto* amRaw = processor.getAPVTS().getRawParameterValue ("arcMode");
    if (amRaw != nullptr && static_cast<int> (std::lround (amRaw->load())) != 3) {
        const float p = processor.getTelemetry().arcProgress.load (std::memory_order_relaxed);
        macroKnobs[4].setValue (p, juce::dontSendNotification);
    }

    repaint();
}

void AetherAmbientEditor::paint (juce::Graphics& g)
{
    g.fillAll (bgDeep);

    // --- Header ---
    g.setColour (bgHeader);
    g.fillRect (0, 0, kW, kHdrH);
    g.setColour (borderCol);
    g.drawHorizontalLine (kHdrH - 1, 0.0f, static_cast<float> (kW));

    g.setColour (txtBright);
    g.setFont (juce::Font (juce::FontOptions (14.5f, juce::Font::bold)));
    g.drawText ("AETHER AMBIENT", 14, 9, 148, 18, juce::Justification::centredLeft);
    g.setColour (colCyan.withAlpha (0.80f));
    g.setFont (juce::Font (juce::FontOptions (9.0f, juce::Font::bold)));
    g.drawText ("GENERATIVE  STUDIO  v2", 14, 28, 148, 13, juce::Justification::centredLeft);

    // Header CPU % & Master Mix label
    const float cpu = processor.getCpuLoadPercent();
    g.setColour (bgInset);
    g.fillRoundedRectangle (static_cast<float> (kW - 64), 13.0f, 52.0f, 24.0f, 5.0f);
    g.setColour (cpu > 55.0f ? colCoral : borderCol);
    g.drawRoundedRectangle (static_cast<float> (kW - 64), 13.0f, 52.0f, 24.0f, 5.0f, 1.0f);
    g.setColour (cpu > 55.0f ? colCoral : txtDim);
    g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    g.drawText (juce::String (juce::roundToInt (cpu)) + "%", kW - 64, 13, 52, 24, juce::Justification::centred);

    // --- 4 Calm Layer Cards (Right of Orbit Canvas) ---
    for (int i = 0; i < 4; ++i) {
        const auto cr = cardRects[static_cast<size_t> (i)];
        const bool isSel = (drawerTab == DrawerTab::LayerFX && selectedLayer == i);
        const auto accent = kLayerColors[static_cast<size_t> (i)];

        g.setColour (isSel ? bgCardSel : bgCard);
        g.fillRoundedRectangle (cr.toFloat(), 9.0f);
        g.setColour (isSel ? accent.withAlpha (0.78f) : borderCol);
        g.drawRoundedRectangle (cr.toFloat().reduced (0.5f), 9.0f, isSel ? 1.4f : 1.0f);

        // Role accent bar
        g.setColour (accent);
        g.fillRoundedRectangle (static_cast<float> (cr.getX() + 10), static_cast<float> (cr.getY() + 11), 3.0f, 14.0f, 1.5f);

        g.setColour (txtBright);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText (kLayerRoles[i], cr.getX() + 19, cr.getY() + 9, 134, 18, juce::Justification::centredLeft);

        // Source name summary pill
        const juce::String p = "l" + juce::String (i + 1) + "_";
        const int eng = static_cast<int> (std::lround (processor.getAPVTS().getRawParameterValue (p + "engine")->load()));
        const int pr  = static_cast<int> (std::lround (processor.getAPVTS().getRawParameterValue (p + "preset")->load()));
        juce::String srcText;
        if (eng == 0) {
            const auto pbName = processor.getRack().getBayPianobookName (i);
            srcText = processor.getRack().isBayLoading (i) ? "PB: Loading..."
                    : (pbName.isNotEmpty() ? ("PB: " + pbName) : "PB: (Drop / Pick)");
        } else if (eng == 1) srcText = "Modern Pad: " + juce::String (aether_ambient::ModernPadAdapter::presetName (pr));
        else if (eng == 2)   srcText = "6AM: "        + juce::String (aether_ambient::SixAmAdapter::presetName (pr));
        else if (eng == 3)   srcText = "Jikasei: "    + juce::String (aether_ambient::JikaseiAdapter::presetName (pr));
        else                 srcText = "MIDI Only";

        g.setColour (bgInset);
        g.fillRoundedRectangle (static_cast<float> (cr.getX() + 156), static_cast<float> (cr.getY() + 8), 268.0f, 22.0f, 5.0f);
        g.setColour (txtDim);
        g.setFont (juce::Font (juce::FontOptions (10.5f)));
        g.drawText (srcText, cr.getX() + 164, cr.getY() + 8, 254, 22, juce::Justification::centredLeft, true);

        // Register badge + live activity meter bar
        const int lo = static_cast<int> (std::lround (processor.getAPVTS().getRawParameterValue (p + "regLo")->load()));
        const int hi = static_cast<int> (std::lround (processor.getAPVTS().getRawParameterValue (p + "regHi")->load()));
        g.setColour (txtMuted);
        g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        g.drawText (noteName (lo) + " - " + noteName (hi), cr.getX() + 18, cr.getY() + 46, 92, 18, juce::Justification::centredLeft);

        // Live audio level meter (right of FX pills)
        const float pk = std::clamp (processor.getRack().bayPeak (i) * 1.4f, 0.0f, 1.0f);
        const float mx = static_cast<float> (cr.getRight() - 96);
        const float my = static_cast<float> (cr.getY() + 52);
        g.setColour (bgInset);
        g.fillRoundedRectangle (mx, my, 82.0f, 7.0f, 3.5f);
        g.setColour (accent);
        g.fillRoundedRectangle (mx, my, 82.0f * pk, 7.0f, 3.5f);
    }

    // --- Macro Bar Card ---
    const juce::Rectangle<int> macroArea (14, 444, kW - 28, 108);
    g.setColour (bgCard);
    g.fillRoundedRectangle (macroArea.toFloat(), 10.0f);
    g.setColour (borderCol);
    g.drawRoundedRectangle (macroArea.toFloat().reduced (0.5f), 10.0f, 1.0f);

    static constexpr const char* kMacroLabels[5] = { "MA / DENSITY", "DRIFT", "TAPE AGE", "SPACE / SHIMMER", "ARC PROGRESS" };
    for (int i = 0; i < 5; ++i) {
        const auto kb = macroKnobs[static_cast<size_t> (i)].getBounds();
        g.setColour (txtDim);
        g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
        g.drawText (kMacroLabels[i], kb.getX() - 18, macroArea.getY() + 7, kb.getWidth() + 36, 13, juce::Justification::centred);
    }

    // --- Inline Drawer Card ---
    const juce::Rectangle<int> drwArea (14, 562, kW - 28, 184);
    g.setColour (bgCard);
    g.fillRoundedRectangle (drwArea.toFloat(), 10.0f);
    g.setColour (borderCol);
    g.drawRoundedRectangle (drwArea.toFloat().reduced (0.5f), 10.0f, 1.0f);

    auto drawCap = [&] (const juce::Slider& s, const char* txt) {
        if (! s.isVisible()) return;
        const auto b = s.getBounds();
        g.setColour (txtDim);
        g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
        g.drawText (txt, b.getX() - 10, b.getY() - 13, b.getWidth() + 20, 12, juce::Justification::centred);
    };

    if (drawerTab == DrawerTab::LayerFX) {
        const auto accent = kLayerColors[static_cast<size_t> (selectedLayer)];
        g.setColour (accent);
        g.fillRoundedRectangle (static_cast<float> (drwArea.getX() + 12), static_cast<float> (drwArea.getY() + 11), 3.0f, 14.0f, 1.5f);
        g.setColour (txtBright);
        g.setFont (juce::Font (juce::FontOptions (11.5f, juce::Font::bold)));
        g.drawText (juce::String (kLayerRoles[selectedLayer]) + "   -   SOURCE & REGISTER",
                    drwArea.getX() + 22, drwArea.getY() + 9, 340, 18, juce::Justification::centredLeft);

        g.setColour (borderCol.withAlpha (0.7f));
        g.drawVerticalLine (580, static_cast<float> (drwArea.getY() + 14), static_cast<float> (drwArea.getBottom() - 14));

        static constexpr const char* kFxTitles[4] = {
            "PER-LAYER  TAPE  DISINTEGRATION  (FRIPPERTRONICS / BASINSKI)",
            "PER-LAYER  ENO / LANOIS  SHIMMER  (8-LINE FDN + OLA SHIFTER)",
            "PER-LAYER  GRANULAR  /  SPECTRAL  CLOUD",
            "PER-LAYER  DISTANCE  FILTER  &  DEPTH"
        };
        g.setColour (txtBright);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText (kFxTitles[selectedFxPill], 600, drwArea.getY() + 9, 440, 18, juce::Justification::centredLeft);

        drawCap (drwVolK,   "VOL");
        drawCap (drwPanK,   "PAN");
        drawCap (drwSendK,  "FIRM SEND");
        drawCap (drwRegLoK, "REG LO");
        drawCap (drwRegHiK, "REG HI");

        drawCap (drwTapeMixK,   "TAPE MIX");
        drawCap (drwTapeDelayK, "LOOP SEC");
        drawCap (drwTapeFbK,    "DECAY/FRZ");
        drawCap (drwShimMixK,   "SHIM MIX");
        drawCap (drwShimDecayK, "RT60 DECAY");
        drawCap (drwShimFbK,    "SHIM FB");
        drawCap (drwCloudMixK,  "CLOUD MIX");
        drawCap (drwFiltLpK,    "DISTANCE LP");
        drawCap (drwFiltHpK,    "CLEAN HP");
    } else {
        g.setColour (colViolet);
        g.fillRoundedRectangle (static_cast<float> (drwArea.getX() + 12), static_cast<float> (drwArea.getY() + 11), 3.0f, 14.0f, 1.5f);
        g.setColour (txtBright);
        g.setFont (juce::Font (juce::FontOptions (11.5f, juce::Font::bold)));
        g.drawText ("STUDIO  -  ARC,  FIRMAMENT  MASTER  BUS,  DOMAIN  DICE  &  4-TRACK  MIDI",
                    drwArea.getX() + 22, drwArea.getY() + 9, 640, 18, juce::Justification::centredLeft);

        drawCap (stArcMinK,     "ARC MIN");
        drawCap (stOrbitDepthK, "ORBIT %");
        drawCap (stFirmDecayK,  "SPACE DEC");
        drawCap (stFirmShimK,   "SPACE SHM");
        drawCap (stMasterGainK, "MASTER");
    }
}

void AetherAmbientEditor::paintOverChildren (juce::Graphics& g)
{
    if (dragHover) {
        g.setColour (colAmber.withAlpha (0.10f));
        g.fillAll();
        if (dragHoverLayer >= 0 && dragHoverLayer < 4) {
            g.setColour (colAmber);
            g.drawRoundedRectangle (cardRects[static_cast<size_t> (dragHoverLayer)].toFloat().reduced (1.0f), 9.0f, 2.5f);
        }
        g.setColour (txtBright);
        g.setFont (juce::Font (juce::FontOptions (16.0f, juce::Font::bold)));
        g.drawText ("Drop Pianobook .dspreset / .dslibrary onto any Layer Card",
                    20, 12, kW - 40, 26, juce::Justification::centred);
    }
}

void AetherAmbientEditor::mouseDown (const juce::MouseEvent& e)
{
    for (int i = 0; i < 4; ++i) {
        if (cardRects[static_cast<size_t> (i)].contains (e.getPosition())) {
            selectLayerAndFx (i, selectedFxPill);
            return;
        }
    }
}

void AetherAmbientEditor::resized()
{
    // --- Header (50 px) ---
    prevPresetBtn.setBounds (166, 12, 24, 26);
    presetBox.setBounds     (192, 12, 198, 26);
    nextPresetBtn.setBounds (392, 12, 24, 26);

    for (int i = 0; i < 4; ++i)
        profileBtns[static_cast<size_t> (i)].setBounds (428 + i * 62, 12, 58, 26);

    moodBox.setBounds   (684, 12, 102, 26);
    mutateBtn.setBounds (794, 12, 74,  26);
    randomBtn.setBounds (872, 12, 72,  26);
    undoBtn.setBounds   (948, 12, 46,  26);
    freeRunBtn.setBounds(1000, 12, 44, 26);
    mixLockBtn.setBounds(1050, 14, 20, 22);
    masterMixK.setBounds(1072, 6,  38, 38);

    // --- Middle Split: Left Orbit Canvas (556x376), Right 4 Layer Cards (584x376) ---
    orbitCanvas.setBounds (14, 60, 556, 376);
    for (int i = 0; i < 6; ++i)
        orbitBtns[static_cast<size_t> (i)].setBounds (24 + i * 74, 70, 70, 22);
    newPieceBtn.setBounds (478, 70, 82, 22);

    const int rx = 582;
    const int rw = kW - rx - 14; // 584 px
    const int ch = 88;
    for (int i = 0; i < 4; ++i) {
        const int cy = 60 + i * (ch + 8);
        cardRects[static_cast<size_t> (i)] = { rx, cy, rw, ch };
        auto& lc = layerCards[static_cast<size_t> (i)];

        lc.muteBtn.setBounds (rx + rw - 92, cy + 8, 26, 22);
        lc.soloBtn.setBounds (rx + rw - 62, cy + 8, 26, 22);
        lc.lockBtn.setBounds (rx + rw - 32, cy + 8, 22, 22);

        for (int f = 0; f < 4; ++f)
            lc.fxPills[static_cast<size_t> (f)].setBounds (rx + 124 + f * 86, cy + 44, 80, 24);
    }

    // --- Macro Bar (5 big 64px knobs + lock toggles + Drawer switch) ---
    const int macroTop = 444;
    for (int i = 0; i < 5; ++i) {
        const int mx = 42 + i * 184;
        macroKnobs[static_cast<size_t> (i)].setBounds (mx, macroTop + 21, 84, 80);
        macroLocks[static_cast<size_t> (i)].setBounds (mx + 88, macroTop + 34, 22, 22);
    }
    layerTabBtn.setBounds  (kW - 150, macroTop + 18, 122, 32);
    studioTabBtn.setBounds (kW - 150, macroTop + 58, 122, 32);

    // --- Inline Drawer (14, 562, kW-28, 184) ---
    const int dy = 562;
    drwEngineBox.setBounds   (28,  dy + 40, 126, 26);
    drwPatchBox.setBounds    (160, dy + 40, 344, 26);
    drwBrowsePbBtn.setBounds (510, dy + 40, 44,  26);

    drwVolK.setBounds   (32,  dy + 94, 92, 78);
    drwPanK.setBounds   (136, dy + 94, 92, 78);
    drwSendK.setBounds  (240, dy + 94, 92, 78);
    drwRegLoK.setBounds (348, dy + 94, 92, 78);
    drwRegHiK.setBounds (452, dy + 94, 92, 78);

    drwFxOnBtn.setBounds   (600, dy + 40, 78, 26);
    drwFxLockBtn.setBounds (686, dy + 40, 74, 26);

    drwTapeMixK.setBounds   (610, dy + 94, 110, 78);
    drwTapeDelayK.setBounds (740, dy + 94, 110, 78);
    drwTapeFbK.setBounds    (870, dy + 94, 110, 78);

    drwShimMixK.setBounds    (604, dy + 94, 100, 78);
    drwShimDecayK.setBounds  (718, dy + 94, 100, 78);
    drwShimFbK.setBounds     (832, dy + 94, 100, 78);
    drwShimModeBox.setBounds (956, dy + 114, 148, 28);

    drwCloudMixK.setBounds      (610, dy + 94, 110, 78);
    drwCloudPitchBox.setBounds  (748, dy + 114, 140, 28);
    drwCloudFreezeBtn.setBounds (910, dy + 114, 96, 28);

    drwFiltLpK.setBounds (620, dy + 94, 120, 78);
    drwFiltHpK.setBounds (770, dy + 94, 120, 78);

    // Mode B: Studio & MIDI
    stRootBox.setBounds       (28,  dy + 40, 72, 26);
    stArcModeBox.setBounds    (106, dy + 40, 108, 26);
    stPrimeLoopsBtn.setBounds (220, dy + 40, 96, 26);
    stSplitStemsBtn.setBounds (322, dy + 40, 96, 26);
    stFirmModeBox.setBounds   (428, dy + 40, 112, 26);
    stFirmFreezeBtn.setBounds (546, dy + 40, 96, 26);

    stArcMinK.setBounds     (30,  dy + 96, 86, 76);
    stOrbitDepthK.setBounds (124, dy + 96, 86, 76);
    stFirmDecayK.setBounds  (222, dy + 96, 86, 76);
    stFirmShimK.setBounds   (316, dy + 96, 86, 76);
    stMasterGainK.setBounds (410, dy + 96, 86, 76);

    stDiceSrcBtn.setBounds (512, dy + 86, 108, 24);
    stDiceMotBtn.setBounds (512, dy + 114, 108, 24);
    stDiceFxBtn.setBounds  (512, dy + 142, 108, 24);

    stPortsBtn.setBounds    (640, dy + 40, 96, 26);
    stPbDirBtn.setBounds    (742, dy + 40, 88, 26);
    stPanicBtn.setBounds    (836, dy + 40, 72, 26);
    stClearCapBtn.setBounds (1076, dy + 40, 72, 26);

    midiDragTile.setBounds (640, dy + 78, kW - 672, 86);
}
