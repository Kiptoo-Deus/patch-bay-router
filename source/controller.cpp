#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "controller.h"
#include "editor.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ustring.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace pbr {

namespace {

constexpr const char* kKeys[kNumKnobParams] = {"cutoff", "resonance", "drive", "tone", "time", "feedback",
                                               "shift", "pitch_mix", "threshold", "release", "size", "reverb_mix"};

// A 0..1 parameter that shows and accepts its real value ("1.40 kHz", "35%")
class DisplayParam : public Parameter
{
public:
    DisplayParam(const TChar* title, ParamID tag, ParamValue def) : Parameter(title, tag, nullptr, def, 0, ParameterInfo::kCanAutomate) {}

    void toString(ParamValue n, String128 string) const SMTG_OVERRIDE
    {
        char text[32];
        valueText(int(info.id), n, text, sizeof(text));
        UString(string, 128).fromAscii(text);
    }
    bool fromString(const TChar* string, ParamValue& n) const SMTG_OVERRIDE
    {
        char text[32];
        UString(const_cast<TChar*>(string), 128).toAscii(text, sizeof(text));
        char* end = nullptr;
        if (info.id == kTone)      // "Flat", "Dark 40%", "Bright 40%" (or a plain percentage)
        {
            const char* num = text;
            double sign = 0;
            if (text[0] == 'F' || text[0] == 'f') { n = 0.5; return true; }
            if (text[0] == 'D' || text[0] == 'd') { sign = -1; num = text + 4; }
            if (text[0] == 'B' || text[0] == 'b') { sign = 1; num = text + 6; }
            const double v = std::strtod(num, &end);
            if (end == num)
                return false;
            n = std::clamp(sign == 0 ? v / 100.0 : 0.5 + sign * v / 200.0, 0.0, 1.0);
            return true;
        }
        const double v = std::strtod(text, &end);
        if (end == text)
            return false;
        const bool kilo = end && (*end == 'k' || *end == 'K' || (*end == ' ' && (end[1] == 'k' || end[1] == 'K')));
        const bool secs = end && (*end == 's' || (*end == ' ' && end[1] == 's'));
        switch (info.id)
        {
            case kCutoff: n = std::log(std::clamp(kilo ? v * 1000 : v, 20.0, 20000.0) / 20.0) / std::log(1000.0); break;
            case kDrive: n = v / 36.0; break;
            case kTime: n = std::log(std::clamp(secs ? v * 1000 : v, 1.0, 2000.0)) / std::log(2000.0); break;
            case kFeedback: n = v / 110.0; break;
            case kShift: n = v / 24.0 + 0.5; break;
            case kThreshold: n = (v + 80.0) / 80.0; break;
            case kRelease: n = std::log(std::clamp(secs ? v * 1000 : v, 5.0, 2000.0) / 5.0) / std::log(400.0); break;
            case kMasterGain: n = v <= -100 ? 0.0 : 0.75 * std::pow(std::pow(10.0, v / 20.0), 1.0 / 4.8); break;
            default: n = v / 100.0; break;
        }
        n = std::clamp(n, 0.0, 1.0);
        return true;
    }
};

Parameter* toggle(const TChar* title, ParamID tag, double def)
{
    return new Parameter(title, tag, nullptr, def, 1, ParameterInfo::kCanAutomate);
}

std::string trim(std::string s)
{
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n'))
        s.pop_back();
    while (!s.empty() && s.front() == ' ')
        s.erase(s.begin());
    return s;
}

} // namespace

