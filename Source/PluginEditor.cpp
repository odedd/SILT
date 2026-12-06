#include "PluginEditor.h"
#include <BinaryData.h>

// Everything is laid out in logical pixels (the 100% size in design/NOTES.md).
// Surfaces, knob bodies, lamps, switches, buttons and bezels are bitmaps from
// design/assets; only what moves or reads out (pointers, arcs, text, meters)
// is drawn live on top of them.
namespace
{
using namespace juce;
using silt::params::Def;

constexpr float kArcStart = MathConstants<float>::pi * 1.25f, kArcEnd = MathConstants<float>::pi * 2.75f;
constexpr int kHeaderH = 84, kCardH = 230, kFaceW = 128, kTabW = 44, kGap = 2, kEdge = 4, kShelfH = 124, kRenderH = 56;
constexpr float kScales[3] = { 0.75f, 1.0f, 1.5f };

//==============================================================================
struct Skin
{
    Image panel, header, module, drawer, tab, knobAge, knobFace, knobSmall, lightOn, lightOff, ceilOn, ceilOff,
          switchA, switchB, buttonUp, buttonDown, selectorBg, selectorThumb, vuBg, barBg, display, logo;

    const Colour label { 0xff0C0C0C }, value { 0xff033129 }, reverse { 0xffE5D7BA }, accent { 0xffC8F47C },
                 ghost { 0xffB04924 }, rule { 0xffA4AC98 }, orange { 0xffFFAF78 }, muted { 0xff47594C }, off { 0xffBBC2B1 };

    float pixelScale = 2.0f;   // device pixels per logical pixel

    Skin()
    {
       #define SILT_IMG(member, file) member = ImageCache::getFromMemory (BinaryData::file##_png, BinaryData::file##_pngSize)
        SILT_IMG (panel, panel_bg);       SILT_IMG (header, header_bg);     SILT_IMG (module, module_bg);
        SILT_IMG (drawer, drawer_bg);     SILT_IMG (tab, tab_bg);           SILT_IMG (knobAge, knob_age);
        SILT_IMG (knobFace, knob_face);   SILT_IMG (knobSmall, knob_small); SILT_IMG (lightOn, light_on);
        SILT_IMG (lightOff, light_off);   SILT_IMG (ceilOn, ceiling_on);    SILT_IMG (ceilOff, ceiling_off);
        SILT_IMG (switchA, switch_a);     SILT_IMG (switchB, switch_b);     SILT_IMG (buttonUp, button_up);
        SILT_IMG (buttonDown, button_down); SILT_IMG (selectorBg, selector_bg); SILT_IMG (selectorThumb, selector_thumb);
        SILT_IMG (vuBg, meter_vu_bg);     SILT_IMG (barBg, meter_bar_bg);   SILT_IMG (display, display_bg);
        SILT_IMG (logo, logo);
       #undef SILT_IMG
    }

   #if JUCE_MAC
    static constexpr const char* kUiFace = "Helvetica Neue";
    static constexpr const char* kMonoFace = "Menlo";
   #elif JUCE_WINDOWS
    static constexpr const char* kUiFace = "Segoe UI";
    static constexpr const char* kMonoFace = "Consolas";
   #else
    static constexpr const char* kUiFace = "Liberation Sans";
    static constexpr const char* kMonoFace = "Liberation Mono";
   #endif
    Font ui (float size, bool bold = false) const   { return Font (FontOptions (kUiFace, size, bold ? Font::bold : Font::plain)); }
    Font mono (float size, bool bold = false) const { return Font (FontOptions (kMonoFace, size, bold ? Font::bold : Font::plain)); }

    void setPixelScale (float s)
    {
        if (std::abs (s - pixelScale) > 0.01f) { pixelScale = s; cache.clear(); }
    }

    // Draws a bitmap at a logical rectangle from a copy pre-scaled to device
    // pixels, so the big source images are resampled once, not on every paint.
    void draw (Graphics& g, const Image& src, Rectangle<float> dest)
    {
        const int pw = jmax (1, roundToInt (dest.getWidth() * pixelScale)), ph = jmax (1, roundToInt (dest.getHeight() * pixelScale));
        if (pw >= src.getWidth()) { g.drawImage (src, dest); return; }
        auto& scaled = cache[{ &src, pw, ph }];
        if (scaled.isNull())
            scaled = src.rescaled (pw, ph, Graphics::highResamplingQuality);
        g.drawImage (scaled, dest);
    }

    // Nine-slice for the long surfaces (4 source pixels per logical pixel): the
    // rims keep their size and the middle is cropped rather than stretched.
    void slice (Graphics& g, const Image& src, Rectangle<int> d, int capX, int capY = -1)
    {
        if (capY < 0) capY = capX;
        const int sw = src.getWidth() / 4, sh = src.getHeight() / 4;
        const int cx = jmin (capX, d.getWidth() / 2, sw / 2), cy = jmin (capY, d.getHeight() / 2, sh / 2);
        const int dx[4] = { 0, cx, d.getWidth() - cx, d.getWidth() }, dy[4] = { 0, cy, d.getHeight() - cy, d.getHeight() };
        const int midW = jmin (sw - 2 * cx, d.getWidth() - 2 * cx), midH = jmin (sh - 2 * cy, d.getHeight() - 2 * cy);
        const int sx[4] = { 0, cx, cx + midW, sw }, sy[4] = { 0, cy, cy + midH, sh };
        const int sxr[3] = { 0, cx, sw - cx }, syr[3] = { 0, cy, sh - cy };
        Graphics::ScopedSaveState save (g);
        g.setImageResamplingQuality (Graphics::highResamplingQuality);
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i)
            {
                const int w = dx[i + 1] - dx[i], h = dy[j + 1] - dy[j];
                if (w <= 0 || h <= 0) continue;
                const int srcW = i == 1 ? sx[2] - sx[1] : cx, srcH = j == 1 ? sy[2] - sy[1] : cy;
                g.drawImage (src, d.getX() + dx[i], d.getY() + dy[j], w, h, sxr[i] * 4, syr[j] * 4, srcW * 4, srcH * 4);
            }
    }

private:
    std::map<std::tuple<const Image*, int, int>, Image> cache;
};

// What every widget paints from: the stored values and what AGE turns them into.
struct UiState
{
    silt::Settings s;
    silt::Effective e;
};

