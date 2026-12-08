#pragma once

// The audio side of Patch Bay Router: six effect modules and the patch engine that wires them together.
// No allocation or locking happens after prepare(); the cables reach the audio thread through PatchExchange.

#include "ids.h"
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace pbr {

constexpr int kBlock = 32;     // sub-block: a cable that feeds an earlier module is delayed by one of these
constexpr float kPi = 3.14159265358979f;
constexpr float kLoopGain = 0.42f;   // level of a signal patched back to an earlier module
constexpr float kLoopCeiling = 0.2f; // a feedback signal louder than this (peak) is turned down, so loops that ring stay tame

inline float dbToGain(float db) { return std::pow(10.f, db / 20.f); }
inline float onePoleCoef(float ms, float fs) { return 1.f - std::exp(-1.f / (0.001f * ms * fs)); }
// Keeps sums of several sources and feedback loops bounded (about 12 dB of headroom, then a soft knee).
inline float softLimit(float x) { return 4.f * std::tanh(0.25f * x); }

// ---------------------------------------------------------------- building blocks
class Smoother
{
public:
    void setTime(float ms, float fs) { coef = onePoleCoef(ms, fs); }
    void snap(float v) { value = v; }
    float next(float target) { value += coef * (target - value); return value; }
    float value = 0.f;
private:
    float coef = 1.f;
};

class EnvFollower
{
public:
    void prepare(float fs, float attackMs, float releaseMs) { att = onePoleCoef(attackMs, fs); rel = onePoleCoef(releaseMs, fs); }
    float process(float x)
    {
        const float a = std::fabs(x);
        env += (a > env ? att : rel) * (a - env);
        return env;
    }
    float env = 0.f;
private:
    float att = 1.f, rel = 1.f;
};

// Delay line with 4-point Hermite interpolation; size is rounded up to a power of two.
class DelayLine
{
public:
    void prepare(int maxSamples)
    {
        int n = 1;
        while (n < maxSamples + 4)
            n <<= 1;
        buf.assign(size_t(n), 0.f);
        mask = n - 1;
        pos = 0;
    }
    void reset() { std::fill(buf.begin(), buf.end(), 0.f); pos = 0; }
    void push(float x) { pos = (pos + 1) & mask; buf[size_t(pos)] = x; }
    float tap(int d) const { return buf[size_t((pos - d) & mask)]; }
    float read(float d) const   // d >= 1
    {
        const int i = int(d);
        const float f = d - float(i);
        const float xm1 = tap(i - 1), x0 = tap(i), x1 = tap(i + 1), x2 = tap(i + 2);
        const float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }
    float readLinear(float d) const
    {
        const int i = int(d);
        const float f = d - float(i);
        return tap(i) + f * (tap(i + 1) - tap(i));
    }
private:
    std::vector<float> buf;
    int mask = 0, pos = 0;
};

struct DcBlocker
{
    float x1 = 0.f, y1 = 0.f, r = 0.995f;
    void prepare(float fs) { r = 1.f - 2.f * kPi * 20.f / fs; }
    float process(float x) { const float y = x - x1 + r * y1; x1 = x; y1 = y + 1e-20f; return y; }
};

using Buf = float[2][kBlock];

// ---------------------------------------------------------------- modules
// Each module turns `in` into `out` for n samples. `mod` is the MOD jack's envelope (0..1) when patched;
// the gate takes its key signal instead.

class FilterModule      // resonant 12 dB/oct low-pass (state-variable, TPT); MOD opens the cutoff up to 4 octaves
{
public:
    void prepare(float fs_) { fs = fs_; cut.setTime(20, fs); res.setTime(20, fs); reset(); }
    void reset() { std::memset(ic1, 0, sizeof(ic1)); std::memset(ic2, 0, sizeof(ic2)); cut.snap(-1); }
    void process(const Buf& in, Buf& out, int n, float cutoffN, float resN, float mod)
    {
        if (cut.value < 0) { cut.snap(cutoffN); res.snap(resN); }
        for (int i = 0; i < n; ++i)
        {
            const float c = cut.next(cutoffN), q = res.next(resN);
            float fc = float(cutoffHz(c)) * std::exp2(4.f * mod);
            fc = std::min(fc, 0.45f * fs);
            const float g = std::tan(kPi * fc / fs);
            const float k = 2.f - 1.94f * q;
            const float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
            for (int ch = 0; ch < 2; ++ch)
            {
                const float x = in[ch][i] * (1.f - 0.25f * q);       // a little less level as it starts to ring
                const float v3 = x - ic2[ch];
                const float v1 = a1 * ic1[ch] + a2 * v3;
                const float v2 = ic2[ch] + a2 * ic1[ch] + a3 * v3;
                ic1[ch] = 2.f * v1 - ic1[ch] + 1e-20f;
                ic2[ch] = 2.f * v2 - ic2[ch] + 1e-20f;
                out[ch][i] = v2;
            }
        }
    }
private:
    float fs = 48000.f, ic1[2] {}, ic2[2] {};
    Smoother cut, res;
};

class SaturatorModule   // asymmetric tanh drive with level compensation, then a tilt tone; MOD adds up to 24 dB drive
{
public:
    void prepare(float fs_)
    {
        fs = fs_;
        drive.setTime(30, fs); tone.setTime(30, fs);
        lpCoef = 1.f - std::exp(-2.f * kPi * 1200.f / fs);
        for (auto& d : dc) d.prepare(fs);
        reset();
    }
    void reset() { lp[0] = lp[1] = 0.f; drive.snap(-1); }
    void process(const Buf& in, Buf& out, int n, float driveN, float toneN, float mod)
    {
        if (drive.value < 0) { drive.snap(driveN); tone.snap(toneN); }
        constexpr float bias = 0.18f;
        const float tb = std::tanh(bias);
        for (int i = 0; i < n; ++i)
        {
            const float db = float(driveDb(drive.next(driveN))) + 24.f * mod;
            const float g = dbToGain(db);
            const float comp = 1.f / std::sqrt(g);
            const float t = tone.next(toneN);
            for (int ch = 0; ch < 2; ++ch)
            {
                const float wet = std::min(1.f, db * (1.f / 3.f));        // Drive 0 = clean, full drive by +3 dB
                float y = (std::tanh(g * in[ch][i] + bias) - tb) * comp;
                y = in[ch][i] + wet * (dc[ch].process(y) - in[ch][i]);
                lp[ch] += lpCoef * (y - lp[ch]);
                out[ch][i] = lp[ch] + (y - lp[ch]) * (2.f * t);
            }
        }
    }
private:
    float fs = 48000.f, lpCoef = 0.1f, lp[2] {};
    Smoother drive, tone;
    DcBlocker dc[2];
};

class DelayModule       // echoes added to the dry signal; tape-like glide on time changes; MOD stretches the time
{
public:
    void prepare(float fs_)
    {
        fs = fs_;
        for (auto& l : line) l.prepare(int(2.2f * fs) + 8);
        time.setTime(180, fs); fb.setTime(30, fs);
        lpCoef = 1.f - std::exp(-2.f * kPi * 6500.f / fs);
        for (auto& d : dc) d.prepare(fs);
        reset();
    }
    void reset() { for (auto& l : line) l.reset(); lp[0] = lp[1] = 0.f; time.snap(-1); }
    void process(const Buf& in, Buf& out, int n, float timeN, float fbN, float mod)
    {
        if (time.value < 0) { time.snap(float(delayMs(timeN)) * (1.f + 0.6f * mod)); fb.snap(fbN); }
        for (int i = 0; i < n; ++i)
        {
            const float ms = time.next(float(delayMs(timeN)) * (1.f + 0.6f * mod));
            const float d = std::clamp(ms * 0.001f * fs, 2.f, 2.1f * fs);
            const float amt = float(feedbackAmt(fb.next(fbN)));
            for (int ch = 0; ch < 2; ++ch)
            {
                const float wet = line[ch].read(d);
                lp[ch] += lpCoef * (wet - lp[ch]);
                const float w = std::tanh(in[ch][i] + amt * dc[ch].process(lp[ch]));
                line[ch].push(w);
                out[ch][i] = in[ch][i] + std::min(1.f, 3.f * amt) * 0.75f * wet;   // Feedback 0 = no echo
            }
        }
    }
private:
    float fs = 48000.f, lpCoef = 0.5f, lp[2] {};
    DelayLine line[2];
    Smoother time, fb;
    DcBlocker dc[2];
};

class PitchModule       // two crossfading read heads (granular shifter); MOD raises the pitch up to an octave
{
public:
    void prepare(float fs_)
    {
        fs = fs_;
        window = 0.055f * fs;
        for (auto& l : line) l.prepare(int(window * 2.f) + 16);
        ratio.setTime(15, fs); mix.setTime(20, fs);
        reset();
    }
    void reset() { for (auto& l : line) l.reset(); phase = 0.f; ratio.snap(-1); }
    void process(const Buf& in, Buf& out, int n, float shiftN, float mixN, float mod)
    {
        const float target = std::exp2((float(shiftSemis(shiftN)) + 12.f * mod) / 12.f);
        if (ratio.value < 0) { ratio.snap(target); mix.snap(mixN); }
        for (int i = 0; i < n; ++i)
        {
            const float r = ratio.next(target), m = mix.next(mixN);
            phase += (1.f - r) / window;
            phase -= std::floor(phase);
            const float p2 = phase + 0.5f - std::floor(phase + 0.5f);
            const float w1 = std::sin(kPi * phase), w2 = std::sin(kPi * p2);
            for (int ch = 0; ch < 2; ++ch)
            {
                line[ch].push(in[ch][i]);
                const float wet = line[ch].read(2.f + phase * window) * w1 * w1 + line[ch].read(2.f + p2 * window) * w2 * w2;
                out[ch][i] = in[ch][i] * (1.f - m) + wet * m;
            }
        }
    }
private:
    float fs = 48000.f, window = 2400.f, phase = 0.f;
    DelayLine line[2];
    Smoother ratio, mix;
};

class GateModule        // noise gate with hold and hysteresis; MOD is the sidechain key
{
public:
    void prepare(float fs_)
    {
        fs = fs_;
        det.prepare(fs, 0.3f, 25.f);
        attack = onePoleCoef(0.8f, fs);
        reset();
    }
    void reset() { det.env = 0.f; gain = 0.f; hold = 0; open = false; }
    void process(const Buf& in, Buf& out, int n, float thrN, float relN, const float* key)
    {
        const float thr = dbToGain(float(thresholdDb(thrN)));
        const float thrClose = thr * 0.63f;   // 4 dB of hysteresis
        const float rel = onePoleCoef(float(releaseMs(relN)), fs);
        const int holdSamples = int(0.015f * fs);
        for (int i = 0; i < n; ++i)
        {
            const float k = key ? key[i] : 0.5f * (in[0][i] + in[1][i]);
            const float lvl = det.process(k);
            if (lvl > thr) { open = true; hold = holdSamples; }
            else if (lvl < thrClose && hold <= 0) open = false;
            if (hold > 0) --hold;
            const float target = (open || thrN <= 0.f) ? 1.f : 0.f;
            gain += (target > gain ? attack : rel) * (target - gain);
            out[0][i] = in[0][i] * gain;
            out[1][i] = in[1][i] * gain;
        }
    }
    float gainNow() const { return gain; }
private:
    float fs = 48000.f, attack = 1.f, gain = 0.f;
    int hold = 0;
    bool open = false;
    EnvFollower det;
};

class ReverbModule      // 8-line feedback delay network with input diffusion; MOD adds to the mix
{
public:
    void prepare(float fs_)
    {
        fs = fs_;
        for (int i = 0; i < 8; ++i) lines[i].prepare(int(kBaseMs[i] * 0.001f * fs * 1.7f + 0.0006f * fs) + 16);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 4; ++i) diff[c][i].prepare(int(kDiffMs[i] * 0.001f * fs * (c ? 1.07f : 1.f)) + 4);
        size.setTime(250, fs); mix.setTime(30, fs);
        modStep = 2.f * kPi * 0.6f / fs;       // ~0.6 Hz
        modDepth = 0.00025f * fs;              // up to 0.5 ms
        wetDc[0].prepare(fs); wetDc[1].prepare(fs);
        reset();
    }
    void reset()
    {
        modPhase = 0.f;
        wetDc[0].x1 = wetDc[0].y1 = wetDc[1].x1 = wetDc[1].y1 = 0.f;
        for (auto& l : lines) l.reset();
        for (auto& c : diff) for (auto& d : c) d.reset();
        std::memset(damp, 0, sizeof(damp));
        size.snap(-1);
    }
    void process(const Buf& in, Buf& out, int n, float sizeN, float mixN, float mod)
    {
        if (size.value < 0) { size.snap(sizeN); mix.snap(mixN); }
        for (int i = 0; i < n; ++i)
        {
            const float s = size.next(sizeN);
            const float m = std::clamp(mix.next(mixN) + mod, 0.f, 1.f);
            const float scale = 0.35f + 1.25f * s;
            const float rt60 = 0.3f * std::pow(20.f, s);    // 0.3 .. 6 s
            const float dampCoef = 1.f - std::exp(-2.f * kPi * (9000.f - 6000.f * s) / fs);
            // input diffusion: four allpasses per side
            float x[2];
            for (int c = 0; c < 2; ++c)
            {
                float v = in[c][i];
                for (int k = 0; k < 4; ++k)
                {
                    const int d = int(kDiffMs[k] * 0.001f * fs * (c ? 1.07f : 1.f));
                    const float z = diff[c][k].tap(d);
                    const float w = v + 0.6f * z;
                    diff[c][k].push(w);
                    v = z - 0.6f * w;
                }
                x[c] = v;
            }
            // read the lines
            float y[8];
            for (int k = 0; k < 8; ++k)
            {
                const float base = kBaseMs[k] * 0.001f * fs * scale;
                // slow, different wobble on every line smears the tank's resonances (no ringing tones, no runaway loops)
                const float len = base + modDepth * (1.f + std::sin(modPhase * kModRate[k] + float(k) * 0.785f));
                const float g = std::pow(10.f, -3.f * base / (rt60 * fs));
                float v = lines[k].read(len) * g;
                damp[k] += dampCoef * (v - damp[k]);
                y[k] = damp[k];
            }
            modPhase += modStep;
            if (modPhase > 2000.f * kPi) modPhase -= 2000.f * kPi;
            const float wetL = wetDc[0].process(0.35f * (y[0] + y[2] + y[4] + y[6]));
            const float wetR = wetDc[1].process(0.35f * (y[1] + y[3] + y[5] + y[7]));
            hadamard8(y);
            // input level that keeps the tail's energy about the same at every size
            const float gAvg = std::pow(10.f, -3.f * 0.052f * scale / rt60);
            const float inGain = 1.1f * std::sqrt(1.f - gAvg * gAvg);
            for (int k = 0; k < 8; ++k)
                lines[k].push(y[k] + (k & 1 ? x[1] : x[0]) * inGain + 1e-20f);
            const float dryG = std::cos(m * 0.5f * kPi), wetG = std::sin(m * 0.5f * kPi);
            // a pure tone landing on one of the tank's modes rings far louder than broadband sound: keep it bounded
            out[0][i] = in[0][i] * dryG + 1.2f * std::tanh(wetL * (1.f / 1.2f)) * wetG;
            out[1][i] = in[1][i] * dryG + 1.2f * std::tanh(wetR * (1.f / 1.2f)) * wetG;
        }
    }
private:
    static void hadamard8(float* v)
    {
        for (int h = 1; h < 8; h <<= 1)
            for (int i = 0; i < 8; i += h * 2)
                for (int j = i; j < i + h; ++j)
                {
                    const float a = v[j], b = v[j + h];
                    v[j] = a + b; v[j + h] = a - b;
                }
        for (int i = 0; i < 8; ++i) v[i] *= 0.35355339f;
    }
    static constexpr float kBaseMs[8] = {31.3f, 37.9f, 41.7f, 47.3f, 53.9f, 61.1f, 67.3f, 73.7f};
    static constexpr float kDiffMs[4] = {1.3f, 2.9f, 4.7f, 7.1f};
    static constexpr float kModRate[8] = {1.0f, 1.13f, 0.87f, 1.29f, 0.71f, 1.41f, 0.93f, 1.07f};
    float modPhase = 0.f, modStep = 0.f, modDepth = 12.f;
    DcBlocker wetDc[2];
    float fs = 48000.f, damp[8] {};
    DelayLine lines[8], diff[2][4];
    Smoother size, mix;
};

