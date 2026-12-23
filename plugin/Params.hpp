#pragma once
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include "ResonanceCore.hpp"

namespace mr {

enum Kind { kLin10, kBool, kChoice, kTilt, kPct, kFocus, kFreq, kBandDepth, kQ, kMaxCut, kTrim };

enum ParamID {
    pDepth = 0, pLowLatency, pMode, pQuality, pLinearPhase, pDetail, pAttack, pRelease,
    pDetailTiltLow, pDetailTiltHigh, pAttackTiltLow, pAttackTiltHigh, pReleaseTiltLow, pReleaseTiltHigh,
    pSidechain, pSidechainListen, pStereoMode, pStereoLink, pStereoFocus,
    pBand0 = 19, // 8 bands x 8: used, enabled, frequency, depth, q, slope, focus, shape
    pMaxCut = pBand0 + 64, pWetTrim, pMix, pOutTrim, pDelta, pBypass,
    kNumParams
};
enum BandField { bUsed = 0, bEnabled, bFreq, bDepth, bQ, bSlope, bFocus, bShape, kBandFields };

static const char* const kModeNames[] = {"soft", "hard"};
static const char* const kQualityNames[] = {"normal", "high", "ultra"};
static const char* const kStereoNames[] = {"L/R", "M/S"};
static const char* const kShapeNames[] = {"Low cut", "Low shelf", "Bell", "Bandpass", "Band reject", "Tilt", "High shelf", "High cut"};

inline Kind kindOf(int id) {
    if (id >= pBand0 && id < pBand0 + 64) {
        static const Kind k[kBandFields] = {kBool, kBool, kFreq, kBandDepth, kQ, kLin10, kFocus, kChoice};
        return k[(id - pBand0) % kBandFields];
    }
    switch (id) {
        case pDepth: case pDetail: case pAttack: case pRelease: return kLin10;
        case pLowLatency: case pLinearPhase: case pSidechain: case pSidechainListen: case pDelta: case pBypass: return kBool;
        case pMode: case pQuality: case pStereoMode: return kChoice;
        case pDetailTiltLow: case pDetailTiltHigh: case pAttackTiltLow: case pAttackTiltHigh: case pReleaseTiltLow: case pReleaseTiltHigh: return kTilt;
        case pStereoLink: case pMix: return kPct;
        case pStereoFocus: return kFocus;
        case pMaxCut: return kMaxCut;
        default: return kTrim;
    }
}
inline int choiceCount(int id) { return id == pMode ? 2 : id == pQuality ? 3 : id == pStereoMode ? 2 : 8; }
inline const char* const* choiceNames(int id) { return id == pMode ? kModeNames : id == pQuality ? kQualityNames : id == pStereoMode ? kStereoNames : kShapeNames; }

inline std::string paramName(int id) {
    if (id >= pBand0 && id < pBand0 + 64) {
        static const char* const f[kBandFields] = {"used", "enabled", "frequency", "depth", "q", "slope", "focus", "shape"};
        char b[48]; std::snprintf(b, sizeof b, "Band %d %s", (id - pBand0) / kBandFields + 1, f[(id - pBand0) % kBandFields]); return b;
    }
    static const char* const n[] = {"Depth", "Low latency", "Mode", "Quality", "Linear phase", "Detail", "Attack", "Release", "Detail tilt low", "Detail tilt high",
        "Attack tilt low", "Attack tilt high", "Release tilt low", "Release tilt high", "Sidechain", "Sidechain listen", "Stereo mode", "Stereo link", "Stereo focus"};
    if (id < pBand0) return n[id];
    static const char* const m[] = {"Max cut", "Wet trim", "Mix", "Out trim", "Delta", "Bypass"};
    return m[id - pMaxCut];
}

inline double freqFromNorm(double x) {   // table of the measured positions, interpolated in log frequency
    x = std::fmin(std::fmax(x, 0.0), 1.0); double p = x * (gen::FREQ_N - 1); int i = (int)p; if (i >= gen::FREQ_N - 1) return gen::FREQ_TAB[gen::FREQ_N - 1];
    double t = p - i; return std::exp(std::log(gen::FREQ_TAB[i]) * (1 - t) + std::log(gen::FREQ_TAB[i + 1]) * t);
}
inline double normFromFreq(double f) {
    if (f <= gen::FREQ_TAB[0]) return 0.0;
    for (int i = 0; i < gen::FREQ_N - 1; ++i)
        if (f <= gen::FREQ_TAB[i + 1]) { double t = (std::log(f) - std::log(gen::FREQ_TAB[i])) / (std::log(gen::FREQ_TAB[i + 1]) - std::log(gen::FREQ_TAB[i])); return (i + t) / (gen::FREQ_N - 1); }
    return 1.0;
}

inline double valueOf(int id, double x) {
    x = std::fmin(std::fmax(x, 0.0), 1.0);
    switch (kindOf(id)) {
        case kLin10: return 10.0 * x;
        case kBool: return x >= 0.5 ? 1.0 : 0.0;
        case kChoice: return std::floor(x * (choiceCount(id) - 1) + 0.5);
        case kTilt: return 0.1 * std::pow(100.0, x);
        case kPct: return 100.0 * x;
        case kFocus: return (std::floor(x * 196.0 + 0.5) - 98.0) / 98.0;
        case kFreq: return freqFromNorm(x);
        case kBandDepth: return -10.0 + 20.0 * x;
        case kQ: return 0.1 * std::pow(100.0, std::pow(x, 1.24));
        case kMaxCut: { double i = std::floor(x * 241.0 + 0.5); return i >= 241.0 ? -1.0 : 0.1 * i; }
        case kTrim: return -18.0 + 36.0 * x;
    }
    return x;
}
inline double normOf(int id, double v) {
    switch (kindOf(id)) {
        case kLin10: return v / 10.0;
        case kBool: return v >= 0.5 ? 1.0 : 0.0;
        case kChoice: return v / (choiceCount(id) - 1);
        case kTilt: return std::log(std::fmax(v, 0.1) / 0.1) / std::log(100.0);
        case kPct: return v / 100.0;
        case kFocus: return (v * 98.0 + 98.0) / 196.0;
        case kFreq: return normFromFreq(v);
        case kBandDepth: return (v + 10.0) / 20.0;
        case kQ: return std::pow(std::log(std::fmax(v, 0.1) / 0.1) / std::log(100.0), 1.0 / 1.24);
        case kMaxCut: return v < 0 ? 1.0 : v * 10.0 / 241.0;
        case kTrim: return (v + 18.0) / 36.0;
    }
    return v;
}

inline std::string textOf(int id, double x) {
    char b[48]; double v = valueOf(id, x);
    switch (kindOf(id)) {
        case kLin10: case kBandDepth: std::snprintf(b, sizeof b, "%.1f", v); break;
        case kBool: return v >= 0.5 ? "on" : "off";
        case kChoice: return choiceNames(id)[(int)v];
        case kTilt: std::snprintf(b, sizeof b, v < 0.995 ? "%.2fx" : "%.1fx", v); break;
        case kPct: std::snprintf(b, sizeof b, "%.0f %%", v); break;
        case kFocus: { int i = (int)std::floor(x * 196.0 + 0.5); if (i == 98) return "even"; if (i < 98) std::snprintf(b, sizeof b, "100 / %d", i); else std::snprintf(b, sizeof b, "%d / 100", 196 - i); break; }
        case kFreq: if (v < 999.5) std::snprintf(b, sizeof b, "%.0f Hz", v); else if (v < 9995.0) std::snprintf(b, sizeof b, "%.1f kHz", v / 1000.0); else std::snprintf(b, sizeof b, "%.0f kHz", v / 1000.0); break;
        case kQ: std::snprintf(b, sizeof b, "%.1f", v); break;
        case kMaxCut: if (v < 0) return "off"; std::snprintf(b, sizeof b, "%.1f dB", v); break;
        case kTrim: std::snprintf(b, sizeof b, "%.1f dB", v); break;
    }
    return b;
}

inline double defaultNorm(int id) {
    if (id >= pBand0 && id < pBand0 + 64) {
        int band = (id - pBand0) / kBandFields, f = (id - pBand0) % kBandFields;
        static const double fr[3] = {100.0, 4000.0, 16000.0}; static const int sh[3] = {LowCut, Bell, HighCut};
        switch (f) {
            case bUsed: case bEnabled: return band < 3 ? 1.0 : 0.0;
            case bFreq: return normFromFreq(band < 3 ? fr[band] : 1000.0);
            case bDepth: return band == 1 ? 0.625 : 0.5;
            case bQ: return normOf(id, 0.7);
            case bSlope: return 0.5;
            case bFocus: return 0.5;
            case bShape: return (band < 3 ? sh[band] : (int)Bell) / 7.0;
        }
    }
    switch (id) {
        case pDepth: case pDetail: case pAttack: return 0.5;
        case pRelease: return 0.3;
        case pDetailTiltLow: case pDetailTiltHigh: case pAttackTiltLow: case pAttackTiltHigh: case pReleaseTiltLow: case pReleaseTiltHigh: return 0.5;
        case pStereoLink: case pMix: case pMaxCut: return 1.0;
        case pStereoFocus: case pWetTrim: case pOutTrim: return 0.5;
        default: return 0.0;
    }
}

struct PresetItem { int id; double value; };
struct Preset { const char* name; int n; PresetItem items[6]; };
static const Preset kPresets[] = {
    {"Default", 0, {}},
    {"Gentle", 3, {{pDepth, 3.0}, {pDetail, 4.0}, {pRelease, 4.0}}},
    {"Deep clean", 4, {{pDepth, 7.5}, {pDetail, 6.0}, {pMaxCut, 9.0}, {pRelease, 2.0}}},
    {"Fine detail", 3, {{pDepth, 4.5}, {pDetail, 8.5}, {pMaxCut, 6.0}}},
    {"Slow and wide", 4, {{pDepth, 4.0}, {pDetail, 2.0}, {pAttack, 7.5}, {pRelease, 6.0}}},
    {"Hard tame", 3, {{pMode, 1.0}, {pDepth, 5.5}, {pAttack, 3.0}}},
    {"Parallel 50", 2, {{pDepth, 7.0}, {pMix, 50.0}}},
};
constexpr int kNumPresets = (int)(sizeof(kPresets) / sizeof(kPresets[0]));
inline double presetNorm(int preset, int id) {
    const Preset& P = kPresets[preset];
    for (int i = 0; i < P.n; ++i) if (P.items[i].id == id) return std::fmin(std::fmax(normOf(id, P.items[i].value), 0.0), 1.0);
    return defaultNorm(id);
}

template <typename Get> inline void makeSettings(Settings& s, Get get) {
    std::memset((void*)&s, 0, sizeof(Settings));
    auto v = [&](int id) { return valueOf(id, (double)get(id)); };
    s.depth = (float)v(pDepth); s.detail = (float)v(pDetail); s.attack = (float)v(pAttack); s.release = (float)v(pRelease);
    s.mode = (int)v(pMode); s.quality = (int)v(pQuality); s.linearPhase = v(pLinearPhase) > 0.5; s.lowLatency = v(pLowLatency) > 0.5;
    s.detailTiltLow = (float)v(pDetailTiltLow); s.detailTiltHigh = (float)v(pDetailTiltHigh); s.attackTiltLow = (float)v(pAttackTiltLow);
    s.attackTiltHigh = (float)v(pAttackTiltHigh); s.releaseTiltLow = (float)v(pReleaseTiltLow); s.releaseTiltHigh = (float)v(pReleaseTiltHigh);
    s.stereoMode = (int)v(pStereoMode); s.link = (float)(v(pStereoLink) / 100.0); s.focus = (float)v(pStereoFocus);
    s.maxCut = (float)v(pMaxCut); s.wetTrimDb = (float)v(pWetTrim); s.mix = (float)(v(pMix) / 100.0); s.outTrimDb = (float)v(pOutTrim);
    s.delta = v(pDelta) > 0.5; s.bypass = v(pBypass) > 0.5; s.sidechain = v(pSidechain) > 0.5;
    for (int b = 0; b < kBands; ++b) {
        int o = pBand0 + b * kBandFields; Band& B = s.bands[b];
        B.used = v(o + bUsed) > 0.5; B.enabled = v(o + bEnabled) > 0.5; B.freq = (float)v(o + bFreq); B.depth = (float)v(o + bDepth);
        B.q = (float)v(o + bQ); B.slope = (float)v(o + bSlope); B.focus = (float)v(o + bFocus); B.shape = (int)v(o + bShape);
    }
}

} // namespace mr