void setParam (RangedAudioParameter& p, float realValue)
{
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.convertTo0to1 (realValue));
    p.endChangeGesture();
}
float realValue (const RangedAudioParameter& p) { return p.convertFrom0to1 (p.getValue()); }

//==============================================================================
class Dial final : public Component
{
public:
    Dial (SiltProcessor& p, Skin& sk, const UiState& st, const char* id, const Image& body, int moduleIndex)
        : proc (p), skin (sk), ui (st), def (p.def (id)), param (p.param (id)), image (body), module (moduleIndex)
    {
        setRepaintsOnMouseActivity (true);
        bipolar = def.lo < 0.0f && std::abs (def.lo + def.hi) < 1.0e-4f;
    }

    bool onDark = false;
    std::function<void()> onContext;

    String text() const { return silt::params::formatValue (def, realValue (param)); }
    bool dimmed() const { return module >= 0 && ! ui.s.on[module]; }

    // Where AGE has moved this control to (normalised), or -1 when it has not.
    float ghost() const
    {
        if (module < 0 || module >= silt::mSpeaker || ui.s.ageExclude[module] || dimmed()) return -1.0f;
        const String id (def.id);
        double v;
        if (id == "noise")        v = ui.e.noiseLevel;
        else if (id == "drive")   v = ui.e.drive;
        else if (id == "muffle")  v = ui.e.muffleHz;
        else if (id == "thin")    v = ui.e.thinHz;
        else if (id == "squash")  v = ui.e.squash;
        else if (id == "rate")    v = ui.e.rateHz;
        else if (id == "wobble")  v = ui.e.wobble;
        else return -1.0f;
        const float n = param.convertTo0to1 ((float) v);
        return std::abs (n - param.getValue()) > 0.004f ? n : -1.0f;
    }

    void paint (Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        const float w = jmin (b.getWidth(), b.getHeight()), u = w / 96.0f;
        const auto sq = b.withSizeKeepingCentre (w, w);
        const auto c = sq.getCentre();
        const bool dim = dimmed();

        g.setOpacity (dim ? 0.6f : 1.0f);
        skin.draw (g, image, sq);
        g.setOpacity (1.0f);

        const float n = param.getValue(), angle = kArcStart + n * (kArcEnd - kArcStart);
        auto arc = [&] (float radius, float from, float to, float width, Colour col)
        {
            Path p;
            p.addCentredArc (c.x, c.y, radius * u, radius * u, 0.0f, jmin (from, to), jmax (from, to), true);
            g.setColour (col);
            g.strokePath (p, PathStrokeType (jmax (1.0f, width * u), PathStrokeType::curved, PathStrokeType::rounded));
        };
        arc (39.0f, kArcStart, kArcEnd, 3.0f, onDark ? skin.reverse.withAlpha (0.25f) : skin.rule);
        const float from = bipolar ? 0.5f * (kArcStart + kArcEnd) : kArcStart;
        if (std::abs (angle - from) > 0.01f)
            arc (39.0f, from, angle, 4.0f, dim ? skin.muted.withAlpha (0.6f) : (onDark ? skin.accent : skin.value));

        const float gh = ghost();
        if (gh >= 0.0f)
        {
            const float ga = kArcStart + gh * (kArcEnd - kArcStart);
            arc (45.0f, angle, ga, 2.0f, skin.ghost);
            const auto dot = c.getPointOnCircumference (45.0f * u, ga);
            g.fillEllipse (Rectangle<float> (5.0f * u, 5.0f * u).withCentre (dot));
        }

        g.setColour (dim ? skin.reverse.withAlpha (0.6f) : skin.reverse);
        g.drawLine (Line<float> (c.getPointOnCircumference (14.0f * u, angle), c.getPointOnCircumference (29.0f * u, angle)),
                    jmax (1.5f, 3.0f * u));
        // rounded pointer ends
        if (isMouseOverOrDragging())
        {
            g.setColour ((onDark ? skin.reverse : skin.label).withAlpha (0.35f));
            g.drawEllipse (Rectangle<float> (68.0f * u, 68.0f * u).withCentre (c), 1.5f);
        }
    }

    void mouseDown (const MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { if (onContext) onContext(); return; }
        dragging = true;
        lastY = e.position.y;
        param.beginChangeGesture();
    }
    void mouseDrag (const MouseEvent& e) override
    {
        if (! dragging) return;
        const float dy = lastY - e.position.y;
        lastY = e.position.y;
        float n = jlimit (0.0f, 1.0f, param.getValue() + dy / (e.mods.isShiftDown() ? 1600.0f : 180.0f));
        param.setValueNotifyingHost (n);
        repaint();
        if (auto* p = getParentComponent()) p->repaint();
    }
    void mouseUp (const MouseEvent&) override
    {
        if (dragging) param.endChangeGesture();
        dragging = false;
    }
    void mouseDoubleClick (const MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu()) setParam (param, param.convertFrom0to1 (param.getDefaultValue()));
    }
    void mouseWheelMove (const MouseEvent&, const MouseWheelDetails& wheel) override
    {
        setParam (param, param.convertFrom0to1 (jlimit (0.0f, 1.0f, param.getValue() + wheel.deltaY * 0.15f)));
    }

    SiltProcessor& proc;
    Skin& skin;
    const UiState& ui;
    const Def& def;
    RangedAudioParameter& param;
    const Image& image;
    const int module;

private:
    bool bipolar = false, dragging = false;
    float lastY = 0.0f;
};

//==============================================================================
// A row of options on the graphite bed with the ivory cap behind the selection.
class Segments final : public Component
{
public:
    Segments (Skin& sk, StringArray options) : skin (sk), items (std::move (options)) {}

    std::function<int()> get;
    std::function<void (int)> set;
    std::function<void()> onContext;

    void bind (RangedAudioParameter& p)
    {
        get = [&p] { return roundToInt (realValue (p)); };
        set = [&p] (int i) { setParam (p, (float) i); };
    }

