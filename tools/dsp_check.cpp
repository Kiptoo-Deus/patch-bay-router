// Offline check of the audio engine: plays drum hits and a chord through every factory preset and reports level,
// peak, non-finite samples, the LED levels and speed. Also checks that the routing handles every jack pair.
#include "dsp.h"
#include "presets.h"
#include <chrono>
#include <cstdio>
#include <random>

using namespace pbr;

int main()
{
    const double sr = 48000;
    const int n = int(sr * 6), block = 256;
    std::vector<float> inL(n), inR(n), outL(n), outR(n);
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> bi(-1.f, 1.f);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const float chord = float(0.12 * (std::sin(2 * M_PI * 220 * t) + std::sin(2 * M_PI * 277.2 * t) + std::sin(2 * M_PI * 329.6 * t)));
        const int k = i % 24000;
        const float hit = k < 4000 ? float(0.6 * std::exp(-k / 500.0)) * bi(rng) : 0.f;
        const float gateChord = (i / 48000) % 2 == 0 ? chord : 0.f;   // a second on, a second off
        inL[i] = gateChord + hit;
        inR[i] = gateChord * 0.9f + hit;
    }
    double totalSec = 0, audioSec = 0;
    int failures = 0;
    for (const auto& p : factoryPresets())
    {
        PatchExchange px;
        px.publish(p.cables.data(), int(p.cables.size()));
        Engine e;
        e.prepare(sr);
        Settings s;
        for (int i = 0; i < kNumKnobParams; ++i) s.knob[i] = float(p.knob[i]);
        s.normalled = p.normalled;
        s.breakNormals = p.breakNormals;
        s.masterGain = float(masterGain(kDefaults[kMasterGain]));
        Levels lv;
        std::copy(inL.begin(), inL.end(), outL.begin());
        std::copy(inR.begin(), inR.end(), outR.begin());
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; i += block)
        {
            float* io[2] = {&outL[i], &outR[i]};
            e.process(px.acquire(), io, io, 2, std::min(block, n - i), s, lv);
        }
        totalSec += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        audioSec += n / sr;
        double rms = 0, peak = 0;
        int bad = 0;
        for (int i = 0; i < n; ++i)
        {
            if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) ++bad;
            rms += outL[i] * outL[i];
            peak = std::max(peak, double(std::fabs(outL[i])));
        }
        rms = std::sqrt(rms / n);
        std::printf("%-18s rms %.3f  peak %.3f  non-finite %d  cables %2zu  LEDs in/out:", p.name.c_str(), rms, peak, bad, p.cables.size());
        for (int m = 0; m < kNumModules; ++m) std::printf(" %.2f/%.2f", lv.jack[m][kIn], lv.jack[m][kOut]);
        std::printf("\n");
        if (bad || rms < 0.005 || peak > 4.0) { std::printf("  ^^ FAIL\n"); ++failures; }
    }
    std::printf("cpu: %.2f%% of one core (stereo, 48 kHz)\n", 100.0 * totalSec / audioSec);

    // random patches: never blow up, whatever is plugged where
    std::uniform_int_distribution<int> jack(0, kNumJacks - 1);
    for (int trial = 0; trial < 40; ++trial)
    {
        std::vector<Cable> c;
        bool used[kNumJacks] {};
        for (int k = 0; k < 14; ++k)
        {
            int a = jack(rng), b = jack(rng);
            if (a == b || used[a] || used[b]) continue;
            used[a] = used[b] = true;
            c.push_back({uint8_t(a), uint8_t(b), 0});
        }
        PatchExchange px;
        px.publish(c.data(), int(c.size()));
        Engine e;
        e.prepare(sr);
        Settings s;
        for (int i = 0; i < kNumKnobParams; ++i) s.knob[i] = std::uniform_real_distribution<float>(0, 1)(rng);
        s.masterGain = 1.f;
        Levels lv;
        std::copy(inL.begin(), inL.end(), outL.begin());
        std::copy(inR.begin(), inR.end(), outR.begin());
        for (int i = 0; i < n / 2; i += block)
        {
            float* io[2] = {&outL[i], &outR[i]};
            e.process(px.acquire(), io, io, 2, std::min(block, n / 2 - i), s, lv);
        }
        double peak = 0;
        int bad = 0;
        for (int i = 0; i < n / 2; ++i) { if (!std::isfinite(outL[i])) ++bad; peak = std::max(peak, double(std::fabs(outL[i]))); }
        if (bad || peak > 8.0) { std::printf("random patch %d: peak %.2f non-finite %d  FAIL\n", trial, peak, bad); ++failures; }
    }
    std::printf("random patches: done\n%s\n", failures ? "FAILURES" : "all good");
    return failures ? 1 : 0;
}