// ---------------------------------------------------------------- the patch
// What the audio thread needs to know about the cables: which jacks are plugged and which jacks are wired together
// (through cables and the mult rows). Built off the audio thread.
struct Routing
{
    bool plugged[kNumJacks] {};
    int net[kNumJacks] {};                    // net index of every jack (each unplugged jack is alone in its own net)
    int numNets = 0;
    // module OUT jacks feeding each net
    int sourceCount[kNumJacks] {};
    int sources[kNumJacks][kNumModules] {};
    bool rowLive[kNumRows] {};                // the mult row has at least one cable in it

    void build(const Cable* cables, int count)
    {
        int parent[kNumJacks];
        for (int i = 0; i < kNumJacks; ++i) { parent[i] = i; plugged[i] = false; }
        auto find = [&](int i) { while (parent[i] != i) i = parent[i] = parent[parent[i]]; return i; };
        auto unite = [&](int a, int b) { a = find(a); b = find(b); if (a != b) parent[b] = a; };
        for (int m = 0; m < kNumModules; ++m)
            for (int r = 0; r < 3; ++r)
            {
                unite(multJack(m, r, 0), multJack(m, r, 1));
                unite(multJack(m, r, 0), multJack(m, r, 2));
            }
        for (int c = 0; c < count; ++c)
        {
            if (cables[c].a >= kNumJacks || cables[c].b >= kNumJacks || cables[c].a == cables[c].b)
                continue;
            plugged[cables[c].a] = plugged[cables[c].b] = true;
            unite(cables[c].a, cables[c].b);
        }
        int remap[kNumJacks];
        for (int i = 0; i < kNumJacks; ++i) remap[i] = -1;
        numNets = 0;
        for (int i = 0; i < kNumJacks; ++i)
        {
            const int root = find(i);
            if (remap[root] < 0) remap[root] = numNets++;
            net[i] = remap[root];
        }
        for (int n = 0; n < kNumJacks; ++n) sourceCount[n] = 0;
        for (int m = 0; m < kNumModules; ++m)
        {
            const int out = jackId(m, kOut);
            if (plugged[out])
            {
                const int n = net[out];
                sources[n][sourceCount[n]++] = m;
            }
        }
        for (int r = 0; r < kNumRows; ++r) rowLive[r] = false;
        for (int j = 0; j < kNumJacks; ++j)
            if (isMult(j) && plugged[j]) rowLive[multRow(j)] = true;
    }
};