    void paint (Graphics& g) override
    {
        skin.slice (g, skin.selectorBg, getLocalBounds(), 8);
        const int sel = get ? get() : 0;
        const float segW = (float) getWidth() / (float) items.size();
        g.setFont (skin.ui (12.0f, true));
        for (int i = 0; i < items.size(); ++i)
        {
            const Rectangle<float> cell (segW * (float) i, 0.0f, segW, (float) getHeight());
            if (i == sel) skin.draw (g, skin.selectorThumb, cell.reduced (2.0f));
            g.setColour (i == sel ? skin.label : skin.reverse);
            g.drawFittedText (items[i], cell.reduced (4.0f, 0.0f).toNearestInt(), Justification::centred, 1, 0.8f);
        }
    }
    void mouseDown (const MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) { if (onContext) onContext(); return; }
        if (set) set (jlimit (0, items.size() - 1, (int) (e.position.x / ((float) getWidth() / (float) items.size()))));
        repaint();
    }

private:
    Skin& skin;
    StringArray items;
};

class PushButton final : public Component
{
public:
    PushButton (Skin& sk, String t) : skin (sk), text (std::move (t)) {}
    std::function<void()> onClick;
    std::function<void (bool)> onState;     // momentaries
    String text;

    void paint (Graphics& g) override
    {
        skin.draw (g, down ? skin.buttonDown : skin.buttonUp, getLocalBounds().toFloat());
        g.setColour (skin.label);
        g.setFont (skin.ui (12.0f, true));
        g.drawFittedText (text, getLocalBounds().reduced (6, 0).translated (0, down ? 1 : 0), Justification::centred, 1, 0.8f);
    }
    void mouseDown (const MouseEvent&) override  { down = true; if (onState) onState (true); repaint(); }
    void mouseUp (const MouseEvent& e) override
    {
        down = false;
        if (onState) onState (false);
        if (onClick && getLocalBounds().contains (e.getPosition())) onClick();
        repaint();
    }

private:
    Skin& skin;
    bool down = false;
};

class SlideSwitch final : public Component
{
public:
    SlideSwitch (Skin& sk, RangedAudioParameter& p) : skin (sk), param (p) {}
    void paint (Graphics& g) override { skin.draw (g, param.getValue() >= 0.5f ? skin.switchB : skin.switchA, getLocalBounds().toFloat()); }
    void mouseDown (const MouseEvent&) override { setParam (param, param.getValue() >= 0.5f ? 0.0f : 1.0f); repaint(); }

private:
    Skin& skin;
    RangedAudioParameter& param;
};

// Recessed numeric readout: drag to change, double-click to reset.
class ValueBox final : public Component
{
public:
    ValueBox (Skin& sk, RangedAudioParameter& p, const Def& d) : skin (sk), param (p), def (d) {}
    std::function<String()> textOverride;

    void paint (Graphics& g) override
    {
        skin.slice (g, skin.display, getLocalBounds(), 8);
        String t = textOverride ? textOverride() : String();
        if (t.isEmpty()) t = silt::params::formatValue (def, realValue (param));
        g.setColour (skin.reverse);
        g.setFont (skin.mono (12.0f, true));
        g.drawFittedText (t, getLocalBounds().reduced (5, 0), Justification::centred, 1, 0.75f);
    }
    void mouseDown (const MouseEvent& e) override { lastY = e.position.y; param.beginChangeGesture(); }
    void mouseDrag (const MouseEvent& e) override
    {
        const float dy = lastY - e.position.y;
        lastY = e.position.y;
        param.setValueNotifyingHost (jlimit (0.0f, 1.0f, param.getValue() + dy / (e.mods.isShiftDown() ? 6000.0f : 400.0f)));
        repaint();
    }
    void mouseUp (const MouseEvent&) override { param.endChangeGesture(); }
    void mouseDoubleClick (const MouseEvent&) override { setParam (param, param.convertFrom0to1 (param.getDefaultValue())); }

private:
    Skin& skin;
    RangedAudioParameter& param;
    const Def& def;
    float lastY = 0.0f;
};

//==============================================================================
struct CardInfo { const char* title; const char* dialId; const char* label; const char* onId; int module; };

const CardInfo kCards[SiltProcessor::kNumCards] = {
    { "INPUT",   "in_trim", "Trim",    nullptr,      -1 },
    { "NOISE",   "noise",   "Noise",   "noise_on",   silt::mNoise },
    { "DRIVE",   "drive",   "Drive",   "drive_on",   silt::mDrive },
    { "TONE",    "muffle",  "Muffle",  "tone_on",    silt::mTone },
    { "SQUASH",  "squash",  "Amount",  "squash_on",  silt::mSquash },
    { "CRUSH",   "rate",    "Rate",    "crush_on",   silt::mCrush },
    { "WOBBLE",  "wobble",  "Wobble",  "wobble_on",  silt::mWobble },
    { "SPEAKER", "speaker", "Speaker", "speaker_on", silt::mSpeaker },
    { "OUTPUT",  "mix",     "Mix",     nullptr,      -1 },
};

void showAgeMenu (SiltProcessor& proc, Component& target, int module)
{
    if (module < 0 || module >= silt::mSpeaker) return;
    static const char* ids[] = { "noise_age_exclude", "drive_age_exclude", "tone_age_exclude", "squash_age_exclude", "crush_age_exclude", "wobble_age_exclude" };
    auto& p = proc.param (ids[module]);
    const bool excluded = p.getValue() >= 0.5f;
    PopupMenu m;
    m.addItem (1, String ("AGE moves ") + kCards[module + 1].title, true, ! excluded);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&target),
                     [&p, excluded] (int r) { if (r == 1) setParam (p, excluded ? 0.0f : 1.0f); });
}

// One module: a full face, or folded to a tab that keeps its lamp and value.
class CardView final : public Component
{
public:
    CardView (SiltProcessor& p, Skin& sk, const UiState& st, int cardIndex)
        : proc (p), skin (sk), ui (st), index (cardIndex), info (kCards[cardIndex]),
          dial (p, sk, st, kCards[cardIndex].dialId, sk.knobFace, kCards[cardIndex].module)
    {
        addAndMakeVisible (dial);
        dial.onContext = [this] { showAgeMenu (proc, dial, info.module); };
    }

    std::function<void()> onToggleFold, onToggleDrawer;
    bool folded = false, drawerOpen = false;
    Dial dial;

    bool isOn() const { return info.onId == nullptr || proc.param (info.onId).getValue() >= 0.5f; }
    Rectangle<int> lampRect() const  { return folded ? Rectangle<int> (14, 11, 16, 16) : Rectangle<int> (103, 9, 16, 16); }
    static Rectangle<int> extraRect() { return { 8, 172, 112, 43 }; }

