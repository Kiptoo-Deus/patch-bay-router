#pragma once

#include "ids.h"
#include "public.sdk/source/vst/vstguieditor.h"
#include "vstgui/lib/controls/coptionmenu.h"
#include "vstgui/lib/controls/ctextedit.h"
#include "vstgui/lib/cvstguitimer.h"

namespace pbr {

class Controller;
class RackKnob;
class ToggleView;
class FootSwitch;
class LedLayer;
class PatchLayer;
class Tooltip;
class HeaderButton;

// The rack: every pixel of the hardware is a render of the Blender model (see resource/). The cables are drawn by the
// plug-in over it, and the header bar above it.
class Editor : public Steinberg::Vst::VSTGUIEditor, public VSTGUI::IControlListener
{
public:
    explicit Editor(Controller* controller);
    ~Editor() override;

    bool PLUGIN_API open(void* parent, const VSTGUI::PlatformType& platformType) SMTG_OVERRIDE;
    void PLUGIN_API close() SMTG_OVERRIDE;

    void valueChanged(VSTGUI::CControl* control) SMTG_OVERRIDE;
    void controlBeginEdit(VSTGUI::CControl* control) SMTG_OVERRIDE;
    void controlEndEdit(VSTGUI::CControl* control) SMTG_OVERRIDE;

    // from the controller
    void paramChanged(Steinberg::Vst::ParamID tag, Steinberg::Vst::ParamValue value);
    void cablesChanged();
    void headerChanged();

    void setUIScale(double scale);
    void showKnobValue(int knob);     // the value bubble over a knob being turned
    Controller* controller() const { return ctrl; }

private:
    void tick();
    void showPresetMenu();
    void showSettingsMenu();
    void beginNameEntry();

    Controller* ctrl;
    RackKnob* knobs[13] {};
    ToggleView* toggles[2] {};
    FootSwitch* foot = nullptr;
    LedLayer* leds = nullptr;
    PatchLayer* patch = nullptr;
    Tooltip* tooltip = nullptr;
    HeaderButton* presetName = nullptr;
    VSTGUI::CTextEdit* nameEdit = nullptr;
    VSTGUI::SharedPointer<VSTGUI::COptionMenu> menu;
    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> timer;
    int turning = -1;                 // knob being turned
    int tooltipHold = 0;
};

} // namespace pbr
