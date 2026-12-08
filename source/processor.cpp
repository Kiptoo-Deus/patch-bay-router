#include "processor.h"
#include "presets.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include <algorithm>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace pbr {

namespace {
constexpr int32 kStateVersion = 1;

// peak (linear) -> LED brightness: dark below -48 dBFS, full at 0 dBFS
double ledLevel(float peak) { return peak <= 0.f ? 0.0 : std::clamp((20.0 * std::log10(peak) + 48.0) / 48.0, 0.0, 1.0); }
// peak -> meter position: -60 dBFS .. +6 dBFS
double meterLevel(float peak) { return peak <= 0.f ? 0.0 : std::clamp((20.0 * std::log10(peak) + 60.0) / 66.0, 0.0, 1.0); }
} // namespace

Processor::Processor()
{
    setControllerClass(kControllerUID);
    for (int i = 0; i < kNumStored; ++i)
        params[i] = kDefaults[i];
    setCables(factoryPresets()[0].cables);
}

tresult PLUGIN_API Processor::initialize(FUnknown* context)
{
    const tresult r = AudioEffect::initialize(context);
    if (r != kResultOk)
        return r;
    addAudioInput(STR16("Input"), SpeakerArr::kStereo);
    addAudioOutput(STR16("Output"), SpeakerArr::kStereo);
    return kResultOk;
}

void Processor::setCables(const std::vector<Cable>& c)
{
    cables = c;
    if (cables.size() > size_t(kMaxCables))
        cables.resize(size_t(kMaxCables));
    patch.publish(cables.data(), int(cables.size()));
}

tresult PLUGIN_API Processor::notify(IMessage* message)
{
    if (message && FIDStringsEqual(message->getMessageID(), kMsgPatch))
    {
        const void* data = nullptr;
        uint32 size = 0;
        if (message->getAttributes()->getBinary("cables", data, size) == kResultOk)
        {
            std::vector<Cable> c(size / 3);
            const auto* p = static_cast<const uint8*>(data);
            for (size_t i = 0; i < c.size(); ++i)
                c[i] = {p[3 * i], p[3 * i + 1], p[3 * i + 2]};
            setCables(c);
        }
        return kResultOk;
    }
    return AudioEffect::notify(message);
}

tresult PLUGIN_API Processor::setBusArrangements(SpeakerArrangement* inputs, int32 numIns, SpeakerArrangement* outputs, int32 numOuts)
{
    // stereo -> stereo, mono -> mono, and mono -> stereo (Logic offers that on mono tracks)
    if (numIns == 1 && numOuts == 1 && (outputs[0] == SpeakerArr::kMono || outputs[0] == SpeakerArr::kStereo)
        && (inputs[0] == outputs[0] || (inputs[0] == SpeakerArr::kMono && outputs[0] == SpeakerArr::kStereo)))
        return AudioEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
    return kResultFalse;
}