    void resized() override
    {
        dial.setVisible (! folded);
        dial.setBounds (16, 32, 96, 96);
    }

    void paint (Graphics& g) override
    {
        const bool on = isOn();
        if (! on)   // bypassed: wash the surface toward grey; text stays fully readable
        {
            g.setColour (skin.off.withAlpha (0.5f));
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (3.0f), 6.0f);
            g.setColour (Colours::black.withAlpha (0.12f));
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (3.0f), 6.0f);
        }
        if (info.onId != nullptr)
        {
            const auto lr = lampRect().toFloat().expanded (3.0f);
            skin.draw (g, on ? skin.lightOn : skin.lightOff, lr);
            if (! on)
            {
                g.setColour (skin.label.withAlpha (0.7f));
                g.drawLine (lr.getX() + 4, lr.getBottom() - 4, lr.getRight() - 4, lr.getY() + 4, 1.5f);
            }
        }

        if (folded)
        {
            Graphics::ScopedSaveState save (g);
            g.addTransform (AffineTransform::rotation (-MathConstants<float>::halfPi, 22.0f, 125.0f));
            g.setColour (skin.label);
            g.setFont (skin.ui (14.0f, true));
            g.drawText (info.title, Rectangle<int> (22 - 90, 125 - 20, 180, 20), Justification::centredRight);
            g.setColour (skin.value);
            g.setFont (skin.mono (12.0f, true));
            g.drawText (dial.text(), Rectangle<int> (22 - 90, 125 - 20, 180, 20).translated (0, 20), Justification::centredRight);
            return;
        }

        g.setColour (skin.label);
        g.setFont (skin.ui (15.0f, true));
        g.drawText (info.title, 12, 6, 88, 22, Justification::centredLeft);
        g.setColour (skin.value);
        g.setFont (skin.mono (20.0f, true));
        g.drawText (dial.text(), 0, 122, kFaceW, 26, Justification::centred);
        g.setColour (skin.label);
        g.setFont (skin.ui (13.0f));
        g.drawText (info.label, 0, 148, kFaceW, 18, Justification::centred);

        paintExtra (g, extraRect());

        // drawer handle
        g.setColour (skin.label.withAlpha (isMouseOver() ? 0.9f : 0.6f));
        Path chevron;
        const float cx = 64.0f, cy = 218.0f, dir = drawerOpen ? -1.0f : 1.0f;
        chevron.startNewSubPath (cx - 5, cy - 2.5f * dir);
        chevron.lineTo (cx, cy + 2.5f * dir);
        chevron.lineTo (cx + 5, cy - 2.5f * dir);
        g.strokePath (chevron, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (skin.label.withAlpha (0.25f));
        g.fillRect (46.0f, 224.0f, 36.0f, 1.0f);
    }

    void mouseUp (const MouseEvent& e) override
    {
        const auto p = e.getPosition();
        if (info.onId != nullptr && lampRect().expanded (6).contains (p))
        {
            auto& on = proc.param (info.onId);
            setParam (on, on.getValue() >= 0.5f ? 0.0f : 1.0f);
        }
        else if (folded || p.y < 30)                { if (onToggleFold) onToggleFold(); }
        else if (p.y >= 206)                        { if (onToggleDrawer) onToggleDrawer(); }
        else if (extraRect().contains (p))
        {
            const char* id = index == 1 ? "noise_entry" : index == 2 ? "circuit" : index == 7 ? "driver" : nullptr;
            if (id != nullptr)
            {
                auto& t = proc.param (id);
                setParam (t, realValue (t) >= 0.5f ? 0.0f : 1.0f);
            }
        }
        repaint();
    }

