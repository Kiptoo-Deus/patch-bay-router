#pragma once

// Patch Bay Router: six effect modules in a rack, wired with patch cables.
// Shared by the audio side, the controller and the editor: parameter IDs, jack numbering, value conversions.

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/vsttypes.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace pbr {

static const Steinberg::FUID kProcessorUID(0xB74FA2B7, 0xA80143D2, 0x9F0E3BD0, 0x9629664B);
static const Steinberg::FUID kControllerUID(0x89A80A1B, 0x462448D5, 0x8D339586, 0x8E69D923);

// Message from the controller to the processor with the cables now plugged in (attribute "cables": binary,
// 3 bytes per cable: jack a, jack b, colour).
constexpr const char* kMsgPatch = "PbrPatch";

// ---------------------------------------------------------------- modules and jacks
enum Module { kFilter = 0, kSaturator, kDelay, kPitch, kGate, kReverb, kNumModules };
constexpr const char* kModuleNames[kNumModules] = {"Filter", "Saturator", "Delay", "Pitch", "Gate", "Reverb"};

// Every module has 12 jacks: IN, OUT, MOD and a 3 x 3 grid of passive mults (each row of three is wired together).
enum Slot { kIn = 0, kOut = 1, kMod = 2, kMult0 = 3, kSlotsPerModule = 12 };
constexpr int kNumJacks = kNumModules * kSlotsPerModule;    // 72
constexpr int kNumRows = kNumModules * 3;                   // 18 mult rows
constexpr int kMaxCables = kNumJacks / 2;                   // every jack takes one plug

inline int jackId(int module, int slot) { return module * kSlotsPerModule + slot; }
inline int jackModule(int jack) { return jack / kSlotsPerModule; }
inline int jackSlot(int jack) { return jack % kSlotsPerModule; }
inline int multJack(int module, int row, int col) { return jackId(module, kMult0 + row * 3 + col); }
inline bool isMult(int jack) { return jackSlot(jack) >= kMult0; }
inline int multRow(int jack) { return jackModule(jack) * 3 + (jackSlot(jack) - kMult0) / 3; }   // 0..17

enum CableColour { kRed = 0, kYellow, kWhite, kOrange, kBlue, kGreen, kNumColours };
constexpr const char* kColourNames[kNumColours] = {"red", "yellow", "white", "orange", "blue", "green"};

struct Cable
{
    uint8_t a = 0, b = 0, colour = 0;
};

// ---------------------------------------------------------------- parameters
// Two knobs per module (module m: 2m and 2m + 1), then the rack controls. Everything before kNumStored is saved.
// The rest are read-only meters the audio side reports to the window (LEDs, level meter).
enum ParamId : Steinberg::Vst::ParamID {
    kCutoff = 0, kResonance, kDrive, kTone, kTime, kFeedback, kShift, kPitchMix, kThreshold, kRelease, kSize, kReverbMix,
    kNormalled, kBreak, kMasterGain, kBypass,
    kNumStored,
    kMeterL = kNumStored, kMeterR, kClipLed, kSignalLed,
    kJackLed0,                                   // 18: module m, jack (IN, OUT, MOD) -> kJackLed0 + 3m + slot
    kRowLed0 = kJackLed0 + kNumModules * 3,      // 18: mult row 0..17
    kNumParams = kRowLed0 + kNumRows
};
constexpr int kNumKnobParams = kNormalled;

constexpr double kDefaults[kNumStored] = {
    0.62, 0.30,   // filter: cutoff ~1.4 kHz, resonance
    0.35, 0.50,   // saturator: drive, tone (flat)
    0.62, 0.35,   // delay: time ~110 ms, feedback
    1.0, 0.35,    // pitch: +12 semitones (shimmer), mix
    0.25, 0.40,   // gate: threshold -60 dB, release
    0.55, 0.30,   // reverb: size, mix
    1.0,          // normalled: on
    0.0,          // break: half-normalled
    0.75,         // master gain 0 dB
    0.0           // bypass off
};

// ---- normalized (0..1) -> real values
inline double cutoffHz(double n) { return 20.0 * std::pow(1000.0, n); }                // 20 Hz .. 20 kHz
inline double driveDb(double n) { return 36.0 * n; }
inline double delayMs(double n) { return 1.0 * std::pow(2000.0, n); }                   // 1 ms .. 2 s
inline double feedbackAmt(double n) { return 1.1 * n; }                                 // up to 110 %, soft-limited
inline double shiftSemis(double n) { return std::round((n - 0.5) * 48.0) / 2.0; }       // -12 .. +12 in half steps
inline double thresholdDb(double n) { return -80.0 + 80.0 * n; }
inline double releaseMs(double n) { return 5.0 * std::pow(400.0, n); }                  // 5 ms .. 2 s
inline double masterGain(double n) { return n <= 0.0 ? 0.0 : std::pow(n / 0.75, 4.8); } // 0 = off, 0.75 = 0 dB, 1 = +12 dB
inline double masterDb(double n) { return n <= 0.0 ? -144.0 : 20.0 * std::log10(masterGain(n)); }

inline void valueText(int id, double n, char* text, size_t size)
{
    switch (id)
    {
        case kCutoff:
            if (cutoffHz(n) < 1000.0) std::snprintf(text, size, "%.0f Hz", cutoffHz(n));
            else std::snprintf(text, size, "%.2f kHz", cutoffHz(n) / 1000.0);
            break;
        case kDrive: std::snprintf(text, size, "+%.1f dB", driveDb(n)); break;
        case kTone: std::snprintf(text, size, n < 0.48 ? "Dark %.0f%%" : (n > 0.52 ? "Bright %.0f%%" : "Flat"), std::abs(n - 0.5) * 200.0); break;
        case kTime:
            if (delayMs(n) < 1000.0) std::snprintf(text, size, "%.0f ms", delayMs(n));
            else std::snprintf(text, size, "%.2f s", delayMs(n) / 1000.0);
            break;
        case kFeedback: std::snprintf(text, size, "%.0f%%", feedbackAmt(n) * 100.0); break;
        case kShift: std::snprintf(text, size, "%+.1f st", shiftSemis(n)); break;
        case kThreshold: std::snprintf(text, size, "%.1f dB", thresholdDb(n)); break;
        case kRelease:
            if (releaseMs(n) < 1000.0) std::snprintf(text, size, "%.0f ms", releaseMs(n));
            else std::snprintf(text, size, "%.2f s", releaseMs(n) / 1000.0);
            break;
        case kMasterGain:
            if (n <= 0.0) std::snprintf(text, size, "-inf dB");
            else std::snprintf(text, size, "%+.1f dB", masterDb(n));
            break;
        default: std::snprintf(text, size, "%.0f%%", n * 100.0); break;
    }
}

} // namespace pbr