// ------------------------------------------------------------------ parameters
tresult PLUGIN_API Controller::initialize(FUnknown* context)
{
    const tresult r = EditController::initialize(context);
    if (r != kResultOk)
        return r;
    const TChar* names[kNumKnobParams] = {STR16("Filter Cutoff"), STR16("Filter Resonance"), STR16("Saturator Drive"),
                                          STR16("Saturator Tone"), STR16("Delay Time"), STR16("Delay Feedback"),
                                          STR16("Pitch Shift"), STR16("Pitch Mix"), STR16("Gate Threshold"),
                                          STR16("Gate Release"), STR16("Reverb Size"), STR16("Reverb Mix")};
    for (int i = 0; i < kNumKnobParams; ++i)
        parameters.addParameter(new DisplayParam(names[i], ParamID(i), kDefaults[i]));
    parameters.addParameter(toggle(STR16("Normalled"), kNormalled, kDefaults[kNormalled]));
    parameters.addParameter(toggle(STR16("Break Normals"), kBreak, kDefaults[kBreak]));
    parameters.addParameter(new DisplayParam(STR16("Master Gain"), kMasterGain, kDefaults[kMasterGain]));
    auto* bypass = new Parameter(STR16("Bypass"), kBypass, nullptr, kDefaults[kBypass], 1,
                                 ParameterInfo::kCanAutomate | ParameterInfo::kIsBypass);
    parameters.addParameter(bypass);

    const int32 ro = ParameterInfo::kIsReadOnly | ParameterInfo::kIsHidden;
    parameters.addParameter(STR16("Meter L"), nullptr, 0, 0., ro, kMeterL);
    parameters.addParameter(STR16("Meter R"), nullptr, 0, 0., ro, kMeterR);
    parameters.addParameter(STR16("Clip"), nullptr, 0, 0., ro, kClipLed);
    parameters.addParameter(STR16("Signal"), nullptr, 0, 0., ro, kSignalLed);
    for (int i = kJackLed0; i < kNumParams; ++i)
    {
        static const char* const kJackNames[3] = {"In", "Out", "Mod"};
        char name[32];
        if (i < kRowLed0) std::snprintf(name, sizeof(name), "LED %s %s", kModuleNames[(i - kJackLed0) / 3], kJackNames[(i - kJackLed0) % 3]);
        else std::snprintf(name, sizeof(name), "LED Mult %d", i - kRowLed0 + 1);
        String128 title;
        UString(title, 128).fromAscii(name);
        parameters.addParameter(title, nullptr, 0, 0., ro, ParamID(i));
    }
    patchCables = factoryPresets()[0].cables;
    return kResultOk;
}

tresult PLUGIN_API Controller::setComponentState(IBStream* state)
{
    if (!state)
        return kResultFalse;
    IBStreamer s(state, kLittleEndian);
    int32 version = 0;
    if (!s.readInt32(version) || version != 1)
        return kResultFalse;
    for (int i = 0; i < kNumStored; ++i)
    {
        double v;
        if (!s.readDouble(v))
            return kResultFalse;
        setParamNormalized(static_cast<ParamID>(i), std::clamp(v, 0.0, 1.0));
    }
    int32 count = 0;
    if (!s.readInt32(count) || count < 0 || count > kMaxCables)
        return kResultFalse;
    std::vector<Cable> c(static_cast<size_t>(count));
    for (auto& cb : c)
        if (!s.readInt8u(cb.a) || !s.readInt8u(cb.b) || !s.readInt8u(cb.colour))
            return kResultFalse;
    setCables(c, false);    // the processor already has these
    return kResultOk;
}

tresult PLUGIN_API Controller::setParamNormalized(ParamID tag, ParamValue value)
{
    const tresult r = EditController::setParamNormalized(tag, value);
    for (auto* e : editors)
        e->paramChanged(tag, value);
    return r;
}

IPlugView* PLUGIN_API Controller::createView(FIDString name)
{
    if (name && FIDStringsEqual(name, ViewType::kEditor))
        return new Editor(this);
    return nullptr;
}

void Controller::editorClosed(Editor* e)
{
    editors.erase(std::remove(editors.begin(), editors.end(), e), editors.end());
}

double Controller::autoScale()
{
#if defined(__APPLE__)
    const double screenW = CGDisplayBounds(CGMainDisplayID()).size.width;   // points
#elif defined(_WIN32)
    // pixels, divided by the system DPI scale: Windows sizes plug-in windows in scaled units too
    const double screenW = GetSystemMetrics(SM_CXSCREEN) / std::max(1.0, GetDpiForSystem() / 96.0);
#else
    const double screenW = 1920;
#endif
    const double want = 0.7 * screenW / 1120.0;
    double best = 1.0;
    for (double s : {1.0, 1.25, 1.5, 1.75, 2.0})
        if (std::abs(s - want) < std::abs(best - want))
            best = s;
    return best;
}