private:
    void paintExtra (Graphics& g, Rectangle<int> r)
    {
        const auto rf = r.toFloat();
        auto caption = [&] (const String& t)
        {
            g.setColour (skin.label);
            g.setFont (skin.mono (12.0f));
            g.drawText (t, r.withTrimmedBottom (8), Justification::centred);
        };
        auto icon = [&] (const Path& p)
        {
            g.setColour (isOn() ? skin.value : skin.muted);
            g.strokePath (p, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
        };
        switch (index)
        {
            case 0:   // 300 ms VU, level arriving at DRIVE
            {
                skin.draw (g, skin.vuBg, rf);
                const float vu = proc.engine.inputVuDb.load();
                g.setColour (skin.label);
                g.setFont (skin.mono (10.0f, true));
                g.drawText ("VU", r.reduced (7, 4), Justification::topLeft);
                g.setFont (skin.mono (10.0f));
                g.drawText (vu < -40.0f ? String ("--") : String (roundToInt (vu)) + " VU", r.reduced (7, 4), Justification::topRight);
                Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (r.reduced (3));
                const float a = jmap (jlimit (-20.0f, 3.0f, vu), -20.0f, 3.0f, -0.85f, 0.85f);
                const Point<float> pivot (rf.getCentreX(), rf.getBottom() + 14.0f);
                g.setColour (skin.value);
                g.drawLine (Line<float> (pivot, pivot.getPointOnCircumference (rf.getHeight() + 4.0f, a)), 1.6f);
                break;
            }
            case 1: caption (ui.s.entryOver ? "OVER" : "ON TAPE"); break;
            case 2: caption (ui.s.circuit == 1 ? "4-TRACK" : "TAPE"); break;
            case 7: caption (ui.s.driverStereo ? "STEREO" : "MONO"); break;
            case 3:   // response of Thin + Muffle + Tilt as AGE leaves them
            {
                Path p;
                const auto area = rf.reduced (16.0f, 9.0f).withTrimmedBottom (6.0f);
                for (int i = 0; i <= 48; ++i)
                {
                    const double f = 20.0 * std::pow (1000.0, i / 48.0);
                    const double hp = std::pow (f / ui.e.thinHz, 4.0), lp = std::pow (f / ui.e.muffleHz, 8.0);
                    double db = 10.0 * std::log10 (hp / (1.0 + hp)) - 10.0 * std::log10 (1.0 + lp);
                    db += ui.s.tiltDb * (std::log2 (f / 1000.0) / 5.0);
                    const float x = area.getX() + area.getWidth() * (float) i / 48.0f;
                    const float y = jmap ((float) jlimit (-24.0, 8.0, db), 8.0f, -24.0f, area.getY(), area.getBottom());
                    if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                icon (p);
                break;
            }
            case 4:   // gain reduction ladder
            {
                skin.draw (g, skin.barBg, rf);
                const float gr = proc.engine.gainReductionDb.load();
                g.setColour (skin.reverse);
                g.setFont (skin.mono (10.0f, true));
                g.drawText ("GR", r.reduced (7, 4), Justification::topLeft);
                g.setFont (skin.mono (10.0f));
                g.drawText (String (-roundToInt (gr)) + " dB", r.reduced (7, 4), Justification::topRight);
                const int n = 14, lit = jlimit (0, n, roundToInt (gr / 1.5f));
                for (int i = 0; i < n; ++i)
                {
                    g.setColour (i >= n - lit ? skin.orange : skin.muted.withAlpha (0.7f));
                    g.fillRect (rf.getX() + 7.0f + (float) i * 7.0f, rf.getY() + 21.0f, 5.5f, 14.0f);
                }
                break;
            }
            case 5:   // staircase: coarser as Rate falls
            {
                Path p;
                const auto area = rf.reduced (22.0f, 10.0f).withTrimmedBottom (6.0f);
                const int steps = jlimit (3, 12, roundToInt (3.0 + 9.0 * (1.0 - silt::rateToPos (ui.e.rateHz))));
                for (int i = 0; i < steps; ++i)
                {
                    const float x0 = area.getX() + area.getWidth() * (float) i / (float) steps, x1 = area.getX() + area.getWidth() * (float) (i + 1) / (float) steps;
                    const float y = area.getCentreY() - 0.5f * area.getHeight() * std::sin (MathConstants<float>::pi * ((float) i + 0.5f) / (float) steps);
                    if (i == 0) p.startNewSubPath (x0, y); else p.lineTo (x0, y);
                    p.lineTo (x1, y);
                }
                icon (p);
                break;
            }
            case 6:   // the wobble itself
            {
                Path p;
                const auto area = rf.reduced (20.0f, 10.0f).withTrimmedBottom (6.0f);
                const float amp = 0.12f + 0.38f * (float) ui.e.wobble;
                for (int i = 0; i <= 40; ++i)
                {
                    const float t = (float) i / 40.0f;
                    const float y = area.getCentreY() - area.getHeight() * amp * std::sin (t * 13.0f) * (1.0f - 0.5f * t);
                    if (i == 0) p.startNewSubPath (area.getX(), y); else p.lineTo (area.getX() + area.getWidth() * t, y);
                }
                icon (p);
                break;
            }
            case 8:   // peak (with hold) over RMS, and the ceiling lamp
            {
                skin.draw (g, skin.barBg, rf);
                g.setColour (skin.reverse);
                g.setFont (skin.mono (10.0f, true));
                g.drawText ("PK/RMS", r.reduced (7, 4), Justification::topLeft);
                g.setFont (skin.mono (10.0f));
                g.drawText ("CEIL", r.reduced (7, 4).withTrimmedRight (12), Justification::topRight);
                const bool shaping = proc.engine.ceilingAmountDb.load() > 0.5f;
                skin.draw (g, shaping ? skin.ceilOn : skin.ceilOff, Rectangle<float> (rf.getX() + 96.0f, rf.getY() + 4.0f, 11.0f, 11.0f));
                const float pk = jmax (proc.engine.outPeak[0].load(), proc.engine.outPeak[1].load());
                const float rms = jmax (proc.engine.outRms[0].load(), proc.engine.outRms[1].load());
                const int n = 16;
                auto row = [&] (float lin, float y)
                {
                    const float db = Decibels::gainToDecibels (lin, -80.0f);
                    const int lit = jlimit (0, n, roundToInt (jmap (db, -45.0f, 0.0f, 0.0f, (float) n)));
                    for (int i = 0; i < n; ++i)
                    {
                        g.setColour (i < lit ? (i >= n - 2 ? skin.orange : skin.accent) : skin.muted.withAlpha (0.7f));
                        g.fillRect (rf.getX() + 7.0f + (float) i * 6.15f, y, 4.8f, 6.0f);
                    }
                };
                row (pk, rf.getY() + 20.0f);
                row (rms, rf.getY() + 29.0f);
                break;
            }
            default: break;
        }
    }

    SiltProcessor& proc;
    Skin& skin;
    const UiState& ui;
    const int index;
    const CardInfo& info;
};

//==============================================================================
// The inspector on the shelf under the row: a labelled run of drawer controls.
class DrawerView final : public Component
{
public:
    DrawerView (SiltProcessor& p, Skin& sk, const UiState& st, int card) : proc (p), skin (sk), ui (st), index (card)
    {
        const int m = kCards[card].module;
        switch (card)
        {
            case 0: dial ("calibration", "Calibration", -1); toggle ("invert_l", "Invert L"); toggle ("invert_r", "Invert R"); break;
            case 1: dial ("hiss", "Hiss", m); dial ("crackle", "Crackle", m); dial ("hum", "Hum", m); segs ("hum_hz", "Hum");
                    dial ("follow", "Follow", m); segs ("noise_entry", "Entry"); break;
            case 2: segs ("circuit", "Circuit"); break;
            case 3: dial ("thin", "Thin", m); dial ("peak", "Peak", m); dial ("tilt", "Tilt", m); break;
            case 4: dial ("squash_speed", "Speed", m); dial ("squash_mix", "Mix", m); toggle ("thump", "Thump"); segs ("squash_position", "Position"); break;
            case 5: dial ("bits", "Bits", m); segs ("crush_filter", "Filter"); break;
            case 6: dial ("wow_flutter", "Wow / Flutter", m); dial ("wobble_speed", "Speed", m); dial ("azimuth", "Azimuth", m);
                    dial ("drop_random", "Random", m); dial ("drop_depth", "Depth", m); dial ("drop_length", "Length", m);
                    {
                        auto* b = new PushButton (skin, "Drop Now");
                        b->onState = [this] (bool down) { setParam (proc.param ("drop_now"), down ? 1.0f : 0.0f); };
                        add (b, "Dropout", 84, 76, 27);
                    }
                    break;
            case 7: segs ("voicing", "Voicing"); dial ("breakup", "Breakup", m); segs ("driver", "Driver"); break;
            case 8: dial ("out_trim", "Trim", -1); dial ("ceiling", "Ceiling level", -1); toggle ("ceiling_on", "Ceiling on");
                    {
                        auto* b = new PushButton (skin, "Match");
                        b->onClick = [this] { proc.startMatch(); };
                        add (b, "Level", 84, 76, 27);
                        auto* box = new ValueBox (skin, proc.param ("match"), proc.def ("match"));
                        box->textOverride = [this]
                        {
                            const int state = proc.engine.matchState.load();
                            if (state == silt::Engine::matchMeasuring)
                                return String (roundToInt (100.0f * proc.engine.matchProgress.load())) + "%";
                            return String();
                        };
                        matchBox = box;
                        add (box, "Match gain", 90, 82, 26);
                    }
                    toggle ("delta", "Delta"); toggle ("mono", "Mono"); break;
            default: break;
        }
    }

    void paint (Graphics& g) override
    {
        g.setColour (skin.label);
        g.setFont (skin.ui (14.0f, true));
        g.drawText (kCards[index].title, 52, 27, 100, 20, Justification::centredLeft);
        for (const auto& c : cells)
        {
            g.setColour (skin.label);
            g.setFont (skin.ui (12.0f));
            g.drawText (c.label, c.area.getX() - 10, 30, c.area.getWidth() + 20, 16, Justification::centred);
            if (c.dial != nullptr)
            {
                g.setColour (skin.value);
                g.setFont (skin.mono (11.0f, true));
                g.drawText (c.dial->text(), c.area.getX() - 10, 92, c.area.getWidth() + 20, 16, Justification::centred);
            }
        }
        if (matchBox != nullptr && proc.engine.matchState.load() == silt::Engine::matchNoSignal)
        {
            g.setColour (skin.ghost);
            g.setFont (skin.ui (11.0f, true));
            g.drawText ("no signal: play audio", matchBox->getX() - 60, 96, matchBox->getWidth() + 120, 14, Justification::centred);
        }
    }

    void resized() override
    {
        int x = 150;
        for (auto& c : cells)
        {
            c.area = Rectangle<int> (x, 30, c.cellW, 80);
            c.comp->setBounds (Rectangle<int> (c.w, c.h).withCentre ({ x + c.cellW / 2, c.dial != nullptr ? 68 : 64 }));
            x += c.cellW + 10;
        }
    }
    bool refreshesContinuously() const { return matchBox != nullptr; }

private:
    struct Cell { std::unique_ptr<Component> comp; Dial* dial; String label; int cellW, w, h; Rectangle<int> area; };

    void add (Component* c, const String& label, int cellW, int w, int h, Dial* d = nullptr)
    {
        addAndMakeVisible (c);
        cells.push_back ({ std::unique_ptr<Component> (c), d, label, cellW, w, h, {} });
    }
    void dial (const char* id, const char* label, int module)
    {
        auto* d = new Dial (proc, skin, ui, id, skin.knobSmall, module);
        d->onContext = [this, d, module] { if (String (d->def.id) == "thin") showAgeMenu (proc, *d, module); };
        add (d, label, 74, 44, 44, d);
    }
    void toggle (const char* id, const char* label) { add (new SlideSwitch (skin, proc.param (id)), label, 112, 108, 19); }
    void segs (const char* id, const char* label)
    {
        const auto& d = proc.def (id);
        int chars = 0;
        for (const auto& s : d.choices) chars = jmax (chars, s.length());
        const int w = d.choices.size() * (chars * 8 + 18);
        auto* s = new Segments (skin, d.choices);
        s->bind (proc.param (id));
        add (s, label, w + 8, w, 28);
    }

    SiltProcessor& proc;
    Skin& skin;
    const UiState& ui;
    const int index;
    std::vector<Cell> cells;
    ValueBox* matchBox = nullptr;
};

//==============================================================================
// Seed, Slip, quality and window size: per-instance setup, unfolded from the header.
class RenderView final : public Component
{
public:
    RenderView (SiltProcessor& p, Skin& sk, std::function<void()> layoutChanged)
        : proc (p), skin (sk), seed (sk, p.param ("seed"), p.def ("seed")), slip (sk, p.param ("slip"), p.def ("slip")),
          reroll (sk, "Reroll"), quality (sk, { "STANDARD", "HIGH" }), size (sk, { "75%", "100%", "150%" })
    {
        addAndMakeVisible (seed); addAndMakeVisible (slip); addAndMakeVisible (reroll); addAndMakeVisible (quality); addAndMakeVisible (size);
        reroll.onClick = [this] { setParam (proc.param ("seed"), (float) Random::getSystemRandom().nextInt (10000)); repaint(); };
        quality.get = [this] { return proc.getQualityFactor() >= 8 ? 1 : 0; };
        quality.set = [this] (int i) { proc.setQualityFactor (i == 1 ? 8 : 4); };
        size.get = [this] { return proc.uiScaleIndex; };
        size.set = [this, layoutChanged] (int i) { proc.uiScaleIndex = i; layoutChanged(); };
    }

    void paint (Graphics& g) override
    {
        g.setColour (skin.label);
        g.setFont (skin.ui (13.0f, true));
        for (const auto& l : labels)
            g.drawText (l.first, l.second, Justification::centredRight);
    }
    void resized() override
    {
        labels.clear();
        int x = 48;
        auto place = [&] (const char* label, int labelW, Component& c, int w, int h)
        {
            if (label != nullptr) { labels.push_back ({ label, Rectangle<int> (x, 14, labelW, 28) }); x += labelW + 8; }
            c.setBounds (x, 14 + (28 - h) / 2, w, h);
            x += w;
        };
        place ("Seed", 34, seed, 66, 28);     x += 6;
        place (nullptr, 0, reroll, 74, 27);   x += 16;
        place ("Slip", 30, slip, 112, 28);    x += 16;
        place ("Quality", 52, quality, 176, 28); x += 16;
        place ("Size", 32, size, 138, 28);
    }

private:
    SiltProcessor& proc;
    Skin& skin;
    ValueBox seed, slip;
    PushButton reroll;
    Segments quality, size;
    std::vector<std::pair<String, Rectangle<int>>> labels;
};

//==============================================================================
class HeaderView final : public Component
{
public:
    HeaderView (SiltProcessor& p, Skin& sk, const UiState& st, std::function<void()> toggleRender)
        : proc (p), skin (sk), ui (st), age (p, sk, st, "age", sk.knobAge, -1),
          profile (sk, { "DRUMS", "KEYS", "VOCAL", "BUS" }), ab (sk, { "A", "B" }), render (sk, "Render +")
    {
        age.onDark = true;
        profile.bind (p.param ("profile"));
        ab.get = [this] { return proc.getActiveSlot(); };
        ab.set = [this] (int i) { proc.selectSlot (i); };
        ab.onContext = [this]
        {
            PopupMenu m;
            m.addItem (1, "Copy A to B");
            m.addItem (2, "Copy B to A");
            m.showMenuAsync (PopupMenu::Options().withTargetComponent (&ab),
                             [this] (int r) { if (r == 1) proc.copySlot (0, 1); else if (r == 2) proc.copySlot (1, 0); });
        };
        render.onClick = std::move (toggleRender);
        addAndMakeVisible (age); addAndMakeVisible (profile); addAndMakeVisible (ab); addAndMakeVisible (render);
    }

    PushButton& renderButton() { return render; }
    Rectangle<int> presetRect() const { return { getWidth() - 391, 37, 220, 30 }; }

    void resized() override
    {
        age.setBounds (142, 6, 76, 76);
        profile.setBounds (285, 38, 220, 28);
        ab.setBounds (getWidth() - 164, 38, 64, 28);
        render.setBounds (getWidth() - 92, 38, 82, 27);
    }

    void paint (Graphics& g) override
    {
        skin.draw (g, skin.logo, Rectangle<float> (14, 7, 104, 42));
        g.setColour (skin.reverse);
        g.setFont (skin.mono (10.5f));
        g.drawText ("CHANNEL STRIP", 16, 52, 110, 16, Justification::centredLeft);
        g.setFont (skin.ui (17.0f, true));
        g.drawText ("AGE", 222, 20, 50, 20, Justification::centredLeft);
        g.setFont (skin.mono (22.0f, true));
        g.drawText (String (roundToInt (100.0 * ui.s.age)), 222, 42, 54, 24, Justification::centredLeft);
        g.setFont (skin.ui (13.0f));
        g.drawText ("Profile", 285, 14, 100, 18, Justification::centredLeft);
        g.drawText ("Preset", presetRect().getX(), 14, 100, 18, Justification::centredLeft);

        const auto pr = presetRect();
        skin.slice (g, skin.display, pr, 8);
        g.setColour (skin.reverse);
        g.setFont (skin.ui (14.0f, true));
        g.drawText (String::fromUTF8 ("\xe2\x80\xb9"), pr.withWidth (26), Justification::centred);
        g.drawText (String::fromUTF8 ("\xe2\x80\xba"), pr.withLeft (pr.getRight() - 26), Justification::centred);
        g.drawFittedText (proc.getPresetName(), pr.reduced (30, 0), Justification::centred, 1, 0.8f);
    }

    void mouseUp (const MouseEvent& e) override
    {
        const auto pr = presetRect();
        if (! pr.contains (e.getPosition())) return;
        if (e.x < pr.getX() + 26)            proc.stepPreset (-1);
        else if (e.x > pr.getRight() - 26)   proc.stepPreset (1);
        else                                 showPresetMenu();
    }

private:
    void showPresetMenu()
    {
        PopupMenu source, medium, m;
        const auto& presets = silt::factoryPresets();
        for (int i = 0; i < (int) presets.size(); ++i)
            (presets[(size_t) i].bank == 0 ? source : medium).addItem (i + 1, presets[(size_t) i].name, true, proc.getPresetName() == presets[(size_t) i].name);
        m.addSubMenu ("By source", source);
        m.addSubMenu ("By medium", medium);
        m.addSeparator();
        m.addItem (1001, "Save preset...");
        m.addItem (1002, "Load preset...");
        m.showMenuAsync (PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (presetRect())), [this] (int r)
        {
            if (r >= 1 && r <= 1000) { proc.loadFactoryPreset (r - 1); return; }
            if (r != 1001 && r != 1002) return;
            const bool save = r == 1001;
            const auto dir = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("SILT").getChildFile ("Presets");
            dir.createDirectory();
            chooser = std::make_unique<FileChooser> (save ? "Save preset" : "Load preset", dir, "*.siltpreset");
            chooser->launchAsync (save ? FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting
                                       : FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                                  [this, save] (const FileChooser& fc)
                                  {
                                      const auto f = fc.getResult();
                                      if (f == File()) return;
                                      if (save) proc.savePresetFile (f.withFileExtension ("siltpreset"));
                                      else      proc.loadPresetFile (f);
                                  });
        });
    }

    SiltProcessor& proc;
    Skin& skin;
    const UiState& ui;
    Dial age;
    Segments profile, ab;
    PushButton render;
    std::unique_ptr<FileChooser> chooser;
};