tresult PLUGIN_API Processor::canProcessSampleSize(int32 symbolicSampleSize)
{
    return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API Processor::setupProcessing(ProcessSetup& setup)
{
    engine.prepare(setup.sampleRate);
    reportInterval = std::max(64, int(setup.sampleRate / 60.0));   // ~60 LED updates a second
    return AudioEffect::setupProcessing(setup);
}

tresult PLUGIN_API Processor::setActive(TBool state)
{
    if (state)
    {
        engine.reset();
        levels = {};
        for (double& s : sent) s = -1.0;
    }
    return AudioEffect::setActive(state);
}

Settings Processor::settings() const
{
    Settings s;
    for (int i = 0; i < kNumKnobParams; ++i)
        s.knob[i] = float(params[i]);
    s.normalled = params[kNormalled] > 0.5;
    s.breakNormals = params[kBreak] > 0.5;
    s.bypass = params[kBypass] > 0.5;
    s.masterGain = float(masterGain(params[kMasterGain]));
    return s;
}

void Processor::report(ProcessData& data)
{
    if (!data.outputParameterChanges)
        return;
    auto send = [&](ParamID id, double v) {
        if (std::abs(v - sent[id]) < 0.008)
            return;
        int32 index = 0;
        if (auto* q = data.outputParameterChanges->addParameterData(id, index))
            q->addPoint(0, v, index);
        sent[id] = v;
    };
    send(kMeterL, meterLevel(levels.outL));
    send(kMeterR, meterLevel(levels.outR));
    send(kClipLed, levels.clip ? 1.0 : 0.0);
    send(kSignalLed, ledLevel(levels.in));
    for (int m = 0; m < kNumModules; ++m)
        for (int j = 0; j < 3; ++j)
            send(ParamID(kJackLed0 + 3 * m + j), ledLevel(levels.jack[m][j]));
    for (int r = 0; r < kNumRows; ++r)
        send(ParamID(kRowLed0 + r), ledLevel(levels.row[r]));
    levels = {};
}

tresult PLUGIN_API Processor::process(ProcessData& data)
{
    if (auto* changes = data.inputParameterChanges)
    {
        for (int32 i = 0, n = changes->getParameterCount(); i < n; ++i)
        {
            auto* q = changes->getParameterData(i);
            if (!q || q->getParameterId() >= kNumStored || q->getPointCount() <= 0)
                continue;
            ParamValue v;
            int32 offset;
            if (q->getPoint(q->getPointCount() - 1, offset, v) == kResultTrue)
                params[q->getParameterId()] = v;
        }
    }
    if (data.numSamples <= 0 || data.numInputs == 0 || data.numOutputs == 0)
        return kResultOk;
    const int32 ins = data.inputs[0].numChannels, outs = data.outputs[0].numChannels;
    if (ins <= 0 || outs <= 0)
        return kResultOk;
    // a mono input feeding a stereo output is read as the same signal on both sides
    float* inPtrs[2] = {data.inputs[0].channelBuffers32[0], data.inputs[0].channelBuffers32[ins > 1 ? 1 : 0]};
    const int32 channels = std::min<int32>(outs, 2);

    engine.process(patch.acquire(), inPtrs, data.outputs[0].channelBuffers32, channels,
                   data.numSamples, settings(), levels);
    for (int32 c = channels; c < data.outputs[0].numChannels; ++c)
        std::fill_n(data.outputs[0].channelBuffers32[c], data.numSamples, 0.f);
    data.outputs[0].silenceFlags = 0;

    reportCountdown -= data.numSamples;
    if (reportCountdown <= 0)
    {
        report(data);
        reportCountdown = reportInterval;
    }
    return kResultOk;
}

// State: version, the stored parameters, then the cables (count + 3 bytes each).
tresult PLUGIN_API Processor::setState(IBStream* state)
{
    IBStreamer s(state, kLittleEndian);
    int32 version = 0;
    if (!s.readInt32(version) || version != kStateVersion)
        return kResultFalse;
    for (double& p : params)
    {
        double v;
        if (!s.readDouble(v))
            return kResultFalse;
        p = std::clamp(v, 0.0, 1.0);
    }
    int32 count = 0;
    if (!s.readInt32(count) || count < 0 || count > kMaxCables)
        return kResultFalse;
    std::vector<Cable> c(static_cast<size_t>(count));
    for (auto& cb : c)
        if (!s.readInt8u(cb.a) || !s.readInt8u(cb.b) || !s.readInt8u(cb.colour))
            return kResultFalse;
    setCables(c);
    return kResultOk;
}

tresult PLUGIN_API Processor::getState(IBStream* state)
{
    IBStreamer s(state, kLittleEndian);
    s.writeInt32(kStateVersion);
    for (double p : params)
        s.writeDouble(p);
    s.writeInt32(int32(cables.size()));
    for (const auto& c : cables)
    {
        s.writeInt8u(c.a);
        s.writeInt8u(c.b);
        s.writeInt8u(c.colour);
    }
    return kResultOk;
}

} // namespace pbr
