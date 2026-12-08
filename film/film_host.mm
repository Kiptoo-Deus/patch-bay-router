// Records the demo film from the real plug-in: loads the built VST3, plays film/music.f32 through its processor in
// step with the picture, drives its window with scripted mouse moves (the cables are patched live, the knobs turned)
// and pipes 1920 x 1080 frames to ffmpeg. The script (film/script.txt) has one command per line:
//
//   card <image> <seconds> <title> | <subtitle>      a full-screen card over a picture (the audio keeps playing)
//   caption <text>                                     the caption under the window from now on ("-" clears it)
//   wait <seconds>
//   move <x> <y> <seconds>                             the pointer glides to a point (window points, unzoomed)
//   drag <jack> <jack> <seconds>                       patch a cable: press on the first jack, carry it to the second
//   pull <jack>                                        Alt-click: pull the cable in that jack
//   turn <knob 0-12> <value 0-1> <seconds>             drag the knob up or down to the value
//   click <x> <y>                                      click (window points, unzoomed)
//   cardhold <image> <seconds> <title> | <subtitle>  the same, and it stays up (the end card)
//   fade <seconds>                                     fade picture and sound out at the end
//
// Jacks are written <Module>.<IN|OUT|MOD|M00..M22>, e.g. Delay.OUT or Reverb.M12.
//   film_host <PatchBayRouter.vst3> <script.txt> <music.f32> <out.mp4>
#import <Cocoa/Cocoa.h>

#include "ids.h"
#include "layout.h"
#include "base/source/fstreamer.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

constexpr double kFps = 30, kRate = 48000, kZoom = 1.7;
constexpr int kW = 1920, kH = 1080, kSamplesPerFrame = int(kRate / kFps);

// Edits from the window, queued for the next audio block (what a DAW does)
class Handler : public IComponentHandler
{
public:
    std::map<ParamID, ParamValue> pending;
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue v) override { pending[id] = v; return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32) override { return kResultOk; }
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override
    {
        if (FUnknownPrivate::iidEqual(iid, IComponentHandler::iid) || FUnknownPrivate::iidEqual(iid, FUnknown::iid))
        {
            *obj = this;
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
};

int jackByName(const std::string& s)
{
    const auto dot = s.find('.');
    if (dot == std::string::npos)
        return -1;
    const std::string mod = s.substr(0, dot), slot = s.substr(dot + 1);
    for (int m = 0; m < pbr::kNumModules; ++m)
        if (mod == pbr::kModuleNames[m])
        {
            if (slot == "IN") return pbr::jackId(m, pbr::kIn);
            if (slot == "OUT") return pbr::jackId(m, pbr::kOut);
            if (slot == "MOD") return pbr::jackId(m, pbr::kMod);
            if (slot.size() == 3 && slot[0] == 'M') return pbr::multJack(m, slot[1] - '0', slot[2] - '0');
        }
    return -1;
}

double ease(double t) { return t < 0.5 ? 2 * t * t : 1 - std::pow(-2 * t + 2, 2) / 2; }

} // namespace

