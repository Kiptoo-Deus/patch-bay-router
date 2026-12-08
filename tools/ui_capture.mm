// Loads the built plug-in, plays a test signal through it, opens its editor in an off-screen window, drives it with
// mouse events (knobs, toggles, patching a cable, pulling one) and saves PNGs.
//   ui_capture <path/to/PatchBayRouter.vst3> <output-folder>
#import <Cocoa/Cocoa.h>

#include "base/source/fstreamer.h"
#include "ids.h"
#include "layout.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

static void pump(double seconds)
{
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}

static bool capture(NSView* view, const std::string& path)
{
    [view setNeedsDisplay:YES];
    [view.window displayIfNeeded];
    NSBitmapImageRep* rep = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
    [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
    NSData* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    return [png writeToFile:[NSString stringWithUTF8String:path.c_str()] atomically:YES];
}

// the number of cables in the processor's saved state
static int stateCables(IComponent* component)
{
    MemoryStream ms;
    if (component->getState(&ms) != kResultOk)
        return -1;
    ms.seek(0, IBStream::kIBSeekSet, nullptr);
    IBStreamer s(&ms, kLittleEndian);
    int32 v = 0, n = -1;
    double d;
    s.readInt32(v);
    for (int i = 0; i < pbr::kNumStored; ++i)
        s.readDouble(d);
    s.readInt32(n);
    return n;
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: ui_capture <plugin.vst3> <output-folder>\n");
        return 2;
    }
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        static HostApplication host;
        PluginContextFactory::instance().setPluginContext(&host);

        std::string error;
        auto module = VST3::Hosting::Module::create(argv[1], error);
        if (!module)
        {
            std::fprintf(stderr, "could not load: %s\n", error.c_str());
            return 1;
        }
        IPtr<PlugProvider> provider;
        for (auto& info : module->getFactory().classInfos())
            if (info.category() == kVstAudioEffectClass)
            {
                provider = owned(new PlugProvider(module->getFactory(), info, true));
                break;
            }
        if (!provider || !provider->initialize())
        {
            std::fprintf(stderr, "no audio effect class, or it failed to initialize\n");
            return 1;
        }
        auto component = provider->getComponentPtr();
        auto controller = provider->getControllerPtr();

        // ---- audio: a tone burst through the default patch
        {
            FUnknownPtr<IAudioProcessor> processor(component);
            const int32 block = 4096, blocks = 24;
            ProcessSetup setup {kRealtime, kSample32, block, 48000.0};
            component->activateBus(kAudio, kInput, 0, true);
            component->activateBus(kAudio, kOutput, 0, true);
            processor->setupProcessing(setup);
            component->setActive(true);
            processor->setProcessing(true);
            std::vector<float> inL(block), inR(block), outL(block), outR(block);
            float* ins[2] = {inL.data(), inR.data()};
            float* outs[2] = {outL.data(), outR.data()};
            AudioBusBuffers inBus, outBus;
            inBus.numChannels = outBus.numChannels = 2;
            inBus.channelBuffers32 = ins;
            outBus.channelBuffers32 = outs;
            ProcessData data;
            data.numSamples = block;
            data.symbolicSampleSize = kSample32;
            data.numInputs = data.numOutputs = 1;
            data.inputs = &inBus;
            data.outputs = &outBus;
            double peak = 0, energy = 0;
            bool finite = true;
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < block; ++i)
                {
                    const long n = long(b) * block + i;
                    inL[i] = inR[i] = n < 24000 ? 0.4f * float(std::sin(2.0 * M_PI * 220.0 * n / 48000.0)) : 0.f;
                }
                processor->process(data);
                for (int i = 0; i < block; ++i)
                {
                    finite = finite && std::isfinite(outL[i]) && std::isfinite(outR[i]);
                    peak = std::max(peak, double(std::fabs(outL[i])));
                    energy += outL[i] * outL[i];
                }
            }
            std::printf("audio: peak %.3f, rms %.3f, %s\n", peak, std::sqrt(energy / (block * blocks)),
                        finite ? "all samples finite" : "NON-FINITE OUTPUT");
            processor->setProcessing(false);
            component->setActive(false);
        }
        std::printf("default patch: %d cables in the saved state\n", stateCables(component));

        // ---- the window
        auto view = owned(controller->createView(ViewType::kEditor));
        ViewRect size;
        if (!view || view->getSize(&size) != kResultTrue)
        {
            std::fprintf(stderr, "no editor view\n");
            return 1;
        }
        std::printf("editor size %d x %d\n", size.getWidth(), size.getHeight());
        NSWindow* window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, size.getWidth(), size.getHeight())
                                                       styleMask:NSWindowStyleMaskTitled
                                                         backing:NSBackingStoreBuffered
                                                           defer:NO];
        if (view->attached((__bridge void*)window.contentView, kPlatformTypeNSView) != kResultTrue)
        {
            std::fprintf(stderr, "attach failed\n");
            return 1;
        }
        [NSApp activateIgnoringOtherApps:YES];
        [window makeKeyAndOrderFront:nil];
        pump(0.5);
        const std::string out = argv[2];
        bool ok = capture(window.contentView, out + "/plugin_default.png");

        const double h = size.getHeight(), top = 40;
        const double z = size.getWidth() / pbr::layout::kWidth;     // the window opens at the automatic size: points -> pixels
        auto mouse = [&](NSEventType type, double x, double yTop, NSEventModifierFlags mods = 0) {
            NSEvent* e = [NSEvent mouseEventWithType:type location:NSMakePoint(x * z, h - yTop * z) modifierFlags:mods
                                           timestamp:[NSProcessInfo processInfo].systemUptime
                                        windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1.0];
            [window sendEvent:e];
        };
        auto click = [&](double x, double y) { mouse(NSEventTypeLeftMouseDown, x, y); mouse(NSEventTypeLeftMouseUp, x, y); pump(0.2); };
        auto P = [&](int id) { return controller->getParamNormalized(id); };
        using namespace pbr::layout;

        // knob: drag up from its centre
        {
            const double before = P(pbr::kCutoff);
            const double cx = kKnobCentres[0].x, cy = top + kKnobCentres[0].y;
            mouse(NSEventTypeLeftMouseDown, cx, cy);
            for (int d = 0; d <= 60; d += 4)
                mouse(NSEventTypeLeftMouseDragged, cx, cy - d);
            pump(0.3);
            ok = capture(window.contentView, out + "/plugin_turning.png") && ok;
            mouse(NSEventTypeLeftMouseUp, cx, cy - 60);
            std::printf("cutoff knob dragged up: %.3f -> %.3f\n", before, P(pbr::kCutoff));
        }
        // toggles
        auto centreOf = [](const Box& b) { return NSMakePoint((b.left + b.right) / 2, (b.top + b.bottom) / 2); };
        {
            const NSPoint c = centreOf(kToggleNormalled);
            click(c.x, top + c.y);
            std::printf("click NORMALLED: %.0f (expected 0)\n", P(pbr::kNormalled));
            click(c.x, top + c.y);
            const NSPoint f = centreOf(kFootswitch);
            click(f.x, top + f.y);
            std::printf("click BYPASS footswitch: %.0f (expected 1)\n", P(pbr::kBypass));
            click(f.x, top + f.y);
        }
        // patch a new cable: Delay M20 to Reverb MOD, by dragging
        {
            const auto& a = kJacks[pbr::multJack(pbr::kDelay, 2, 0)];
            const auto& b = kJacks[pbr::jackId(pbr::kReverb, pbr::kMod)];
            const int before = stateCables(component);
            mouse(NSEventTypeLeftMouseDown, a.centre.x, top + a.centre.y);
            for (int k = 1; k <= 20; ++k)
                mouse(NSEventTypeLeftMouseDragged, a.centre.x + (b.centre.x - a.centre.x) * k / 20.0,
                      top + a.centre.y + (b.centre.y - a.centre.y) * k / 20.0 + 30 * std::sin(M_PI * k / 20.0));
            pump(0.2);
            ok = capture(window.contentView, out + "/plugin_dragging.png") && ok;
            mouse(NSEventTypeLeftMouseUp, b.centre.x, top + b.centre.y);
            pump(0.3);
            std::printf("patch Delay mult 3 to Reverb MOD: cables %d -> %d (expected +1)\n", before, stateCables(component));
            ok = capture(window.contentView, out + "/plugin_patched.png") && ok;
            // Alt-click pulls it again
            mouse(NSEventTypeLeftMouseDown, b.centre.x, top + b.centre.y, NSEventModifierFlagOption);
            mouse(NSEventTypeLeftMouseUp, b.centre.x, top + b.centre.y, NSEventModifierFlagOption);
            pump(0.3);
            std::printf("Alt-click Reverb MOD: cables %d (expected %d)\n", stateCables(component), before);
        }
        // what the audio side reports: every LED lit, meter near the top
        for (int id = pbr::kMeterL; id < pbr::kNumParams; ++id)
            controller->setParamNormalized(id, id <= pbr::kMeterR ? 0.88 : 0.9);
        pump(0.6);
        ok = capture(window.contentView, out + "/plugin_lit.png") && ok;
        view->removed();
        view = nullptr;
        [window orderOut:nil];
        std::printf("%s\n", ok ? "captures saved" : "a capture FAILED");
        return ok ? 0 : 1;
    }
}