//==============================================================================
struct StripLayout
{
    int width = 0, height = 0, cardTop = kHeaderH;
    Rectangle<int> cards[SiltProcessor::kNumCards], shelf, render;
    bool folded[SiltProcessor::kNumCards] = {};
};

// The static artwork under everything, cached as one image between layout changes.
class Backdrop final : public Component
{
public:
    Backdrop (Skin& sk, const StripLayout& l) : skin (sk), layout (l)
    {
        setInterceptsMouseClicks (false, false);
        setOpaque (true);
        setBufferedToImage (true);
    }
    void paint (Graphics& g) override
    {
        g.setImageResamplingQuality (Graphics::highResamplingQuality);
        g.drawImage (skin.panel, 0, 0, layout.width, layout.height, 0, 0, layout.width * 4, layout.height * 4);
        skin.slice (g, skin.header, { 0, 0, layout.width, kHeaderH }, 60);
        if (! layout.render.isEmpty()) skin.slice (g, skin.drawer, layout.render, 44, 28);
        for (int i = 0; i < SiltProcessor::kNumCards; ++i)
            skin.draw (g, layout.folded[i] ? skin.tab : skin.module, layout.cards[i].toFloat());
        if (! layout.shelf.isEmpty()) skin.slice (g, skin.drawer, layout.shelf, 44, 40);
    }

private:
    Skin& skin;
    const StripLayout& layout;
};