// Hands a new Routing from the controller's thread to the audio thread without locks: three slots, the writer
// never touches the slot the audio thread holds or the latest one it has not picked up yet.
class PatchExchange
{
public:
    PatchExchange() { slots[0].build(nullptr, 0); }
    void publish(const Cable* cables, int count)
    {
        const int held = inUse.load(std::memory_order_acquire), last = latest.load(std::memory_order_acquire);
        int w = 0;
        while (w == held || w == last) ++w;
        slots[w].build(cables, count);
        latest.store(w, std::memory_order_release);
    }
    const Routing& acquire()     // audio thread, once per block
    {
        const int l = latest.load(std::memory_order_acquire);
        inUse.store(l, std::memory_order_release);
        return slots[l];
    }
private:
    Routing slots[3];
    std::atomic<int> latest { 0 }, inUse { 0 };
};

struct Settings
{
    float knob[kNumKnobParams] {};
    bool normalled = true, breakNormals = false, bypass = false;
    float masterGain = 1.f;
};

// Levels for the LEDs and the meter, read by the processor after each block (peak, linear).
struct Levels
{
    float jack[kNumModules][3] {};   // IN, OUT, MOD
    float row[kNumRows] {};
    float outL = 0, outR = 0, in = 0;
    bool clip = false;
};