int main(int argc, char** argv)
{
    if (argc < 5)
    {
        std::fprintf(stderr, "usage: film_host <plugin.vst3> <script.txt> <music.f32> <out.mp4>\n");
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
        if (!module) { std::fprintf(stderr, "could not load: %s\n", error.c_str()); return 1; }
        IPtr<PlugProvider> provider;
        for (auto& info : module->getFactory().classInfos())
            if (info.category() == kVstAudioEffectClass)
            {
                provider = owned(new PlugProvider(module->getFactory(), info, true));
                break;
            }
        if (!provider || !provider->initialize()) { std::fprintf(stderr, "plug-in failed to initialize\n"); return 1; }
        auto component = provider->getComponentPtr();
        auto controller = provider->getControllerPtr();
        static Handler handler;
        controller->setComponentHandler(&handler);

        // window at 170%: the controller's saved state carries the size
        {
            MemoryStream ms;
            IBStreamer w(&ms, kLittleEndian);
            const std::string name = "Studio Patch";
            w.writeInt32(2);
            w.writeInt32(int32(name.size()));
            w.writeRaw(name.data(), int32(name.size()));
            w.writeInt8(0);
            w.writeDouble(kZoom);
            ms.seek(0, IBStream::kIBSeekSet, nullptr);
            controller->setState(&ms);
        }

        // ---- audio
        std::ifstream fin(argv[3], std::ios::binary | std::ios::ate);
        if (!fin) { std::fprintf(stderr, "cannot read %s\n", argv[3]); return 1; }
        std::vector<float> music(size_t(fin.tellg()) / sizeof(float));
        fin.seekg(0);
        fin.read(reinterpret_cast<char*>(music.data()), std::streamsize(music.size() * sizeof(float)));
        const size_t musicFrames = music.size() / 2;
        FUnknownPtr<IAudioProcessor> processor(component);
        ProcessSetup setup {kOffline, kSample32, kSamplesPerFrame, kRate};
        component->activateBus(kAudio, kInput, 0, true);
        component->activateBus(kAudio, kOutput, 0, true);
        processor->setupProcessing(setup);
        component->setActive(true);
        processor->setProcessing(true);
        std::vector<float> inL(kSamplesPerFrame), inR(kSamplesPerFrame), outL(kSamplesPerFrame), outR(kSamplesPerFrame);
        float* ins[2] = {inL.data(), inR.data()};
        float* outs[2] = {outL.data(), outR.data()};
        AudioBusBuffers inBus, outBus;
        inBus.numChannels = outBus.numChannels = 2;
        inBus.channelBuffers32 = ins;
        outBus.channelBuffers32 = outs;
        ParameterChanges inChanges(64), outChanges(pbr::kNumParams);
        ProcessData data;
        data.numSamples = kSamplesPerFrame;
        data.symbolicSampleSize = kSample32;
        data.numInputs = data.numOutputs = 1;
        data.inputs = &inBus;
        data.outputs = &outBus;
        data.inputParameterChanges = &inChanges;
        data.outputParameterChanges = &outChanges;
        std::string audioPath = std::string(argv[4]) + ".f32";
        FILE* audioOut = std::fopen(audioPath.c_str(), "wb");
        size_t playhead = 0;
        double gain = 1.0;

        // ---- window
        auto view = owned(controller->createView(ViewType::kEditor));
        ViewRect size;
        if (!view || view->getSize(&size) != kResultTrue) { std::fprintf(stderr, "no editor view\n"); return 1; }
        const double winW = size.getWidth(), winH = size.getHeight();
        NSWindow* window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, winW, winH) styleMask:NSWindowStyleMaskBorderless
                                                         backing:NSBackingStoreBuffered defer:NO];
        window.acceptsMouseMovedEvents = YES;
        if (view->attached((__bridge void*)window.contentView, kPlatformTypeNSView) != kResultTrue) { std::fprintf(stderr, "attach failed\n"); return 1; }
        [NSApp activateIgnoringOtherApps:YES];
        [window makeKeyAndOrderFront:nil];
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.5]];
        std::printf("window %.0f x %.0f\n", winW, winH);

        // ---- video out
        const std::string cmd = std::string("ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s ") + std::to_string(kW) + "x" +
                                std::to_string(kH) + " -r 30 -i - -c:v libx264 -preset medium -crf 17 -pix_fmt yuv420p \"" +
                                argv[4] + ".video.mp4\"";
        FILE* video = popen(cmd.c_str(), "w");
        NSBitmapImageRep* canvas = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:kW pixelsHigh:kH bitsPerSample:8
                                                                     samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                                      colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:kW * 4 bitsPerPixel:32];
        const NSRect winRect = NSMakeRect((kW - winW) / 2, kH - 10 - winH, winW, winH);   // in canvas coords (y up)
        std::string caption;
        double captionAlpha = 0, mouseX = winW * 0.6, mouseY = winH * 0.55;   // pointer, window coords (y down)
        bool mouseDown = false;
        NSImage* cardImage = nil;
        std::string cardTitle, cardSub;
        double cardAlpha = 0, cardTarget = 0;
        long frameNo = 0;

        auto sendMouse = [&](NSEventType type, NSEventModifierFlags mods = 0) {
            NSEvent* e = [NSEvent mouseEventWithType:type location:NSMakePoint(mouseX, winH - mouseY) modifierFlags:mods
                                           timestamp:[NSProcessInfo processInfo].systemUptime windowNumber:window.windowNumber
                                             context:nil eventNumber:0 clickCount:1 pressure:1.0];
            [window sendEvent:e];
        };

        // one video frame: audio for 1/30 s, the window's timers, a capture, the composite
        auto frame = [&]() { @autoreleasepool {      // every frame's images are released at once, not at the end
            inChanges.clearQueue();
            for (auto& [id, v] : handler.pending)
            {
                int32 index = 0;
                if (auto* q = inChanges.addParameterData(id, index))
                    q->addPoint(0, v, index);
            }
            handler.pending.clear();
            outChanges.clearQueue();
            for (int i = 0; i < kSamplesPerFrame; ++i)
            {
                const size_t k = playhead + size_t(i);
                inL[size_t(i)] = k < musicFrames ? music[2 * k] : 0.f;
                inR[size_t(i)] = k < musicFrames ? music[2 * k + 1] : 0.f;
            }
            playhead += kSamplesPerFrame;
            processor->process(data);
            for (int32 i = 0; i < outChanges.getParameterCount(); ++i)
                if (auto* q = outChanges.getParameterData(i))
                {
                    ParamValue v;
                    int32 offset;
                    if (q->getPointCount() > 0 && q->getPoint(q->getPointCount() - 1, offset, v) == kResultTrue)
                        controller->setParamNormalized(q->getParameterId(), v);
                }
            std::vector<float> inter(2 * kSamplesPerFrame);
            for (int i = 0; i < kSamplesPerFrame; ++i)
            {
                inter[2 * size_t(i)] = float(outL[size_t(i)] * gain);
                inter[2 * size_t(i) + 1] = float(outR[size_t(i)] * gain);
            }
            std::fwrite(inter.data(), sizeof(float), inter.size(), audioOut);

            [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1.0 / kFps]];
            NSView* cv = window.contentView;
            [cv setNeedsDisplay:YES];
            [window displayIfNeeded];
            NSBitmapImageRep* rep = [cv bitmapImageRepForCachingDisplayInRect:cv.bounds];
            [cv cacheDisplayInRect:cv.bounds toBitmapImageRep:rep];

            captionAlpha += (caption.empty() ? -1 : 1) * 0.12;
            captionAlpha = std::clamp(captionAlpha, 0.0, 1.0);
            cardAlpha += (cardTarget - cardAlpha) * 0.18;
            if (std::abs(cardTarget - cardAlpha) < 0.01) cardAlpha = cardTarget;

            [NSGraphicsContext saveGraphicsState];
            NSGraphicsContext* g = [NSGraphicsContext graphicsContextWithBitmapImageRep:canvas];
            [NSGraphicsContext setCurrentContext:g];
            g.imageInterpolation = NSImageInterpolationHigh;
            [[NSColor colorWithRed:0.078 green:0.067 blue:0.055 alpha:1] setFill];
            NSRectFill(NSMakeRect(0, 0, kW, kH));
            [rep drawInRect:winRect fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:NO hints:nil];
            // the pointer
            {
                const double px = winRect.origin.x + mouseX, py = winRect.origin.y + winH - mouseY;
                NSBezierPath* p = [NSBezierPath bezierPath];
                [p moveToPoint:NSMakePoint(px, py)];
                [p lineToPoint:NSMakePoint(px, py - 26)];
                [p lineToPoint:NSMakePoint(px + 7, py - 20)];
                [p lineToPoint:NSMakePoint(px + 12, py - 31)];
                [p lineToPoint:NSMakePoint(px + 17, py - 29)];
                [p lineToPoint:NSMakePoint(px + 12, py - 18)];
                [p lineToPoint:NSMakePoint(px + 20, py - 18)];
                [p closePath];
                [[NSColor colorWithWhite:0 alpha:0.35] setFill];
                NSAffineTransform* sh = [NSAffineTransform transform];
                [sh translateXBy:2 yBy:-2];
                NSBezierPath* shadow = [sh transformBezierPath:p];
                [shadow fill];
                [[NSColor whiteColor] setFill];
                [p fill];
                [[NSColor blackColor] setStroke];
                p.lineWidth = 1.4;
                [p stroke];
                if (mouseDown)
                {
                    NSBezierPath* ring = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(px - 14, py - 14, 28, 28)];
                    [[NSColor colorWithRed:0.95 green:0.78 blue:0.47 alpha:0.55] setStroke];
                    ring.lineWidth = 2.5;
                    [ring stroke];
                }
            }
            // caption
            if (captionAlpha > 0)
            {
                NSMutableParagraphStyle* ps = [[NSMutableParagraphStyle alloc] init];
                ps.alignment = NSTextAlignmentCenter;
                NSDictionary* attrs = @{NSFontAttributeName: [NSFont fontWithName:@"Helvetica Neue Medium" size:34] ?: [NSFont systemFontOfSize:34],
                                        NSForegroundColorAttributeName: [NSColor colorWithRed:0.95 green:0.90 blue:0.80 alpha:captionAlpha],
                                        NSParagraphStyleAttributeName: ps};
                [[NSString stringWithUTF8String:caption.c_str()] drawInRect:NSMakeRect(60, 40, kW - 120, 50) withAttributes:attrs];
            }
            // card
            if (cardAlpha > 0.005 && cardImage)
            {
                [cardImage drawInRect:NSMakeRect(0, 0, kW, kH) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:cardAlpha];
                NSGradient* shade = [[NSGradient alloc] initWithStartingColor:[NSColor colorWithWhite:0 alpha:0.78 * cardAlpha]
                                                                  endingColor:[NSColor colorWithWhite:0 alpha:0]];
                [shade drawInRect:NSMakeRect(0, 0, kW, 420) angle:90];
                NSMutableParagraphStyle* ps = [[NSMutableParagraphStyle alloc] init];
                ps.alignment = NSTextAlignmentCenter;
                NSDictionary* t = @{NSFontAttributeName: [NSFont fontWithName:@"Baskerville" size:76] ?: [NSFont systemFontOfSize:76],
                                    NSForegroundColorAttributeName: [NSColor colorWithRed:0.96 green:0.91 blue:0.82 alpha:cardAlpha],
                                    NSKernAttributeName: @6, NSParagraphStyleAttributeName: ps};
                NSDictionary* s = @{NSFontAttributeName: [NSFont fontWithName:@"Helvetica Neue" size:32] ?: [NSFont systemFontOfSize:32],
                                    NSForegroundColorAttributeName: [NSColor colorWithRed:0.84 green:0.70 blue:0.48 alpha:cardAlpha],
                                    NSParagraphStyleAttributeName: ps};
                [[NSString stringWithUTF8String:cardTitle.c_str()] drawInRect:NSMakeRect(0, 150, kW, 100) withAttributes:t];
                [[NSString stringWithUTF8String:cardSub.c_str()] drawInRect:NSMakeRect(0, 92, kW, 50) withAttributes:s];
            }
            if (gain < 1.0)
            {
                [[NSColor colorWithWhite:0 alpha:1.0 - gain] setFill];
                NSRectFillUsingOperation(NSMakeRect(0, 0, kW, kH), NSCompositingOperationSourceOver);
            }
            [NSGraphicsContext restoreGraphicsState];
            std::fwrite([canvas bitmapData], 1, size_t(kW) * kH * 4, video);
            ++frameNo;
        } };
        auto waitFor = [&](double sec) { for (int i = 0, n = int(std::lround(sec * kFps)); i < n; ++i) frame(); };
        // glide the pointer to (x, y) window points (unzoomed) over sec; while the button is held, these are drags
        auto glide = [&](double x, double y, double sec, double arc = 0) {
            const double x0 = mouseX, y0 = mouseY, x1 = x * kZoom, y1 = y * kZoom;
            const int n = std::max(1, int(std::lround(sec * kFps)));
            for (int i = 1; i <= n; ++i)
            {
                const double t = ease(double(i) / n);
                mouseX = x0 + (x1 - x0) * t;
                mouseY = y0 + (y1 - y0) * t + arc * std::sin(M_PI * t);
                sendMouse(mouseDown ? NSEventTypeLeftMouseDragged : NSEventTypeMouseMoved);
                frame();
            }
        };
        auto jackPoint = [](int j) { return NSMakePoint(pbr::layout::kJacks[j].centre.x, 40 + pbr::layout::kJacks[j].centre.y); };

        // ---- the script
        std::ifstream script(argv[2]);
        std::string line;
        while (std::getline(script, line))
        {
            if (line.empty() || line[0] == '#')
                continue;
            std::istringstream ss(line);
            std::string op;
            ss >> op;
            if (op == "wait") { double s; ss >> s; waitFor(s); }
            else if (op == "caption")
            {
                std::getline(ss, caption);
                caption.erase(0, caption.find_first_not_of(' '));
                if (caption == "-") caption.clear();
            }
            else if (op == "card" || op == "cardhold")     // cardhold: the card stays up (the end card)
            {
                std::string img, rest;
                double s;
                ss >> img >> s;
                std::getline(ss, rest);
                const auto bar = rest.find('|');
                cardTitle = rest.substr(0, bar);
                cardSub = bar == std::string::npos ? "" : rest.substr(bar + 1);
                auto trim = [](std::string& v) { v.erase(0, v.find_first_not_of(' ')); while (!v.empty() && v.back() == ' ') v.pop_back(); };
                trim(cardTitle);
                trim(cardSub);
                cardImage = [[NSImage alloc] initWithContentsOfFile:[NSString stringWithUTF8String:img.c_str()]];
                cardTarget = 1;
                cardAlpha = frameNo == 0 ? 1 : cardAlpha;
                waitFor(s);
                if (op == "card")
                    cardTarget = 0;
            }
            else if (op == "move") { double x, y, s; ss >> x >> y >> s; glide(x, y, s); }
            else if (op == "click")
            {
                double x, y;
                ss >> x >> y;
                glide(x, y, 0.6);
                mouseDown = true;
                sendMouse(NSEventTypeLeftMouseDown);
                waitFor(0.12);
                mouseDown = false;
                sendMouse(NSEventTypeLeftMouseUp);
                waitFor(0.2);
            }
            else if (op == "drag")
            {
                std::string a, b;
                double s;
                ss >> a >> b >> s;
                const int ja = jackByName(a), jb = jackByName(b);
                if (ja < 0 || jb < 0) { std::fprintf(stderr, "unknown jack in: %s\n", line.c_str()); continue; }
                const NSPoint pa = jackPoint(ja), pb = jackPoint(jb);
                glide(pa.x, pa.y, 0.7);
                mouseDown = true;
                sendMouse(NSEventTypeLeftMouseDown);
                waitFor(0.15);
                glide(pb.x, pb.y, s, std::min(60.0, std::hypot(pb.x - pa.x, pb.y - pa.y) * 0.25) * kZoom);
                waitFor(0.1);
                mouseDown = false;
                sendMouse(NSEventTypeLeftMouseUp);
                waitFor(0.2);
            }
            else if (op == "pull")
            {
                std::string a;
                ss >> a;
                const int ja = jackByName(a);
                if (ja < 0) { std::fprintf(stderr, "unknown jack: %s\n", a.c_str()); continue; }
                const NSPoint pa = jackPoint(ja);
                glide(pa.x, pa.y, 0.7);
                mouseDown = true;
                sendMouse(NSEventTypeLeftMouseDown, NSEventModifierFlagOption);
                waitFor(0.12);
                mouseDown = false;
                sendMouse(NSEventTypeLeftMouseUp, NSEventModifierFlagOption);
                waitFor(0.2);
            }
            else if (op == "turn")
            {
                int k;
                double target, s;
                ss >> k >> target >> s;
                if (k < 0 || k > 12) continue;
                static const int param[13] = {pbr::kCutoff, pbr::kResonance, pbr::kDrive, pbr::kTone, pbr::kTime, pbr::kFeedback,
                                              pbr::kShift, pbr::kPitchMix, pbr::kThreshold, pbr::kRelease, pbr::kSize, pbr::kReverbMix, pbr::kMasterGain};
                const auto& c = pbr::layout::kKnobCentres[k];
                glide(c.x, 40 + c.y, 0.7);
                mouseDown = true;
                sendMouse(NSEventTypeLeftMouseDown);
                waitFor(0.1);
                const double now = controller->getParamNormalized(param[k]);
                const double dy = (target - now) * 260.0;      // the knob's vertical drag: 260 points end to end
                glide(c.x, 40 + c.y - dy, s);
                waitFor(0.1);
                mouseDown = false;
                sendMouse(NSEventTypeLeftMouseUp);
                glide(c.x + 30, 40 + c.y + 34, 0.4);
            }
            else if (op == "fade")
            {
                double s;
                ss >> s;
                const int n = int(std::lround(s * kFps));
                for (int i = 0; i < n; ++i)
                {
                    gain = 1.0 - double(i + 1) / n;
                    frame();
                }
            }
            std::printf("%6.1f s  %s\n", frameNo / kFps, line.c_str());
            std::fflush(stdout);
        }
        pclose(video);
        std::fclose(audioOut);
        processor->setProcessing(false);
        component->setActive(false);
        view->removed();
        // mux: the recorded audio with the video
        const std::string mux = std::string("ffmpeg -loglevel error -y -i \"") + argv[4] + ".video.mp4\" -f f32le -ar 48000 -ac 2 -i \"" +
                                audioPath + "\" -c:v copy -af loudnorm=I=-16:TP=-1.5:LRA=11 -ar 48000 -c:a aac -b:a 256k -shortest \"" + argv[4] + "\"";
        const int r = std::system(mux.c_str());
        std::printf("%ld frames (%.1f s) -> %s %s\n", frameNo, frameNo / kFps, argv[4], r == 0 ? "" : "(mux FAILED)");
        return r == 0 ? 0 : 1;
    }
}