class Strip final : public Component, private Timer, private ChangeListener
{
public:
    Strip (SiltProcessor& p, SiltEditor& ed)
        : proc (p), editor (ed), backdrop (skin, layout),
          header (p, skin, ui, [this] { proc.renderOpen = ! proc.renderOpen; rebuild(); })
    {
        for (const auto& d : silt::params::defs())
            raw.push_back (proc.apvts.getRawParameterValue (d.id));
        last.assign (raw.size(), -1.0e9f);
        refreshState();

        addAndMakeVisible (backdrop);
        addAndMakeVisible (header);
        for (int i = 0; i < SiltProcessor::kNumCards; ++i)
        {
            auto* c = cards.add (new CardView (proc, skin, ui, i));
            addAndMakeVisible (c);
            c->onToggleFold = [this, i] { proc.collapsedMask ^= (1u << i); if (proc.openDrawer == i && (proc.collapsedMask >> i & 1u)) proc.openDrawer = -1; rebuild(); };
            c->onToggleDrawer = [this, i] { proc.openDrawer = proc.openDrawer == i ? -1 : i; rebuild(); };
        }
        proc.stateChanged.addChangeListener (this);
        rebuild();
        startTimerHz (30);
    }
    ~Strip() override { proc.stateChanged.removeChangeListener (this); }