// Controller state: version (2), preset name, modified flag, window scale (0 = automatic).
tresult PLUGIN_API Controller::setState(IBStream* state)
{
    IBStreamer s(state, kLittleEndian);
    int32 version = 0;
    if (!s.readInt32(version) || version < 1 || version > 2)
        return kResultFalse;
    char name[256] = {};
    int8 mod = 0;
    double scale = 1.0;
    int32 len = 0;
    if (!s.readInt32(len) || len < 0 || len > 255 || s.readRaw(name, len) != len)
        return kResultFalse;
    presetName = std::string(name, size_t(len));
    if (s.readInt8(mod))
        modified = mod != 0;
    // version 1 saved 1.0 when nobody had chosen a size: such projects open at the automatic size
    if (s.readDouble(scale) && version >= 2)
        uiScale = scale > 0 ? std::clamp(scale, 0.75, 2.0) : 0.0;
    notifyEditors();
    return kResultOk;
}

tresult PLUGIN_API Controller::getState(IBStream* state)
{
    IBStreamer s(state, kLittleEndian);
    s.writeInt32(2);
    const auto n = std::min<size_t>(presetName.size(), 255);
    s.writeInt32(int32(n));
    s.writeRaw(presetName.data(), int32(n));
    s.writeInt8(modified ? 1 : 0);
    s.writeDouble(uiScale);
    return kResultOk;
}

// ------------------------------------------------------------------ cables
void Controller::sendCables()
{
    if (auto msg = owned(allocateMessage()))
    {
        msg->setMessageID(kMsgPatch);
        std::vector<uint8> bytes;
        for (const auto& c : patchCables)
        {
            bytes.push_back(c.a);
            bytes.push_back(c.b);
            bytes.push_back(c.colour);
        }
        msg->getAttributes()->setBinary("cables", bytes.empty() ? nullptr : bytes.data(), uint32(bytes.size()));
        sendMessage(msg);
    }
}

void Controller::setCables(const std::vector<Cable>& c, bool fromUser)
{
    patchCables.clear();
    for (const auto& cb : c)
        if (cb.a < kNumJacks && cb.b < kNumJacks && cb.a != cb.b && cableAt(cb.a) < 0 && cableAt(cb.b) < 0
            && int(patchCables.size()) < kMaxCables)
            patchCables.push_back(cb);
    if (fromUser)
        sendCables();
    for (auto* e : editors)
        e->cablesChanged();
}

int Controller::cableAt(int jack) const
{
    for (size_t i = 0; i < patchCables.size(); ++i)
        if (patchCables[i].a == jack || patchCables[i].b == jack)
            return int(i);
    return -1;
}

void Controller::connect(int a, int b, int colour)
{
    auto c = patchCables;
    c.push_back({uint8_t(a), uint8_t(b), uint8_t(colour)});
    setCables(c);
    markModified();
}

void Controller::disconnect(int jack)
{
    const int i = cableAt(jack);
    if (i < 0)
        return;
    auto c = patchCables;
    c.erase(c.begin() + i);
    setCables(c);
    markModified();
}

// ------------------------------------------------------------------ presets
std::string Controller::presetFolder()
{
#if defined(_WIN32)
    const char* appData = std::getenv("APPDATA");          // C:\\Users\\<name>\\AppData\\Roaming
    return std::string(appData ? appData : ".") + "\\Savannah DSP\\Patch Bay Router\\Presets";
#else
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/Library/Application Support/Savannah DSP/Patch Bay Router/Presets";
#endif
}

