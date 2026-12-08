#include "editor.h"
#include "controller.h"
#include "layout.h"
#include "version.h"

#include "vstgui/lib/cfont.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/cgraphicspath.h"
#include "vstgui/lib/cgraphicstransform.h"
#include "vstgui/lib/clinestyle.h"
#include "vstgui/lib/controls/coptionmenu.h"
#include "vstgui/lib/controls/ctextedit.h"
#include "vstgui/lib/cviewcontainer.h"
#include "vstgui/lib/cvstguitimer.h"
#include "vstgui/lib/events.h"
#include "vstgui/lib/platform/iplatformbitmap.h"
#include "vstgui/lib/platform/platformfactory.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

using namespace VSTGUI;
using Steinberg::Vst::ParamID;
using Steinberg::Vst::ParamValue;

namespace pbr {

namespace {

constexpr CCoord kHeader = 40;
constexpr CCoord kWidth = layout::kWidth, kHeight = layout::kHeight + kHeader;
constexpr double kImageScale = layout::kImageScale;   // the renders are larger than the window in points
constexpr const char* kKnobFile[13] = {
    "pbr_knob_filter_1.png", "pbr_knob_filter_2.png", "pbr_knob_saturator_1.png", "pbr_knob_saturator_2.png",
    "pbr_knob_delay_1.png", "pbr_knob_delay_2.png", "pbr_knob_pitch_1.png", "pbr_knob_pitch_2.png",
    "pbr_knob_gate_1.png", "pbr_knob_gate_2.png", "pbr_knob_reverb_1.png", "pbr_knob_reverb_2.png", "pbr_knob_master_gain.png"};
constexpr int kKnobParam[13] = {kCutoff, kResonance, kDrive, kTone, kTime, kFeedback, kShift, kPitchMix, kThreshold, kRelease,
                                kSize, kReverbMix, kMasterGain};
constexpr const char* kKnobName[13] = {"CUTOFF", "RESONANCE", "DRIVE", "TONE", "TIME", "FEEDBACK", "SHIFT", "MIX",
                                       "THRESHOLD", "RELEASE", "SIZE", "MIX", "MASTER GAIN"};
constexpr const char* kKnobHelp[13] = {
    "Filter cutoff: 20 Hz to 20 kHz (low-pass). A cable in Filter MOD opens it further.",
    "Filter resonance: from flat to ringing.",
    "Saturator drive: 0 to +36 dB into the shaper. A cable in Saturator MOD adds more.",
    "Saturator tone: darker to the left, brighter to the right.",
    "Delay time: 1 ms to 2 s. A cable in Delay MOD stretches it.",
    "Delay feedback: how long the echoes last. Over 100% they grow, softly limited.",
    "Pitch shift: -12 to +12 semitones. A cable in Pitch MOD raises it further.",
    "Pitch mix: dry to shifted.",
    "Gate threshold: the level that opens the gate. All the way down: always open. A cable in Gate MOD is the key.",
    "Gate release: how quickly the gate closes, 5 ms to 2 s.",
    "Reverb size: from a small room to a long hall.",
    "Reverb mix: dry to wet. A cable in Reverb MOD pushes it wetter.",
    "Master gain: -inf to +12 dB."};
constexpr const char* kDragHelp = "\nDrag around the knob to turn it, Shift for fine steps, double-click to reset.";
constexpr const char* kSlotName[kSlotsPerModule] = {"IN", "OUT", "MOD", "MULT", "MULT", "MULT", "MULT", "MULT", "MULT", "MULT", "MULT", "MULT"};

const CColor kGold(214, 178, 122), kInk(12, 11, 10), kPanel(30, 28, 26), kEdge(64, 58, 50);
// cable rubber, as rendered
const CColor kCableColour[kNumColours] = {CColor(176, 34, 28), CColor(222, 176, 36), CColor(226, 222, 212),
                                          CColor(220, 98, 26), CColor(34, 84, 172), CColor(38, 140, 66)};

CRect rectOf(const layout::Box& b) { return CRect(b.left, b.top, b.right, b.bottom); }
CPoint pointOf(const layout::Pt& p) { return CPoint(p.x, p.y); }

SharedPointer<CBitmap> loadImage(UTF8StringPtr name)
{
    auto platformBitmap = getPlatformFactory().createBitmap(CResourceDescription(name));
    if (!platformBitmap)
        return nullptr;
    platformBitmap->setScaleFactor(kImageScale);
    return makeOwned<CBitmap>(platformBitmap);
}

SharedPointer<CMultiFrameBitmap> loadStrip(UTF8StringPtr name, uint16_t frames)
{
    auto platformBitmap = getPlatformFactory().createBitmap(CResourceDescription(name));
    if (!platformBitmap)
        return nullptr;
    platformBitmap->setScaleFactor(kImageScale);
    auto bitmap = makeOwned<CMultiFrameBitmap>(platformBitmap);
    if (!bitmap->setMultiFrameDesc({CPoint(bitmap->getWidth(), bitmap->getHeight() / frames), frames, 1}))
        return nullptr;
    return bitmap;
}

CColor shade(const CColor& c, double k)
{
    auto f = [k](uint8_t v) { return uint8_t(std::clamp(int(v * k), 0, 255)); };
    return CColor(f(c.red), f(c.green), f(c.blue), c.alpha);
}

CColor lighten(const CColor& c, double k)
{
    auto f = [k](uint8_t v) { return uint8_t(std::clamp(int(v + (255 - v) * k), 0, 255)); };
    return CColor(f(c.red), f(c.green), f(c.blue), c.alpha);
}

std::string jackName(int jack)
{
    const int m = jackModule(jack), s = jackSlot(jack);
    std::string n = std::string(kModuleNames[m]) + " " + kSlotName[s];
    if (s >= kMult0)
        n += " " + std::to_string((s - kMult0) / 3 + 1);
    for (auto& c : n)
        c = char(std::toupper(static_cast<unsigned char>(c)));
    return n;
}

} // namespace

// ------------------------------------------------------------------ knobs, switches, LEDs
class FrameView : public CControl
{
public:
    FrameView(const CRect& size, CMultiFrameBitmap* strip) : CControl(size), strip(strip) {}
    void setFrame(uint16_t f)
    {
        if (f != frame)
        {
            frame = f;
            invalid();
        }
    }
    void draw(CDrawContext* context) override
    {
        if (strip)
            strip->drawFrame(context, frame, getViewSize().getTopLeft());
        setDirty(false);
    }
    CLASS_METHODS_NOCOPY(FrameView, CControl)

protected:
    SharedPointer<CMultiFrameBitmap> strip;
    uint16_t frame = 0;
};

// Turn it the way you turn the real one: hold it and move around its centre (270 degrees end to end); or drag
// up and down. Shift = fine, double-click = default, mouse wheel = small steps. Automation glides the pointer.
class RackKnob : public FrameView
{
public:
    RackKnob(const CRect& size, CMultiFrameBitmap* strip, IControlListener* listener, int32_t tag, float def, CPoint centre, double grip)
    : FrameView(size, strip), centre(centre), gripRadius(grip)
    {
        setListener(listener);
        setTag(tag);
        setDefaultValue(def);
    }
    ~RackKnob() noexcept override
    {
        if (timer)
            timer->stop();
    }
    void snapTo(float v)
    {
        setValue(v);
        shown = getValue();
        showFrame();
    }
    void moveTo(float v)
    {
        if (dragging)
            return;
        setValue(v);
        animate();
    }
    bool isTurning() const { return dragging; }
    CMouseEventResult onMouseDown(CPoint& where, const CButtonState& buttons) override
    {
        if (!buttons.isLeftButton() || std::hypot(where.x - centre.x, where.y - centre.y) > gripRadius * 1.3)
            return kMouseEventNotHandled;
        if (buttons.isDoubleClick())
        {
            beginEdit();
            setValue(getDefaultValue());
            valueChanged();
            endEdit();
            animate();
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        dragging = true;
        lastAngle = angleAt(where);
        lastY = where.y;
        beginEdit();
        valueChanged();      // shows the value bubble
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseMoved(CPoint& where, const CButtonState& buttons) override
    {
        if (!dragging)
            return kMouseEventNotHandled;
        const double a = angleAt(where);
        double delta = a - lastAngle;
        if (delta > kPi) delta -= 2 * kPi;
        else if (delta < -kPi) delta += 2 * kPi;
        lastAngle = a;
        const double radius = std::hypot(where.x - centre.x, where.y - centre.y);
        // around the knob: follow the hand; close to the centre that gets twitchy, so vertical drag takes over
        double amount = delta * 0.6 * std::clamp((radius - gripRadius * 0.3) / gripRadius, 0.0, 1.0) / kSweep;
        amount += (lastY - where.y) / 260.0 * std::clamp(1.0 - radius / (gripRadius * 1.6), 0.0, 1.0);
        lastY = where.y;
        if (buttons.isShiftSet())
            amount *= 0.2;
        nudge(float(amount));
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseUp(CPoint&, const CButtonState&) override
    {
        if (dragging)
        {
            dragging = false;
            endEdit();
        }
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseCancel() override
    {
        if (dragging)
        {
            dragging = false;
            endEdit();
        }
        return kMouseEventHandled;
    }
    void onMouseWheelEvent(MouseWheelEvent& event) override
    {
        if (event.deltaY == 0.)
            return;
        double step = event.deltaY * 0.01;
        if (event.modifiers.has(ModifierKey::Shift))
            step *= 0.2;
        beginEdit();
        nudge(float(step));
        endEdit();
        event.consumed = true;
    }

private:
    static constexpr double kPi = 3.14159265358979323846;
    static constexpr double kSweep = 270.0 / 180.0 * kPi;
    double angleAt(const CPoint& where) const { return std::atan2(where.y - centre.y, where.x - centre.x); }
    void nudge(float amount)
    {
        const float v = std::clamp(getValue() + amount, 0.f, 1.f);
        if (v == getValue())
            return;
        setValue(v);
        valueChanged();
        animate();
    }
    void showFrame() { setFrame(strip ? strip->normalizedValueToFrameIndex(shown) : 0); }
    void animate()
    {
        if (!timer)
            timer = makeOwned<CVSTGUITimer>([this](CVSTGUITimer*) { step(); }, 16, false);
        timer->start();
    }
    void step()
    {
        const float target = getValue();
        shown += (target - shown) * 0.3f;
        if (std::abs(target - shown) < 0.002f)
        {
            shown = target;
            timer->stop();
        }
        showFrame();
    }

    SharedPointer<CVSTGUITimer> timer;
    CPoint centre;
    double gripRadius = 20., lastAngle = 0., lastY = 0.;
    float shown = 0.f;
    bool dragging = false;
};

// The bat toggles on the left strip: click to flip.
class ToggleView : public FrameView
{
public:
    ToggleView(const CRect& size, CMultiFrameBitmap* strip, IControlListener* listener, int32_t tag) : FrameView(size, strip)
    {
        setListener(listener);
        setTag(tag);
        setMax(1.f);
    }
    void show(bool on) { setValue(on ? 1.f : 0.f); setFrame(on ? 1 : 0); }
    CMouseEventResult onMouseDown(CPoint&, const CButtonState& buttons) override
    {
        if (!buttons.isLeftButton())
            return kMouseEventNotHandled;
        beginEdit();
        show(getValue() < 0.5f);
        valueChanged();
        endEdit();
        return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
    }
    CLASS_METHODS_NOCOPY(ToggleView, FrameView)
};

// The BYPASS footswitch: an invisible button over the render (its LED shows the state).
class FootSwitch : public CControl
{
public:
    FootSwitch(const CRect& size, IControlListener* listener, int32_t tag) : CControl(size, listener, tag) {}
    void draw(CDrawContext*) override { setDirty(false); }
    CMouseEventResult onMouseDown(CPoint&, const CButtonState& buttons) override
    {
        if (!buttons.isLeftButton())
            return kMouseEventNotHandled;
        beginEdit();
        setValue(getValue() > 0.5f ? 0.f : 1.f);
        valueChanged();
        endEdit();
        return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
    }
    CLASS_METHODS_NOCOPY(FootSwitch, CControl)
};

// Every LED and meter segment: pieces of the "all lit" render drawn over the dark one, as bright as the level.
class LedLayer : public CView
{
public:
    explicit LedLayer(const CRect& size) : CView(size)
    {
        setMouseEnabled(false);
        img = loadImage("pbr_leds.png");
        std::fill(std::begin(level), std::end(level), 0.0);
        std::fill(std::begin(shown), std::end(shown), 0.0);
    }
    void setParam(int id, double v)
    {
        if (id >= 0 && id < kNumParams)
            level[id] = v;
    }
    // called ~30 times a second: LEDs fade like the real thing, the meter falls back slowly
    void tick()
    {
        for (int i = 0; i < layout::kNumLeds; ++i)
        {
            const auto& led = layout::kLeds[i];
            double target = level[led.param];
            if (led.param == kMeterL || led.param == kMeterR)
                target = target >= led.threshold ? 1.0 : 0.0;
            const double next = target > shown[i] ? target : std::max(target, shown[i] - (led.threshold > 0 ? 0.12 : 0.09));
            if (std::abs(next - shown[i]) > 0.004)
            {
                shown[i] = next;
                invalidRect(rectOf(led.box));
            }
        }
    }
    void draw(CDrawContext* context) override
    {
        drawRect(context, getViewSize());
    }
    void drawRect(CDrawContext* context, const CRect& dirty) override
    {
        if (!img)
            return;
        for (int i = 0; i < layout::kNumLeds; ++i)
        {
            const CRect r = rectOf(layout::kLeds[i].box);
            if (shown[i] <= 0.01 || !r.rectOverlap(dirty))
                continue;
            img->draw(context, r, r.getTopLeft(), float(std::min(1.0, shown[i])));
        }
        setDirty(false);
    }

private:
    SharedPointer<CBitmap> img;
    double level[kNumParams];
    double shown[layout::kNumLeds];
};

// ------------------------------------------------------------------ cables
// The plugs and cables over the panel. Drag from any jack to another to patch; drag a plug out to move it, drop it
// anywhere off a jack to pull the cable; Alt-click or right-click a plug to pull its cable.
class PatchLayer : public CView
{
public:
    PatchLayer(const CRect& size, Editor* editor) : CView(size), editor(editor)
    {
        for (int c = 0; c < kNumColours; ++c)
            plug[c] = loadImage((std::string("pbr_plug_") + kColourNames[c] + ".png").c_str());
    }

    void refresh() { invalid(); }

    bool hitTest(const CPoint& where, const Event& event) override
    {
        return dragging || jackAt(where) >= 0 ? CView::hitTest(where, event) : false;
    }

    CMouseEventResult onMouseDown(CPoint& where, const CButtonState& buttons) override
    {
        const int j = jackAt(where);
        if (j < 0)
            return kMouseEventNotHandled;
        auto* ctrl = editor->controller();
        const int c = ctrl->cableAt(j);
        if (c >= 0 && (buttons.isRightButton() || buttons.isAltSet()))
        {
            ctrl->disconnect(j);
            return kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        if (!buttons.isLeftButton())
            return kMouseEventNotHandled;
        if (c >= 0)       // pick up this end; the other stays plugged in
        {
            const Cable cb = ctrl->cables()[size_t(c)];
            fixed = cb.a == j ? cb.b : cb.a;
            colour = cb.colour;
            ctrl->disconnect(j);
        }
        else
        {
            fixed = j;
            colour = nextColour();
        }
        dragging = true;
        mouse = where;
        hover = -1;
        invalid();
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseMoved(CPoint& where, const CButtonState&) override
    {
        if (!dragging)
            return kMouseEventNotHandled;
        mouse = where;
        const int j = jackAt(where);
        hover = (j >= 0 && j != fixed && editor->controller()->cableAt(j) < 0) ? j : -1;
        invalid();
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseUp(CPoint& where, const CButtonState&) override
    {
        if (!dragging)
            return kMouseEventNotHandled;
        dragging = false;
        const int j = jackAt(where);
        auto* ctrl = editor->controller();
        if (j >= 0 && j != fixed && ctrl->cableAt(j) < 0 && ctrl->cableAt(fixed) < 0)
            ctrl->connect(fixed, j, colour);
        hover = -1;
        invalid();
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseCancel() override
    {
        dragging = false;
        hover = -1;
        invalid();
        return kMouseEventHandled;
    }

    // the jack under a point (within its nut), or -1
    static int jackAt(const CPoint& p)
    {
        int best = -1;
        double bestD = 1e9;
        for (int j = 0; j < kNumJacks; ++j)
        {
            const auto& jk = layout::kJacks[j];
            const double d = std::hypot(p.x - jk.centre.x, p.y - jk.centre.y);
            if (d < 6.5 * layout::kPtPerMm * jk.scale && d < bestD)
            {
                best = j;
                bestD = d;
            }
        }
        return best;
    }

    void draw(CDrawContext* context) override
    {
        context->setDrawMode(kAntiAliasing | kNonIntegralMode);
        const auto& cables = editor->controller()->cables();
        // shadows of every cable first, so no cable's shadow falls on top of another cable
        for (int pass = 0; pass < 3; ++pass)
        {
            for (const auto& c : cables)
                drawCable(context, tailOf(c.a), tailOf(c.b), c.colour, pass);
            if (dragging)
                drawCable(context, tailOf(fixed), mouse, colour, pass);
        }
        for (const auto& c : cables)
        {
            drawPlug(context, c.a, c.colour);
            drawPlug(context, c.b, c.colour);
        }
        if (dragging)
        {
            drawPlug(context, fixed, colour);
            drawLoosePlug(context, mouse, colour);
        }
        // the jack you are over: a soft ring
        const int ring = dragging ? hover : -1;     // only while carrying a plug: where it will go in
        if (ring >= 0)
        {
            const auto& jk = layout::kJacks[ring];
            const double r = 5.6 * layout::kPtPerMm * jk.scale;
            if (auto path = owned(context->createGraphicsPath()))
            {
                path->addEllipse(CRect(jk.centre.x - r, jk.centre.y - r, jk.centre.x + r, jk.centre.y + r));
                context->setFrameColor(CColor(240, 200, 120, 200));
                context->setLineWidth(1.6);
                context->drawGraphicsPath(path, CDrawContext::kPathStroked);
            }
        }
        setDirty(false);
    }

private:
    static CPoint tailOf(int jack) { return pointOf(layout::kJacks[jack].tail); }

    int nextColour() const
    {
        // the colour used least so far, in palette order
        int count[kNumColours] = {};
        for (const auto& c : editor->controller()->cables())
            ++count[c.colour % kNumColours];
        int best = 0;
        for (int c = 1; c < kNumColours; ++c)
            if (count[c] < count[best])
                best = c;
        return best;
    }

    // A cable hangs between its plugs: as long as the Blender model's cables (the run plus 9%, plus 55 mm), sagging
    // under its weight, and resting on the case's bottom board when it's long enough to reach it.
    static void cablePath(CGraphicsPath* path, CPoint a, CPoint b)
    {
        const double mm = layout::kPtPerMm;
        const double d = std::hypot(b.x - a.x, b.y - a.y) / mm;
        const double len = std::max(100.0, d * 1.09 + 55.0);
        double sag = std::sqrt(std::max(0.0, 3.0 * d * (len - d) / 8.0)) * mm;
        // the parabola's low point; a cable does not hang through the bottom board
        const double midY = 0.5 * (a.y + b.y);
        sag = std::min(sag, std::max(0.0, layout::kRestY - midY));
        const double drop = sag / 0.75;    // a cubic with both handles dropped by h sags 0.75 h in the middle
        path->beginSubpath(a);
        path->addBezierCurve(CPoint(a.x + (b.x - a.x) * 0.12, std::min(a.y + drop, layout::kRestY + 8)),
                             CPoint(b.x - (b.x - a.x) * 0.12, std::min(b.y + drop, layout::kRestY + 8)), b);
    }

    void drawCable(CDrawContext* context, CPoint a, CPoint b, int colourIndex, int pass) const
    {
        auto path = owned(context->createGraphicsPath());
        if (!path)
            return;
        cablePath(path, a, b);
        const double w = 4.0 * layout::kPtPerMm;     // 4 mm cable
        const CColor base = kCableColour[colourIndex % kNumColours];
        context->setLineStyle(CLineStyle(CLineStyle::kLineCapRound, CLineStyle::kLineJoinRound));
        if (pass == 0)          // soft shadow on the panel, offset down and right (key light from the upper left)
        {
            CGraphicsTransform t;
            t.translate(2.6, 4.2);
            context->setFrameColor(CColor(0, 0, 0, 46));
            context->setLineWidth(w * 1.5);
            context->drawGraphicsPath(path, CDrawContext::kPathStroked, &t);
            context->setFrameColor(CColor(0, 0, 0, 70));
            context->setLineWidth(w * 0.95);
            context->drawGraphicsPath(path, CDrawContext::kPathStroked, &t);
        }
        else if (pass == 1)     // a round braided cord: shaded as a cylinder lit from the upper left, then the weave
        {
            const CLineStyle round(CLineStyle::kLineCapRound, CLineStyle::kLineJoinRound);
            auto stroke = [&](const CColor& c, double width, double dx = 0, double dy = 0) {
                CGraphicsTransform t;
                t.translate(dx, dy);
                context->setLineStyle(round);
                context->setFrameColor(c);
                context->setLineWidth(width);
                context->drawGraphicsPath(path, CDrawContext::kPathStroked, &t);
            };
            // the weave: short dashes across the cord, ~1.1 mm apart (dash lengths are in line widths)
            auto weave = [&](const CColor& c, double width, double phase, double dx = 0, double dy = 0) {
                const double pitch = 1.1 * layout::kPtPerMm, d = pitch / 2 / width;
                CGraphicsTransform t;
                t.translate(dx, dy);
                context->setLineStyle(CLineStyle(CLineStyle::kLineCapButt, CLineStyle::kLineJoinRound, phase, {d, d}));
                context->setFrameColor(c);
                context->setLineWidth(width);
                context->drawGraphicsPath(path, CDrawContext::kPathStroked, &t);
            };
            stroke(shade(base, 0.28), w);                                   // the edge, turning away from the light
            stroke(shade(base, 0.62), w * 0.84);
            stroke(base, w * 0.58, -w * 0.05, -w * 0.07);
            stroke(lighten(base, 0.18), w * 0.30, -w * 0.10, -w * 0.14);
            const CColor dark = shade(base, 0.35), lite = lighten(base, 0.35);
            weave(CColor(dark.red, dark.green, dark.blue, 90), w * 0.84, 0.0);
            weave(CColor(lite.red, lite.green, lite.blue, 70), w * 0.46, 0.5, -w * 0.07, -w * 0.10);
            context->setLineStyle(round);
        }
        else                    // the sheen of the braid along the top, broken up by the weave
        {
            const CColor hi = lighten(base, 0.55);
            const double hw = w * 0.16, pitch = 1.1 * layout::kPtPerMm, d = pitch / 2 / hw;
            CGraphicsTransform t;
            t.translate(-w * 0.13, -w * 0.18);
            context->setLineStyle(CLineStyle(CLineStyle::kLineCapButt, CLineStyle::kLineJoinRound, 0.25, {d, d}));
            context->setFrameColor(CColor(hi.red, hi.green, hi.blue, 170));
            context->setLineWidth(hw);
            context->drawGraphicsPath(path, CDrawContext::kPathStroked, &t);
            context->setLineStyle(CLineStyle(CLineStyle::kLineCapRound, CLineStyle::kLineJoinRound));
        }
    }

    void drawPlug(CDrawContext* context, int jack, int colourIndex) const
    {
        const auto& jk = layout::kJacks[jack];
        drawPlugAt(context, pointOf(jk.centre), jk.scale, colourIndex);
    }
    void drawLoosePlug(CDrawContext* context, CPoint at, int colourIndex) const { drawPlugAt(context, at, 1.0, colourIndex); }
    void drawPlugAt(CDrawContext* context, CPoint at, double scale, int colourIndex) const
    {
        auto& img = plug[colourIndex % kNumColours];
        if (!img)
            return;
        const CRect box = rectOf(layout::kPlugBox);
        const CPoint c = pointOf(layout::kPlugCentre);
        CRect r(at.x + (box.left - c.x) * scale, at.y + (box.top - c.y) * scale, at.x + (box.right - c.x) * scale,
                at.y + (box.bottom - c.y) * scale);
        if (std::abs(scale - 1.0) < 0.01)
            img->draw(context, r);
        else
        {
            // draw the image scaled about the plug's centre
            CGraphicsTransform t;
            t.translate(-at.x, -at.y).scale(scale, scale).translate(at.x, at.y);
            CDrawContext::Transform tr(*context, t);
            img->draw(context, CRect(at.x + box.left - c.x, at.y + box.top - c.y, at.x + box.right - c.x, at.y + box.bottom - c.y));
        }
    }

    Editor* editor;
    SharedPointer<CBitmap> plug[kNumColours];
    bool dragging = false;
    int fixed = -1, colour = 0, hover = -1;
    CPoint mouse;
};

// ------------------------------------------------------------------ header bar and helpers
class Tooltip : public CView
{
public:
    Tooltip() : CView(CRect(0, 0, 10, 10)) { setMouseEnabled(false); setVisible(false); }
    void show(CPoint anchor, const std::string& a, const std::string& b)
    {
        first = a;
        second = b;
        const double w = std::max(84.0, 7.0 * double(std::max(a.size(), b.size())) + 20), h = b.empty() ? 24 : 38;
        CRect r(anchor.x - w / 2, anchor.y - h - 6, anchor.x + w / 2, anchor.y - 6);
        if (r.top < kHeader + 2)
            r.offset(0, kHeader + 2 - r.top);
        r.offset(std::max(0.0, 4 - r.left) - std::max(0.0, r.right - (kWidth - 4)), 0);
        if (isVisible())
            invalid();
        setViewSize(r);
        setMouseableArea(r);
        setVisible(true);
        invalid();
    }
    void hide()
    {
        if (isVisible())
        {
            invalid();
            setVisible(false);
        }
    }
    void draw(CDrawContext* context) override
    {
        const CRect r = getViewSize();
        if (auto path = owned(context->createRoundRectGraphicsPath(r, 5)))
        {
            context->setFillColor(CColor(14, 13, 12, 228));
            context->drawGraphicsPath(path, CDrawContext::kPathFilled);
            context->setFrameColor(CColor(150, 120, 70, 200));
            context->setLineWidth(1);
            context->drawGraphicsPath(path, CDrawContext::kPathStroked);
        }
        context->setFont(boldFont);
        context->setFontColor(CColor(240, 226, 196));
        CRect l1 = r;
        if (!second.empty()) { l1.top = r.top + 3; l1.bottom = r.top + 20; }
        context->drawString(first.c_str(), l1, kCenterText, true);
        if (!second.empty())
        {
            context->setFont(font);
            context->setFontColor(kGold);
            context->drawString(second.c_str(), CRect(r.left, r.top + 19, r.right, r.bottom - 3), kCenterText, true);
        }
        setDirty(false);
    }

private:
    SharedPointer<CFontDesc> boldFont = makeOwned<CFontDesc>("Helvetica Neue", 11.5, kBoldFace);
    SharedPointer<CFontDesc> font = makeOwned<CFontDesc>("Helvetica Neue", 10.5);
    std::string first, second;
};

class HeaderBack : public CView
{
public:
    explicit HeaderBack(const CRect& r) : CView(r)
    {
        setMouseEnabled(false);
        logo = loadImage("pbr_logo.png");
    }
    void draw(CDrawContext* context) override
    {
        const CRect r = getViewSize();
        context->setFillColor(CColor(24, 22, 20));
        context->drawRect(r, kDrawFilled);
        context->setFillColor(CColor(52, 47, 41));
        context->drawRect(CRect(r.left, r.bottom - 1, r.right, r.bottom), kDrawFilled);
        if (logo)
            logo->draw(context, CRect(12, r.top + 7, 12 + 37.3, r.top + 33));
        context->setFont(font);
        context->setFontColor(kGold);
        context->drawString("SAVANNAH DSP", CRect(54, r.top, 200, r.bottom), kLeftText, true);
        context->setFont(small);
        context->setFontColor(CColor(150, 132, 104));
        context->drawString("PATCH BAY ROUTER", CRect(160, r.top, 300, r.bottom), kLeftText, true);
        setDirty(false);
    }

private:
    SharedPointer<CFontDesc> font = makeOwned<CFontDesc>("Helvetica Neue", 12.5, kBoldFace);
    SharedPointer<CFontDesc> small = makeOwned<CFontDesc>("Helvetica Neue", 10.5, kBoldFace);
    SharedPointer<CBitmap> logo;
};

class HeaderButton : public CView
{
public:
    enum Kind { kText, kPrev, kNext, kName };
    HeaderButton(const CRect& r, Kind kind, std::function<void()> action) : CView(r), kind(kind), action(std::move(action))
    {
        font = makeOwned<CFontDesc>("Helvetica Neue", kind == kName ? 12.5 : 11.5, kind == kName ? kNormalFace : kBoldFace);
    }
    void setText(const std::string& s)
    {
        if (s != text)
        {
            text = s;
            invalid();
        }
    }
    void draw(CDrawContext* context) override
    {
        const CRect r = getViewSize();
        if (auto path = owned(context->createRoundRectGraphicsPath(r, 5)))
        {
            context->setFillColor(kind == kName ? kInk : (down ? CColor(58, 53, 46) : (hover ? CColor(44, 40, 36) : kPanel)));
            context->drawGraphicsPath(path, CDrawContext::kPathFilled);
            context->setFrameColor(kEdge);
            context->setLineWidth(1);
            context->drawGraphicsPath(path, CDrawContext::kPathStroked);
        }
        const CPoint c = r.getCenter();
        if (kind == kPrev || kind == kNext)
        {
            const CCoord d = kind == kPrev ? -1 : 1;
            if (auto tri = owned(context->createGraphicsPath()))
            {
                tri->beginSubpath(CPoint(c.x - 3 * d, c.y - 5));
                tri->addLine(CPoint(c.x + 4 * d, c.y));
                tri->addLine(CPoint(c.x - 3 * d, c.y + 5));
                tri->closeSubpath();
                context->setFillColor(kGold);
                context->drawGraphicsPath(tri, CDrawContext::kPathFilled);
            }
        }
        else
        {
            context->setFont(font);
            context->setFontColor(kind == kName ? CColor(236, 228, 214) : kGold);
            context->drawString(text.c_str(), r, kCenterText, true);
        }
        setDirty(false);
    }
    CMouseEventResult onMouseDown(CPoint&, const CButtonState& buttons) override
    {
        if (!buttons.isLeftButton())
            return kMouseEventNotHandled;
        down = true;
        invalid();
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseUp(CPoint& where, const CButtonState&) override
    {
        const bool inside = getViewSize().pointInside(where);
        down = false;
        invalid();
        if (inside && action)
            action();
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseCancel() override
    {
        down = false;
        invalid();
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseEntered(CPoint&, const CButtonState&) override
    {
        hover = true;
        invalid();
        return kMouseEventHandled;
    }
    CMouseEventResult onMouseExited(CPoint&, const CButtonState&) override
    {
        hover = false;
        invalid();
        return kMouseEventHandled;
    }

private:
    Kind kind;
    std::function<void()> action;
    SharedPointer<CFontDesc> font;
    std::string text;
    bool down = false, hover = false;
};

// ------------------------------------------------------------------ editor
namespace {
constexpr int32_t kNameTag = 9000;
}

Editor::Editor(Controller* controller) : VSTGUIEditor(controller), ctrl(controller)
{
    const double s = ctrl->windowScale();
    Steinberg::ViewRect r(0, 0, Steinberg::int32(std::lround(kWidth * s)), Steinberg::int32(std::lround(kHeight * s)));
    setRect(r);
}

Editor::~Editor() { ctrl->editorClosed(this); }

bool PLUGIN_API Editor::open(void* parent, const PlatformType& platformType)
{
    frame = new CFrame(CRect(0, 0, kWidth, kHeight), this);
    frame->setBackgroundColor(CColor(20, 17, 14));
    frame->enableTooltips(true, 600);

    // ---- header
    frame->addView(new HeaderBack(CRect(0, 0, kWidth, kHeader)));
    const CCoord t = 7, b = kHeader - 7;
    auto* prev = new HeaderButton(CRect(330, t, 356, b), HeaderButton::kPrev, [this] { ctrl->stepPreset(-1); });
    auto* next = new HeaderButton(CRect(676, t, 702, b), HeaderButton::kNext, [this] { ctrl->stepPreset(1); });
    prev->setTooltipText("Previous preset");
    next->setTooltipText("Next preset");
    frame->addView(prev);
    frame->addView(next);
    presetName = new HeaderButton(CRect(360, t, 672, b), HeaderButton::kName, [this] { showPresetMenu(); });
    presetName->setTooltipText("Presets: knob settings and cables together");
    frame->addView(presetName);
    auto* save = new HeaderButton(CRect(712, t, 770, b), HeaderButton::kText, [this] { beginNameEntry(); });
    save->setText("Save");
    save->setTooltipText("Save the knobs and cables as a preset");
    frame->addView(save);
    auto* clear = new HeaderButton(CRect(776, t, 870, b), HeaderButton::kText, [this] {
        ctrl->setCables({});
        ctrl->markModified();
    });
    clear->setText("Pull Cables");
    clear->setTooltipText("Unplug every cable: the modules run in their normalled chain");
    frame->addView(clear);
    auto* size = new HeaderButton(CRect(876, t, 950, b), HeaderButton::kText, [this] { showSettingsMenu(); });
    size->setText("Size");
    size->setTooltipText("Window size");
    frame->addView(size);
    nameEdit = new CTextEdit(CRect(360, t + 1, 672, b - 1), this, kNameTag, "");
    nameEdit->setFont(makeOwned<CFontDesc>("Helvetica Neue", 12.5));
    nameEdit->setFontColor(CColor(236, 228, 214));
    nameEdit->setBackColor(kInk);
    nameEdit->setFrameColor(kGold);
    nameEdit->setHoriAlign(kCenterText);
    nameEdit->setVisible(false);
    frame->addView(nameEdit);

    // ---- the rack
    auto* scene = new CViewContainer(CRect(0, kHeader, kWidth, kHeight));
    scene->setBackgroundColor(CColor(20, 17, 14));
    frame->addView(scene);
    const CRect full(0, 0, layout::kWidth, layout::kHeight);
    auto* back = new FrameView(full, loadStrip("pbr_background.png", 1));
    back->setMouseEnabled(false);
    scene->addView(back);
    leds = new LedLayer(full);
    for (int i = 0; i < kNumParams; ++i)
        leds->setParam(i, ctrl->getParamNormalized(ParamID(i)));
    scene->addView(leds);
    for (int i = 0; i < 13; ++i)
    {
        const CRect r = rectOf(layout::kKnobs[i]);
        knobs[i] = new RackKnob(r, loadStrip(kKnobFile[i], uint16_t(layout::kKnobFrames)), this, kKnobParam[i],
                                float(kDefaults[kKnobParam[i]]), pointOf(layout::kKnobCentres[i]), r.getWidth() * 0.42);
        knobs[i]->snapTo(float(ctrl->getParamNormalized(ParamID(kKnobParam[i]))));
        knobs[i]->setTooltipText((std::string(kKnobHelp[i]) + kDragHelp).c_str());
        scene->addView(knobs[i]);
    }
    toggles[0] = new ToggleView(rectOf(layout::kToggleNormalled), loadStrip("pbr_toggle_normalled.png", 2), this, kNormalled);
    toggles[0]->setTooltipText("NORMALLED: up, each module feeds the next (Filter > Saturator > Delay > Pitch > Gate > Reverb) "
                               "unless a cable goes in its IN. Down: only cables carry sound.");
    toggles[1] = new ToggleView(rectOf(layout::kToggleBreak), loadStrip("pbr_toggle_break.png", 2), this, kBreak);
    toggles[1]->setTooltipText("BREAK: down, a cable in a module's OUT also takes it out of the chain to the next module. "
                               "Up: the OUT is a copy and the chain carries on.");
    for (int i = 0; i < 2; ++i)
    {
        toggles[i]->show(ctrl->getParamNormalized(i == 0 ? kNormalled : kBreak) > 0.5);
        scene->addView(toggles[i]);
    }
    foot = new FootSwitch(rectOf(layout::kFootswitch), this, kBypass);
    foot->setValue(float(ctrl->getParamNormalized(kBypass)));
    foot->setTooltipText("BYPASS: the dry input goes straight to the output (the LED is lit).");
    scene->addView(foot);
    patch = new PatchLayer(full, this);
    scene->addView(patch);
    tooltip = new Tooltip();
    frame->addView(tooltip);

    headerChanged();
    timer = makeOwned<CVSTGUITimer>([this](CVSTGUITimer*) { tick(); }, 33, true);
    ctrl->editorOpened(this);
    const bool ok = frame->open(parent, platformType);
    if (ok && ctrl->windowScale() != 1.0)
        frame->setZoom(ctrl->windowScale());
    return ok;
}

void PLUGIN_API Editor::close()
{
    ctrl->editorClosed(this);
    if (timer)
        timer->stop();
    timer = nullptr;
    menu = nullptr;
    for (auto& k : knobs) k = nullptr;
    for (auto& t : toggles) t = nullptr;
    foot = nullptr;
    leds = nullptr;
    patch = nullptr;
    tooltip = nullptr;
    presetName = nullptr;
    nameEdit = nullptr;
    if (frame)
    {
        frame->forget();
        frame = nullptr;
    }
}

void Editor::setUIScale(double scale)
{
    ctrl->uiScale = scale;
    Steinberg::ViewRect r(0, 0, Steinberg::int32(std::lround(kWidth * scale)), Steinberg::int32(std::lround(kHeight * scale)));
    if (frame)
        frame->setZoom(scale);
    setRect(r);
    if (plugFrame)
        plugFrame->resizeView(this, &r);
}

void Editor::valueChanged(CControl* control)
{
    const auto tag = control->getTag();
    if (tag == kNameTag)
    {
        const std::string text = nameEdit ? nameEdit->getText().getString() : "";
        if (!text.empty())
            ctrl->savePreset(text);
        auto hide = [this] {
            if (nameEdit && presetName)
            {
                nameEdit->setVisible(false);
                presetName->setVisible(true);
            }
        };
        if (!frame || !frame->doAfterEventProcessing(hide))
            hide();
        return;
    }
    if (tag < 0 || tag >= kNumStored)
        return;
    const ParamValue v = control->getValueNormalized();
    ctrl->setParamNormalized(ParamID(tag), v);
    ctrl->performEdit(ParamID(tag), v);
    if (tag != kBypass)
        ctrl->markModified();
    for (int i = 0; i < 13; ++i)
        if (knobs[i] == control)
            showKnobValue(i);
}

void Editor::controlBeginEdit(CControl* control)
{
    const auto tag = control->getTag();
    if (tag >= 0 && tag < kNumStored)
        ctrl->beginEdit(ParamID(tag));
}

void Editor::controlEndEdit(CControl* control)
{
    const auto tag = control->getTag();
    if (tag >= 0 && tag < kNumStored)
        ctrl->endEdit(ParamID(tag));
}

void Editor::showKnobValue(int i)
{
    if (!tooltip || i < 0 || i >= 13)
        return;
    char text[32];
    valueText(kKnobParam[i], ctrl->getParamNormalized(ParamID(kKnobParam[i])), text, sizeof(text));
    const CPoint c = pointOf(layout::kKnobCentres[i]);
    const CRect r = rectOf(layout::kKnobs[i]);
    std::string title = kKnobName[i];
    if (i < 12)
        title = std::string(kModuleNames[i / 2]) + " " + title;
    for (auto& ch : title)
        ch = char(std::toupper(static_cast<unsigned char>(ch)));
    tooltip->show(CPoint(c.x, r.top + kHeader), title, text);
    turning = i;
    tooltipHold = 30;
}

void Editor::paramChanged(ParamID tag, ParamValue value)
{
    if (!frame)
        return;
    if (leds)
        leds->setParam(int(tag), value);
    for (int i = 0; i < 13; ++i)
        if (kKnobParam[i] == int(tag) && knobs[i])
            knobs[i]->moveTo(float(value));
    if (tag == kNormalled && toggles[0]) toggles[0]->show(value > 0.5);
    if (tag == kBreak && toggles[1]) toggles[1]->show(value > 0.5);
    if (tag == kBypass && foot) foot->setValue(float(value));
}

void Editor::cablesChanged()
{
    if (patch)
        patch->refresh();
}

void Editor::headerChanged()
{
    if (presetName)
        presetName->setText(ctrl->presetLabel());
}

void Editor::tick()
{
    if (leds)
        leds->tick();
    bool anyTurning = false;
    for (auto* k : knobs)
        if (k && k->isTurning())
            anyTurning = true;
    if (!anyTurning && tooltipHold > 0 && --tooltipHold == 0 && tooltip)
        tooltip->hide();
}

void Editor::beginNameEntry()
{
    if (!nameEdit || !presetName)
        return;
    const std::string current = ctrl->presetLabel();
    nameEdit->setText(current.substr(0, current.size() - (current.size() > 2 && current.back() == '*' ? 2 : 0)).c_str());
    presetName->setVisible(false);
    nameEdit->setVisible(true);
    nameEdit->takeFocus();
}

void Editor::showPresetMenu()
{
    menu = makeOwned<COptionMenu>();
    const auto all = ctrl->presets();
    const auto nFactory = factoryPresets().size();
    std::string current = ctrl->presetLabel();
    if (current.size() > 2 && current.back() == '*')
        current.resize(current.size() - 2);
    for (size_t i = 0; i < all.size(); ++i)
    {
        if (i == nFactory)
            menu->addSeparator();
        const auto& p = all[i];
        auto* item = new CCommandMenuItem(CCommandMenuItem::Desc(p.name.c_str()));
        item->setChecked(p.name == current);
        item->setActions([this, p](CCommandMenuItem*) { ctrl->loadPreset(p); });
        menu->addEntry(item);
    }
    menu->popup(frame, CPoint(360, kHeader - 4));
}

void Editor::showSettingsMenu()
{
    menu = makeOwned<COptionMenu>();
    for (double s : {0.75, 1.0, 1.25, 1.5, 1.75, 2.0})
    {
        auto* item = new CCommandMenuItem(CCommandMenuItem::Desc((std::to_string(int(std::lround(s * 100))) + "%").c_str()));
        item->setChecked(std::abs(ctrl->windowScale() - s) < 0.01);
        item->setActions([this, s](CCommandMenuItem*) {
            if (frame)
                frame->doAfterEventProcessing([this, s] { setUIScale(s); });
        });
        menu->addEntry(item);
    }
    menu->popup(frame, CPoint(876, kHeader - 4));
}

} // namespace pbr