    float scale() const { return kScales[jlimit (0, 2, proc.uiScaleIndex)]; }
    Point<int> logicalSize() const { return { layout.width, layout.height }; }

    void rebuild()
    {
        layout.cardTop = kHeaderH + (proc.renderOpen ? kRenderH + 2 : 0);
        int x = kEdge;
        for (int i = 0; i < SiltProcessor::kNumCards; ++i)
        {
            layout.folded[i] = (proc.collapsedMask >> i & 1u) != 0;
            const int w = layout.folded[i] ? kTabW : kFaceW;
            layout.cards[i] = { x, layout.cardTop, w, kCardH };
            x += w + kGap;
        }
        layout.width = x - kGap + kEdge;   // 1176 with every face showing, 924 in the compact default
        const bool hasDrawer = proc.openDrawer >= 0 && ! layout.folded[proc.openDrawer];
        layout.height = layout.cardTop + kCardH + (hasDrawer ? 2 + kShelfH + 6 : 12);   // never taller than the 504-high chassis image
        layout.render = proc.renderOpen ? Rectangle<int> (kEdge, kHeaderH, layout.width - 2 * kEdge, kRenderH) : Rectangle<int>();
        layout.shelf = hasDrawer ? Rectangle<int> (kEdge, layout.cardTop + kCardH + 2, layout.width - 2 * kEdge, kShelfH) : Rectangle<int>();

        if (proc.renderOpen && renderView == nullptr)
        {
            renderView = std::make_unique<RenderView> (proc, skin, [this] { rebuild(); });
            addAndMakeVisible (*renderView);
        }
        else if (! proc.renderOpen) renderView.reset();
        header.renderButton().text = proc.renderOpen ? "Render -" : "Render +";

        const int wanted = hasDrawer ? proc.openDrawer : -1;
        if (wanted != drawerIndex)
        {
            drawer.reset();
            drawerIndex = wanted;
            if (wanted >= 0)
            {
                drawer = std::make_unique<DrawerView> (proc, skin, ui, wanted);
                addAndMakeVisible (*drawer);
            }
        }
        for (int i = 0; i < cards.size(); ++i)
        {
            cards[i]->folded = layout.folded[i];
            cards[i]->drawerOpen = drawerIndex == i;
        }

        float display = 2.0f;
        if (auto* d = Desktop::getInstance().getDisplays().getPrimaryDisplay()) display = (float) d->scale;
        skin.setPixelScale (scale() * display);

        setTransform (AffineTransform::scale (scale()));
        setBounds (0, 0, layout.width, layout.height);
        resized();
        backdrop.repaint();
        repaint();
        editor.layoutChanged();
    }

    void resized() override
    {
        backdrop.setBounds (getLocalBounds());
        header.setBounds (0, 0, layout.width, kHeaderH);
        for (int i = 0; i < cards.size(); ++i)
        {
            cards[i]->setBounds (layout.cards[i]);
            cards[i]->resized();
        }
        if (renderView != nullptr) renderView->setBounds (layout.render);
        if (drawer != nullptr) drawer->setBounds (layout.shelf);
    }

private:
    void refreshState()
    {
        ui.s = proc.readSettings();
        ui.e = silt::computeEffective (ui.s);
    }
    void changeListenerCallback (ChangeBroadcaster*) override { rebuild(); }

    void timerCallback() override
    {
        bool changed = false;
        for (size_t i = 0; i < raw.size(); ++i)
        {
            const float v = raw[i]->load();
            if (v != last[i]) { last[i] = v; changed = true; }
        }
        if (changed)
        {
            refreshState();
            repaint();
        }
        else
        {
            // meters only
            for (int i : { 0, 4, 8 })
                if (! layout.folded[i])
                    cards[i]->repaint (CardView::extraRect());
            if (drawer != nullptr && drawer->refreshesContinuously())
                drawer->repaint();
        }
    }

    SiltProcessor& proc;
    SiltEditor& editor;
    Skin skin;
    UiState ui;
    StripLayout layout;
    Backdrop backdrop;
    HeaderView header;
    OwnedArray<CardView> cards;
    std::unique_ptr<DrawerView> drawer;
    std::unique_ptr<RenderView> renderView;
    int drawerIndex = -1;
    std::vector<std::atomic<float>*> raw;
    std::vector<float> last;
};
} // namespace

//==============================================================================
SiltEditor::SiltEditor (SiltProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    setOpaque (true);
    strip = std::make_unique<Strip> (p, *this);
    addAndMakeVisible (*strip);
    layoutChanged();
}

SiltEditor::~SiltEditor() = default;

void SiltEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff203D36)); }

void SiltEditor::layoutChanged()
{
    if (auto* s = dynamic_cast<Strip*> (strip.get()))
    {
        const auto size = s->logicalSize();
        setSize (juce::roundToInt ((float) size.x * s->scale()), juce::roundToInt ((float) size.y * s->scale()));
    }
}