// Preset file: "Patch Bay Router preset 1", then key=value lines; cables as "cable=<jack a> <jack b> <colour>".
bool Controller::readPresetFile(const std::string& path, Patch& p)
{
    std::ifstream in(path);
    std::string line;
    if (!in || !std::getline(in, line) || line.rfind("Patch Bay Router preset", 0) != 0)
        return false;
    for (int i = 0; i < kNumKnobParams; ++i)
        p.knob[i] = kDefaults[i];
    p.name = std::filesystem::path(path).stem().string();
    while (std::getline(in, line))
    {
        const auto eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        if (key == "name") p.name = val;
        else if (key == "description") p.desc = val;
        else if (key == "normalled") p.normalled = val == "1";
        else if (key == "break") p.breakNormals = val == "1";
        else if (key == "cable")
        {
            std::istringstream ss(val);
            int a, b, c;
            if (ss >> a >> b >> c && a >= 0 && a < kNumJacks && b >= 0 && b < kNumJacks && c >= 0 && c < kNumColours)
                p.cables.push_back({uint8_t(a), uint8_t(b), uint8_t(c)});
        }
        else
            for (int i = 0; i < kNumKnobParams; ++i)
                if (key == kKeys[i])
                    p.knob[i] = std::clamp(std::strtod(val.c_str(), nullptr), 0.0, 1.0);
    }
    return !p.name.empty();
}

std::vector<Patch> Controller::presets() const
{
    std::vector<Patch> all = factoryPresets();
    std::vector<Patch> user;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(presetFolder(), ec))
    {
        Patch p;
        if (entry.path().extension() == ".pbrpatch" && readPresetFile(entry.path().string(), p))
            user.push_back(p);
    }
    std::sort(user.begin(), user.end(), [](const Patch& a, const Patch& b) { return a.name < b.name; });
    all.insert(all.end(), user.begin(), user.end());
    return all;
}

void Controller::loadPreset(const Patch& p)
{
    auto set = [&](ParamID id, double v) {
        beginEdit(id);
        setParamNormalized(id, v);
        performEdit(id, v);
        endEdit(id);
    };
    for (int i = 0; i < kNumKnobParams; ++i)
        set(ParamID(i), p.knob[i]);
    set(kNormalled, p.normalled ? 1.0 : 0.0);
    set(kBreak, p.breakNormals ? 1.0 : 0.0);
    setCables(p.cables);
    presetName = p.name;
    modified = false;
    notifyEditors();
}

void Controller::stepPreset(int direction)
{
    const auto all = presets();
    int at = 0;
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].name == presetName)
            at = int(i);
    const int n = int(all.size());
    loadPreset(all[size_t(((at + direction) % n + n) % n)]);
}

bool Controller::savePreset(const std::string& raw)
{
    std::string name;
    for (char c : raw)
        if (c != '/' && c != ':' && c != '\\' && static_cast<unsigned char>(c) >= 32)
            name += c;
    name = trim(name);
    while (!name.empty() && name.front() == '.')
        name.erase(name.begin());
    if (name.empty())
        return false;
    std::error_code ec;
    std::filesystem::create_directories(presetFolder(), ec);
    std::ofstream out(presetFolder() + "/" + name + ".pbrpatch");
    if (!out)
        return false;
    out << "Patch Bay Router preset 1\nname=" << name << "\n";
    for (int i = 0; i < kNumKnobParams; ++i)
        out << kKeys[i] << "=" << getParamNormalized(ParamID(i)) << "\n";
    out << "normalled=" << (getParamNormalized(kNormalled) > 0.5 ? 1 : 0) << "\n";
    out << "break=" << (getParamNormalized(kBreak) > 0.5 ? 1 : 0) << "\n";
    for (const auto& c : patchCables)
        out << "cable=" << int(c.a) << " " << int(c.b) << " " << int(c.colour) << "\n";
    if (!out.good())
        return false;
    presetName = name;
    modified = false;
    notifyEditors();
    return true;
}

void Controller::markModified()
{
    if (!modified)
    {
        modified = true;
        notifyEditors();
    }
}

void Controller::notifyEditors()
{
    for (auto* e : editors)
        e->headerChanged();
}

} // namespace pbr
