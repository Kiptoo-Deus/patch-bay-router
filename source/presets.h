#pragma once

// Factory presets: knob settings, the two normalling switches and the cables.

#include "ids.h"
#include <string>
#include <vector>

namespace pbr {

struct Patch
{
    std::string name, desc;
    double knob[kNumKnobParams] {};
    bool normalled = true, breakNormals = false;
    std::vector<Cable> cables;
};

namespace detail {
inline uint8_t J(int m, int slot) { return uint8_t(jackId(m, slot)); }
inline uint8_t M(int m, int row, int col) { return uint8_t(multJack(m, row, col)); }
inline Cable C(uint8_t a, uint8_t b, int colour) { return {a, b, uint8_t(colour)}; }
} // namespace detail

inline const std::vector<Patch>& factoryPresets()
{
    using namespace detail;
    static const std::vector<Patch> presets = [] {
        std::vector<Patch> p;
        // 0: the patch on the product renders
        p.push_back({"Studio Patch", "The patch in the product photos: shimmer up front, the dirty delay and the reverb tail "
                                     "driving the gate, the gate envelope sweeping the filter.",
                     {kDefaults[0], kDefaults[1], kDefaults[2], kDefaults[3], kDefaults[4], kDefaults[5],
                      kDefaults[6], kDefaults[7], kDefaults[8], kDefaults[9], kDefaults[10], kDefaults[11]},
                     true, false,
                     {C(J(kFilter, kOut), M(kFilter, 0, 0), kRed), C(M(kFilter, 0, 1), J(kSaturator, kIn), kYellow),
                      C(M(kFilter, 0, 2), J(kPitch, kIn), kWhite), C(J(kSaturator, kOut), J(kDelay, kIn), kOrange),
                      C(J(kDelay, kOut), M(kDelay, 0, 2), kOrange), C(M(kDelay, 0, 1), M(kSaturator, 1, 0), kYellow),
                      C(J(kPitch, kOut), J(kReverb, kIn), kBlue), C(J(kReverb, kOut), M(kReverb, 0, 2), kGreen),
                      C(M(kReverb, 0, 1), M(kSaturator, 1, 1), kGreen), C(M(kSaturator, 1, 2), J(kGate, kIn), kWhite),
                      C(J(kGate, kOut), M(kGate, 0, 2), kOrange), C(M(kGate, 0, 1), J(kFilter, kMod), kOrange),
                      C(M(kReverb, 0, 0), J(kDelay, kMod), kRed), C(M(kGate, 1, 0), M(kPitch, 2, 0), kBlue)}});
        // 1: nothing patched: the normalled chain
        p.push_back({"Normalled Chain", "No cables: In > Filter > Saturator > Delay > Pitch > Gate > Reverb > Out.",
                     {0.85, 0.15, 0.30, 0.55, 0.66, 0.30, 0.79, 0.20, 0.0, 0.40, 0.50, 0.25}, true, false, {}});
        // 2: everything neutral
        p.push_back({"Init", "Every module neutral and nothing patched: a clean slate.",
                     {1.0, 0.0, 0.0, 0.5, 0.5, 0.0, 0.5, 0.0, 0.0, 0.40, 0.5, 0.0}, true, false, {}});
        // 3: shimmer with the reverb fed back into the pitch shifter
        p.push_back({"Shimmer Cathedral", "Reverb fed back through the octave shifter: every repeat climbs an octave.",
                     {1.0, 0.0, 0.10, 0.6, 0.5, 0.0, 1.0, 0.45, 0.0, 0.40, 0.85, 0.55}, true, false,
                     {C(J(kFilter, kOut), M(kFilter, 0, 0), kWhite), C(M(kFilter, 0, 1), J(kPitch, kIn), kWhite),
                      C(J(kPitch, kOut), J(kReverb, kIn), kBlue), C(J(kReverb, kOut), M(kReverb, 0, 0), kGreen),
                      C(M(kReverb, 0, 1), M(kFilter, 0, 2), kGreen)}});
        // 4: dub echoes that push the saturator
        p.push_back({"Dirty Dub Delay", "The echoes drive the saturator harder and sweep the filter.",
                     {0.78, 0.45, 0.45, 0.35, 0.80, 0.62, 0.5, 0.0, 0.0, 0.40, 0.45, 0.18}, true, false,
                     {C(J(kDelay, kOut), M(kDelay, 0, 0), kOrange), C(M(kDelay, 0, 1), J(kSaturator, kMod), kYellow),
                      C(M(kDelay, 0, 2), J(kFilter, kMod), kRed)}});
        // 5: the input keys the gate
        p.push_back({"Transient Gate", "The dry input keys the gate, so the delay and reverb only speak on the hits.",
                     {1.0, 0.0, 0.25, 0.6, 0.70, 0.40, 0.79, 0.25, 0.55, 0.20, 0.60, 0.35}, true, false,
                     {C(J(kFilter, kOut), M(kFilter, 0, 0), kWhite), C(M(kFilter, 0, 1), J(kGate, kMod), kWhite)}});
        // 6: octave down before the fuzz
        p.push_back({"Octave Fuzz", "Pitch an octave down into a hard-driven saturator, then a short slap.",
                     {0.80, 0.20, 0.85, 0.40, 0.45, 0.15, 0.0, 0.55, 0.0, 0.40, 0.30, 0.12}, true, false,
                     {C(J(kFilter, kOut), J(kPitch, kIn), kBlue), C(J(kPitch, kOut), J(kSaturator, kIn), kYellow),
                      C(J(kDelay, kOut), J(kGate, kIn), kOrange)}});
        // 7: a loop through delay, pitch, gate and reverb
        p.push_back({"Feedback Machine", "Delay, pitch, gate and reverb in a loop, fed by the saturator. Ride the gain.",
                     {0.70, 0.35, 0.40, 0.45, 0.72, 0.25, 0.71, 0.40, 0.0, 0.40, 0.55, 0.40}, true, false,
                     {C(J(kReverb, kOut), M(kReverb, 0, 0), kGreen), C(M(kReverb, 0, 1), J(kDelay, kIn), kGreen),
                      C(J(kSaturator, kOut), M(kReverb, 0, 2), kRed)}});
        return p;
    }();
    return presets;
}

} // namespace pbr