class Engine
{
public:
    void prepare(double sampleRate)
    {
        fs = float(sampleRate);
        filter.prepare(fs); sat.prepare(fs); delay.prepare(fs); pitch.prepare(fs); gate.prepare(fs); reverb.prepare(fs);
        for (auto& e : modEnv) e.prepare(fs, 4.f, 90.f);
        fbRelease = 1.f - std::exp(-float(kBlock) / (0.4f * fs));
        for (auto& m : fbDc) for (auto& d : m) d.prepare(fs);
        gainS.setTime(30, fs);
        bypassMix.setTime(12, fs);
        reset();
    }
    void reset()
    {
        filter.reset(); sat.reset(); delay.reset(); pitch.reset(); gate.reset(); reverb.reset();
        std::memset(outBuf, 0, sizeof(outBuf));
        std::memset(prevOut, 0, sizeof(prevOut));
        for (auto& e : modEnv) e.env = 0.f;
        for (int m = 0; m < kNumModules; ++m) { fbEnv[m] = 0.f; fbGain[m] = kLoopGain; }
        for (auto& m : fbDc) for (auto& d : m) { d.x1 = d.y1 = 0.f; }
        gainS.snap(-1);
        bypassMix.snap(-1);
    }

    // in/out may be the same buffers; channels is 1 or 2
    void process(const Routing& rt, float** in, float** out, int channels, int samples, const Settings& s, Levels& lv)
    {
        if (gainS.value < 0) { gainS.snap(s.masterGain); bypassMix.snap(s.bypass ? 1.f : 0.f); }
        for (int start = 0; start < samples; start += kBlock)
        {
            const int n = std::min(kBlock, samples - start);
            Buf host;
            for (int i = 0; i < n; ++i)
            {
                host[0][i] = in[0][start + i];
                host[1][i] = in[channels > 1 ? 1 : 0][start + i];
                lv.in = std::max(lv.in, std::max(std::fabs(host[0][i]), std::fabs(host[1][i])));
            }
            runModules(rt, host, n, s, lv);
            for (int i = 0; i < n; ++i)
            {
                const float g = gainS.next(s.masterGain);
                const float b = bypassMix.next(s.bypass ? 1.f : 0.f);
                for (int ch = 0; ch < channels; ++ch)
                {
                    const float wet = outBuf[kReverb][ch][i] * g;
                    out[ch][start + i] = wet + b * (host[ch][i] - wet);
                }
                const float l = std::fabs(out[0][start + i]), r = std::fabs(out[channels > 1 ? 1 : 0][start + i]);
                lv.outL = std::max(lv.outL, l);
                lv.outR = std::max(lv.outR, r);
                if (l > 1.f || r > 1.f) lv.clip = true;
            }
        }
    }

private:
    // signal arriving at a net: the sum of the module outputs plugged into it (later modules from the last sub-block)
    void netSignal(const Routing& rt, int net, int reader, int n, Buf& dst) const
    {
        std::memset(dst, 0, sizeof(Buf));
        for (int k = 0; k < rt.sourceCount[net]; ++k)
        {
            const int m = rt.sources[net][k];
            if (m < reader)
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < n; ++i) dst[ch][i] += outBuf[m][ch][i];
            }
            else    // a cable back to an earlier module (or itself): a feedback loop, kept below unity and bounded
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < n; ++i) dst[ch][i] += fbGain[m] * std::tanh(fbBuf[m][ch][i]);
            }
        }
        if (rt.sourceCount[net] > 1)
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i) dst[ch][i] = softLimit(dst[ch][i]);
    }

    static float peak(const Buf& b, int n)
    {
        float p = 0.f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i) p = std::max(p, std::fabs(b[ch][i]));
        return p;
    }

    void runModules(const Routing& rt, const Buf& host, int n, const Settings& s, Levels& lv)
    {
        // feedback limiter: each module's level as it feeds a loop (fast up, ~0.4 s down)
        for (int m = 0; m < kNumModules; ++m)
        {
            const float p = peak(prevOut[m], n);
            fbEnv[m] = p > fbEnv[m] ? p : fbEnv[m] + fbRelease * (p - fbEnv[m]);
            fbGain[m] = kLoopGain * std::min(1.f, kLoopCeiling / std::max(fbEnv[m], 1e-6f));
            // no DC goes round a loop: it would latch the loop onto a constant offset
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i) fbBuf[m][ch][i] = fbDc[m][ch].process(prevOut[m][ch][i]);
        }
        for (int m = 0; m < kNumModules; ++m)
        {
            Buf input;
            const int inJack = jackId(m, kIn);
            if (rt.plugged[inJack])
                netSignal(rt, rt.net[inJack], m, n, input);
            else if (m == 0)
                std::memcpy(input, host, sizeof(Buf));
            else if (s.normalled && !(s.breakNormals && rt.plugged[jackId(m - 1, kOut)]))
                std::memcpy(input, outBuf[m - 1], sizeof(Buf));
            else
                std::memset(input, 0, sizeof(Buf));

            float mod = 0.f;
            float key[kBlock];
            const bool modPatched = rt.plugged[jackId(m, kMod)];
            if (modPatched)
            {
                Buf ms;
                netSignal(rt, rt.net[jackId(m, kMod)], m, n, ms);
                for (int i = 0; i < n; ++i)
                {
                    key[i] = 0.5f * (ms[0][i] + ms[1][i]);
                    modEnv[m].process(key[i]);
                }
                mod = std::min(1.f, 2.f * modEnv[m].env);
                lv.jack[m][kMod] = std::max(lv.jack[m][kMod], peak(ms, n));
            }
            else
                modEnv[m].env = 0.f;

            const float* k = s.knob + 2 * m;
            Buf& out = outBuf[m];
            switch (m)
            {
                case kFilter: filter.process(input, out, n, k[0], k[1], mod); break;
                case kSaturator: sat.process(input, out, n, k[0], k[1], mod); break;
                case kDelay: delay.process(input, out, n, k[0], k[1], mod); break;
                case kPitch: pitch.process(input, out, n, k[0], k[1], mod); break;
                case kGate: gate.process(input, out, n, k[0], k[1], modPatched ? key : nullptr); break;
                case kReverb: reverb.process(input, out, n, k[0], k[1], mod); break;
            }
            lv.jack[m][kIn] = std::max(lv.jack[m][kIn], peak(input, n));
            lv.jack[m][kOut] = std::max(lv.jack[m][kOut], peak(out, n));
        }
        // mult rows show what flows through them
        for (int r = 0; r < kNumRows; ++r)
        {
            if (!rt.rowLive[r])
                continue;
            const int net = rt.net[multJack(r / 3, r % 3, 0)];
            float p = 0.f;
            for (int k = 0; k < rt.sourceCount[net]; ++k)
                p += peak(outBuf[rt.sources[net][k]], n);
            lv.row[r] = std::max(lv.row[r], p);
        }
        std::memcpy(prevOut, outBuf, sizeof(outBuf));
    }

    float fs = 48000.f;
    FilterModule filter;
    SaturatorModule sat;
    DelayModule delay;
    PitchModule pitch;
    GateModule gate;
    ReverbModule reverb;
    EnvFollower modEnv[kNumModules];
    float fbEnv[kNumModules] {}, fbGain[kNumModules] {}, fbRelease = 0.01f;
    Buf fbBuf[kNumModules] {};
    DcBlocker fbDc[kNumModules][2];
    Buf outBuf[kNumModules] {}, prevOut[kNumModules] {};
    Smoother gainS, bypassMix;
};

} // namespace pbr
