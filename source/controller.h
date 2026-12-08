#pragma once

#include "ids.h"
#include "presets.h"
#include "public.sdk/source/vst/vsteditcontroller.h"
#include <string>
#include <vector>

namespace pbr {

class Editor;

class Controller : public Steinberg::Vst::EditController
{
public:
    static Steinberg::FUnknown* createInstance(void*) { return static_cast<Steinberg::Vst::IEditController*>(new Controller); }

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream* state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setParamNormalized(Steinberg::Vst::ParamID tag, Steinberg::Vst::ParamValue value) SMTG_OVERRIDE;
    Steinberg::IPlugView* PLUGIN_API createView(Steinberg::FIDString name) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) SMTG_OVERRIDE;   // preset name, window size
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) SMTG_OVERRIDE;

    void editorOpened(Editor* e) { editors.push_back(e); }
    void editorClosed(Editor* e);

    // ---- cables: the controller keeps the patch and sends every change to the processor
    const std::vector<Cable>& cables() const { return patchCables; }
    void setCables(const std::vector<Cable>& c, bool fromUser = true);
    int cableAt(int jack) const;            // index of the cable plugged into the jack, or -1
    void connect(int a, int b, int colour);
    void disconnect(int jack);

    // ---- presets: the factory patches, then the user's own (~/Library/Application Support/Savannah DSP/Patch Bay Router)
    std::vector<Patch> presets() const;
    void loadPreset(const Patch& p);
    void stepPreset(int direction);
    bool savePreset(const std::string& name);
    static std::string presetFolder();
    std::string presetLabel() const { return presetName + (modified ? " *" : ""); }
    void markModified();

    double uiScale = 0.0;    // 0.75 .. 2.0 of 1120 x 548 points; 0 = not chosen yet (autoScale)
    double windowScale() const { return uiScale > 0 ? uiScale : autoScale(); }
    static double autoScale();   // about 70% of the main screen's width, in the Size menu's steps

private:
    void sendCables();
    void notifyEditors();
    static bool readPresetFile(const std::string& path, Patch& p);

    std::vector<Editor*> editors;
    std::vector<Cable> patchCables;
    std::string presetName = "Studio Patch";
    bool modified = false;
};

} // namespace pbr
