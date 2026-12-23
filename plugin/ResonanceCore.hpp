#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <vector>
#include "Generated.hpp"

namespace mr {

constexpr int kMaxCh = 2;
constexpr int kBands = 8;
constexpr int kDisp = 256; // points of the display curves (log frequency 20 Hz .. 20 kHz)

enum Shape { LowCut = 0, LowShelf, Bell, Bandpass, BandReject, Tilt, HighShelf, HighCut };

struct Band {
    bool used = false, enabled = false;
    int shape = Bell;
    float freq = 1000.f, depth = 0.f, q = 0.7f, slope = 5.f, focus = 0.f;
};

struct Settings {
    float depth = 5, detail = 5, attack = 5, release = 3;
    int mode = 0;        // 0 soft, 1 hard
    int quality = 0;     // 0 normal, 1 high, 2 ultra
    bool linearPhase = false, lowLatency = false;
    float detailTiltLow = 1, detailTiltHigh = 1, attackTiltLow = 1, attackTiltHigh = 1, releaseTiltLow = 1, releaseTiltHigh = 1;
    int stereoMode = 0;  // 0 L/R, 1 M/S
    float link = 1.f;    // 0..1
    float focus = 0.f;   // -1 (first channel only) .. 0 even .. +1 (second channel only)
    float maxCut = -1.f; // dB, < 0 = off
    float wetTrimDb = 0, mix = 1, outTrimDb = 0;
    bool delta = false, bypass = false;
    bool sidechain = false;   // the detector listens to the key input (when one is connected) instead of the main
    Band bands[kBands];
    bool operator==(const Settings& o) const { return std::memcmp((const void*)this, (const void*)&o, sizeof(Settings)) == 0; }   // callers build it over zeroed bytes (makeSettings)
};

class FFT {
public:
    void init(int n) {
        N = n; rev.resize(n); tw.resize(n / 2);
        int bits = 0; while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i) { int r = 0; for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b); rev[i] = r; }
        for (int i = 0; i < n / 2; ++i) tw[i] = std::polar(1.0f, -2.0f * 3.14159265358979f * (float)i / (float)n);
    }
    void run(std::complex<float>* a, bool inverse) const {
        for (int i = 0; i < N; ++i) if (i < rev[i]) std::swap(a[i], a[rev[i]]);
        for (int len = 2; len <= N; len <<= 1) {
            int half = len >> 1, step = N / len;
            for (int i = 0; i < N; i += len)
                for (int j = 0; j < half; ++j) {
                    std::complex<float> w = tw[j * step]; if (inverse) w = std::conj(w);
                    std::complex<float> u = a[i + j], v = a[i + j + half] * w;
                    a[i + j] = u + v; a[i + j + half] = u - v;
                }
        }
    }
    int N = 0;
private:
    std::vector<int> rev; std::vector<std::complex<float>> tw;
};

class Smoother {
public:
    void init(const std::vector<double>& widthHz, double sr, int nbins) {
        nb = nbins; l0.resize(nb); h0.resize(nb); lf.resize(nb); hf.resize(nb); norm.resize(nb); C.resize(nb + 1); tmp.resize(nb);
        double df = sr / (2.0 * (nb - 1));
        for (int k = 0; k < nb; ++k) {
            if (gen::KERN == 0) {      // the box of v2 to v6: [k - h, k + h + 1), half a bin above the bin's centre
                double h = std::max(widthHz[k] / df / 2.0, 0.0);
                double lo = std::clamp((double)k - h, 0.0, (double)(nb - 1)), hi = std::clamp((double)k + h, 0.0, (double)(nb - 1));
                l0[k] = (int)std::floor(lo); h0[k] = (int)std::floor(hi) + 1; lf[k] = lo - l0[k]; hf[k] = hi - std::floor(hi);
                norm[k] = 1.0 / (hi - lo + 1.0);
                continue;
            }
            double h = std::max(widthHz[k] / df / 2.0, 0.5);      // centred on the bin: bin k covers [k, k + 1)
            double lo = std::clamp((double)k + 0.5 - h, 0.0, (double)nb), hi = std::clamp((double)k + 0.5 + h, 0.0, (double)nb);
            l0[k] = std::min((int)std::floor(lo), nb - 1); h0[k] = std::min((int)std::floor(hi), nb - 1); lf[k] = lo - l0[k]; hf[k] = hi - h0[k];
            norm[k] = 1.0 / (hi - lo);
        }
    }
    double count(int k) const { return 1.0 / norm[k]; }
    void run(const double* P, double* out, int passes = 1) {
        const double* src = P;
        for (int p = 0; p < passes; ++p) {
            C[0] = 0; for (int k = 0; k < nb; ++k) C[k + 1] = C[k] + src[k];
            for (int k = 0; k < nb; ++k) tmp[k] = ((C[h0[k]] + hf[k] * src[std::min(h0[k], nb - 1)]) - (C[l0[k]] + lf[k] * src[l0[k]])) * norm[k];
            std::memcpy(out, tmp.data(), sizeof(double) * (size_t)nb); src = out;
        }
    }
private:
    int nb = 0; std::vector<int> l0, h0; std::vector<double> lf, hf, norm, C, tmp;
};

inline double lerpTab(const double* x, const double* y, int n, double v) {
    if (v <= x[0]) return y[0];
    if (v >= x[n - 1]) return y[n - 1];
    int i = 1; while (x[i] < v) ++i;
    double t = (v - x[i - 1]) / (x[i] - x[i - 1]);
    return y[i - 1] + t * (y[i] - y[i - 1]);
}

struct Theta {
    double c, R0, R1, gam, bn0, qn, bw0, qw, bp0, qp, w_hi, w_fc, w_sl, w_fd, w_dr, t_att, t_rel, t_pow, t_powr, g_s0, g_sw, g_tilt, sa_c;
};

inline Theta thetaFor(const Settings& s) {
    Theta t;
    const double* base = gen::THETA_BASE;
    t.c = base[0]; t.R0 = base[1]; t.R1 = base[2]; t.gam = base[3]; t.bn0 = base[4]; t.qn = base[5]; t.bw0 = base[6]; t.qw = base[7];
    t.bp0 = base[8]; t.qp = base[9]; t.w_hi = base[10]; t.w_fc = base[11]; t.w_sl = base[12]; t.w_fd = base[13]; t.w_dr = base[14];
    t.t_att = base[15]; t.t_rel = base[16]; t.t_pow = base[17]; t.t_powr = gen::T_POWR;
    double d = std::clamp((double)s.detail, 0.0, 10.0);
    t.bn0 *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_BN, gen::DETAIL_N, d));
    t.qn *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_BN, gen::DETAIL_N, d));
    t.bw0 *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_BW, gen::DETAIL_N, d));
    t.qw *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_BW, gen::DETAIL_N, d));
    t.bp0 *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_BP, gen::DETAIL_N, d));
    t.qp *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_BP, gen::DETAIL_N, d));
    t.c *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_C, gen::DETAIL_N, d));
    t.w_hi *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_WHI, gen::DETAIL_N, d));
    t.w_fc *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_WFC, gen::DETAIL_N, d));
    t.w_sl *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_WSL, gen::DETAIL_N, d));
    t.w_fd *= std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_WFD, gen::DETAIL_N, d));
    t.w_dr = std::clamp(t.w_dr + lerpTab(gen::DETAIL_X, gen::DETAIL_WDR, gen::DETAIL_N, d), 0.05, 1.5);
    double dp = std::clamp((double)s.depth, 0.0, 10.0);
    t.c *= lerpTab(gen::DEPTH_X, gen::DEPTH_C, gen::DEPTH_N, dp);
    t.R0 += lerpTab(gen::DEPTH_X, gen::DEPTH_R0, gen::DEPTH_N, dp);
    t.R1 += lerpTab(gen::DEPTH_X, gen::DEPTH_R1, gen::DEPTH_N, dp);
    if (t.R1 < t.R0 + 1.0) t.R1 = t.R0 + 1.0;
    t.g_s0 = lerpTab(gen::DEPTH_X, gen::DEPTH_GS0, gen::DEPTH_N, dp) + lerpTab(gen::DETAIL_X, gen::DETAIL_GS0, gen::DETAIL_N, d);
    t.g_sw = lerpTab(gen::DEPTH_X, gen::DEPTH_GSW, gen::DEPTH_N, dp); t.g_tilt = lerpTab(gen::DEPTH_X, gen::DEPTH_GTILT, gen::DEPTH_N, dp);
    if (s.mode == 0) { t.bw0 *= std::exp(lerpTab(gen::DEPTH_X, gen::DEPTH_LN_BW0, gen::DEPTH_N, dp)); t.qw *= std::exp(lerpTab(gen::DEPTH_X, gen::DEPTH_LN_QW, gen::DEPTH_N, dp)); }   // the hard law's tonal measure keeps the reference band it was fitted with
    {
        const double w = (s.mode == 0) ? lerpTab(gen::DEPTH_X, gen::DEPTH_SA, gen::DEPTH_N, dp) * lerpTab(gen::DETAIL_X, gen::DETAIL_SA, gen::DETAIL_N, d) * lerpTab(gen::REL_X, gen::REL_SA, gen::REL_N, std::clamp((double)s.release, 0.0, 10.0)) : 0.0;
        t.sa_c = gen::SA_C * w; t.c *= std::exp(w * gen::SA_LNC); t.g_s0 += w * gen::SA_GS;
    }
    t.t_att *= std::exp(lerpTab(gen::ATT_X, gen::ATT_LN, gen::ATT_N, std::clamp((double)s.attack, 0.0, 10.0)));
    t.t_rel *= std::exp(lerpTab(gen::REL_X, gen::REL_LN, gen::REL_N, std::clamp((double)s.release, 0.0, 10.0)));
    return t;
}

inline void depthCurve(const Settings& s, double f, double& mult, double& preDb) {
    static const double X[5] = {-10, -5, 0, 5, 10}, Y[5] = {0.12, 0.49, 1.0, 1.54, 2.08};
    double units = 0.0, mask = 1.0;
    f = std::max(f, 1.0);
    for (int b = 0; b < kBands; ++b) {
        const Band& B = s.bands[b];
        if (!B.used || !B.enabled) continue;
        double r = f / std::max((double)B.freq, 1.0);
        double order = 0.5 * std::pow(2.0, 0.58 * (double)B.slope);
        double q = std::max((double)B.q, 0.05);
        double bell = 1.0 / (1.0 + q * q * (r - 1.0 / r) * (r - 1.0 / r));
        double sh = 1.0 + 0.4 * (double)B.slope; // shelf steepness
        switch (B.shape) {
            case LowCut: mask *= 1.0 / std::sqrt(1.0 + std::pow(1.0 / r, 2.0 * order)); break;
            case HighCut: mask *= 1.0 / std::sqrt(1.0 + std::pow(r, 2.0 * order)); break;
            case LowShelf: units += B.depth / (1.0 + std::pow(r, sh)); break;
            case HighShelf: units += B.depth / (1.0 + std::pow(1.0 / r, sh)); break;
            case Tilt: units += B.depth * (1.0 / (1.0 + std::pow(1.0 / r, sh)) - 1.0 / (1.0 + std::pow(r, sh))); break;
            case Bell: units += B.depth * bell; break;
            case Bandpass: units += B.depth * bell; mask *= std::sqrt(bell); break;
            case BandReject: mask *= 1.0 - bell; break;
            default: break;
        }
    }
    units = std::clamp(units, -10.0, 10.0);
    mult = lerpTab(X, Y, 5, units) * std::max(mask, 0.0);
    preDb = gen::BAND_PRE_DB * units;
}

class Engine {
public:
    void prepare(double sampleRate, int channels) {
        sr = sampleRate; nch = std::clamp(channels, 1, kMaxCh);
        int mult = sr > 100000.0 ? 4 : (sr > 50000.0 ? 2 : 1);
        N = 2048 * mult; nb = N / 2 + 1; look = 256 * mult;
        fft.init(N);
        win.resize(N); for (int i = 0; i < N; ++i) win[i] = 0.5f - 0.5f * std::cos(2.0f * 3.14159265358979f * (float)i / (float)N);
        dryLen = N + look + 8; lpExtra = 1152 * mult; LL = 512 * mult; rateExtra = mult > 1 ? 48 * mult : 0;
        for (int c = 0; c < kMaxCh; ++c) {
            inRing[c].assign(N, 0.f); keyRing[c].assign(N, 0.f); outRing[c].assign(N, 0.f); dry[c].assign(dryLen, 0.f);
            G[c].assign(nb, 0.0); Gs[c].assign(nb, 0.0); Gd[c].assign(nb, 0.0); Hq[c].assign((size_t)(kHoldMax + 1) * nb, 0.0); Dq[c].assign((size_t)(kHoldMax + 1) * nb, 0.0);
            for (auto& q : Xq[c]) q.assign(N, {0.f, 0.f});
            lpRing[c].assign(lpExtra + rateExtra + 1, 0.f); hist[c].assign(2 * LL, 0.f); irOld[c].assign(LL, 0.f); irNew[c].assign(LL, 0.f);
        }
        P.assign(nb, 0.0); Pc[0].assign(nb, 0.0); Pc[1].assign(nb, 0.0); Pn.assign(nb, 0.0); Pg.assign(nb, 0.0); E.assign(nb, 0.0); Gt.assign(nb, 0.0);
        W.assign(nb, 1.0); Dm.assign(nb, 1.0); Dpre.assign(nb, 1.0); aAtt.assign(nb, 0.0); aRel.assign(nb, 0.0); wHard.assign(nb, 0.0); Sg.assign(nb, 0.0); gTilt.assign(nb, 0.0); gCnt.assign(nb, 1.0); saTilt.assign(nb, 1.0); nCnt.assign(nb, 1.0);
        buf.assign(N, {0.f, 0.f}); cep.assign(N, {0.f, 0.f}); kbuf.assign(N, {0.f, 0.f}); H.assign(nb, {1.f, 0.f});
        freq.resize(nb); for (int k = 0; k < nb; ++k) freq[k] = (double)k * sr / (double)N;
        for (int i = 0; i < kDisp; ++i) { dispF[i] = 20.0 * std::pow(1000.0, (double)i / (double)(kDisp - 1)); dispGR[0][i] = dispGR[1][i] = 0.f; dispIn[i] = -120.f; dispCurve[i] = 1.f; }
        haveSettings = false; reset();
    }
    void reset() {
        for (int c = 0; c < kMaxCh; ++c) {
            std::fill(inRing[c].begin(), inRing[c].end(), 0.f); std::fill(keyRing[c].begin(), keyRing[c].end(), 0.f); std::fill(outRing[c].begin(), outRing[c].end(), 0.f);
            std::fill(dry[c].begin(), dry[c].end(), 0.f); std::fill(G[c].begin(), G[c].end(), 0.0); std::fill(Gd[c].begin(), Gd[c].end(), 0.0); std::fill(Hq[c].begin(), Hq[c].end(), 0.0); std::fill(Dq[c].begin(), Dq[c].end(), 0.0); hHead[c] = 0;
            for (auto& q : Xq[c]) std::fill(q.begin(), q.end(), std::complex<float>(0.f, 0.f));
            std::fill(lpRing[c].begin(), lpRing[c].end(), 0.f); std::fill(hist[c].begin(), hist[c].end(), 0.f);
            std::fill(irOld[c].begin(), irOld[c].end(), 0.f); std::fill(irNew[c].begin(), irNew[c].end(), 0.f); irOld[c][0] = 1.f; irNew[c][0] = 1.f;
        }
        pos = 0; dryPos = 0; cnt = 0; qHead = 0; dHead = 0; lpPos = 0; hp = 0;
    }
    static int latencyFor(double sampleRate, bool linearPhase, bool lowLatency) {
        int mult = sampleRate > 100000.0 ? 4 : (sampleRate > 50000.0 ? 2 : 1);
        const int rx = mult > 1 ? 48 * mult : 0;      // measured on the original: 96 more at 88.2 / 96 kHz, 192 more at 176.4 / 192 kHz, in every mode
        return rx + (lowLatency ? 0 : 2304 * mult + (linearPhase ? 1152 * mult : 0));
    }
    int latency() const { return latencyFor(sr, haveSettings && cur.linearPhase, haveSettings && cur.lowLatency); }

    void process(const float* const* in, float* const* out, int n, const Settings& s, const float* const* key = nullptr, int keyCh = 0) {
        if (!haveSettings || !(s == cur)) configure(s);
        const float wet = std::pow(10.f, cur.wetTrimDb / 20.f), outG = std::pow(10.f, cur.outTrimDb / 20.f), mix = cur.mix;
        const bool ms = (cur.stereoMode == 1 && nch == 2);
        const bool haveKey = key != nullptr && keyCh > 0;
        keyOn = cur.sidechain && haveKey;      // switch off or nothing connected: the detector hears the main
        const bool ll = cur.lowLatency; const int xl = ((!ll && cur.linearPhase) ? lpExtra : 0) + rateExtra;
        for (int i = 0; i < n; ++i) {
            float x[kMaxCh];
            for (int c = 0; c < nch; ++c) x[c] = in[c][i];
            if (ms) { float m = 0.5f * (x[0] + x[1]), sd = 0.5f * (x[0] - x[1]); x[0] = m; x[1] = sd; }
            {   // the key runs beside the main at the same place of the ring, so the cut keeps its look-ahead
                float q[kMaxCh] = {0.f, 0.f};
                if (haveKey) {
                    if (nch == 1) q[0] = keyCh > 1 ? 0.5f * (key[0][i] + key[1][i]) : key[0][i];
                    else { q[0] = key[0][i]; q[1] = key[keyCh > 1 ? 1 : 0][i]; }
                    if (ms) { float m = 0.5f * (q[0] + q[1]), sd = 0.5f * (q[0] - q[1]); q[0] = m; q[1] = sd; }
                }
                for (int c = 0; c < nch; ++c) keyRing[c][pos] = q[c];
            }
            float y[kMaxCh], d[kMaxCh];
            if (ll) {
                hp = (hp + LL - 1) % LL;
                for (int c = 0; c < nch; ++c) { inRing[c][pos] = x[c]; hist[c][hp] = hist[c][hp + LL] = x[c]; d[c] = x[c]; }
                pos = (pos + 1) % N;
                if (++cnt >= hop) { cnt = 0; frameLL(); }
                const float a = (float)(cnt + 1) / (float)hop;
                for (int c = 0; c < nch; ++c) {
                    const float* h = hist[c].data() + hp; const float* o0 = irOld[c].data(); const float* o1 = irNew[c].data();
                    float s0[4] = {0.f, 0.f, 0.f, 0.f}, s1[4] = {0.f, 0.f, 0.f, 0.f};
                    for (int k = 0; k < LL; k += 4)
                        for (int j = 0; j < 4; ++j) { s0[j] += o0[k + j] * h[k + j]; s1[j] += o1[k + j] * h[k + j]; }
                    const float yo = s0[0] + s0[1] + s0[2] + s0[3], yn = s1[0] + s1[1] + s1[2] + s1[3];
                    y[c] = yo + a * (yn - yo);
                }
            } else {
                for (int c = 0; c < nch; ++c) {
                    y[c] = outRing[c][pos]; outRing[c][pos] = 0.f;      // the output first: the delay is exactly N + look
                    d[c] = dry[c][dryPos]; dry[c][dryPos] = x[c];        // the same delay for the dry signal (ring of length latency)
                    inRing[c][pos] = x[c];
                }
                pos = (pos + 1) % N; dryPos = (dryPos + 1) % (N + look);
                if (++cnt >= hop) { cnt = 0; frame(); }
            }
            for (int c = 0; c < nch; ++c) {
                float o = (mix * wet * y[c] + (1.f - mix) * d[c]) * outG;
                if (cur.delta) o = d[c] - o;
                if (cur.bypass) o = d[c];
                if (xl > 0) { float t = lpRing[c][lpPos]; lpRing[c][lpPos] = o; o = t; }   // the further delay the mode reports (linear phase; the high sample rates)
                y[c] = o;
            }
            if (xl > 0) lpPos = (lpPos + 1) % xl;
            if (ms) { float l = y[0] + y[1], r = y[0] - y[1]; y[0] = l; y[1] = r; }
            for (int c = 0; c < nch; ++c) out[c][i] = y[c];
        }
    }

    float dispGR[kMaxCh][kDisp]; float dispIn[kDisp]; float dispCurve[kDisp]; double dispF[kDisp];
    void curveFor(const Settings& s, float* outMult) const { for (int i = 0; i < kDisp; ++i) { double m, p; depthCurve(s, dispF[i], m, p); outMult[i] = (float)m; } }

private:
    void configure(const Settings& s) {
        bool hopChange = !haveSettings || s.quality != cur.quality;
        bool modeChange = haveSettings && (s.lowLatency != cur.lowLatency || s.linearPhase != cur.linearPhase);
        std::memcpy((void*)&cur, (const void*)&s, sizeof(Settings)); haveSettings = true;   // bytes, so the comparison in process() stays exact
        int div = cur.quality == 2 ? 32 : (cur.quality == 1 ? 16 : 8);
        hop = N / div; la = look / hop; if (la > kMaxLook) la = kMaxLook;
        holdN = std::min(gen::HOLD * div / 8, kHoldMax); delayN = std::min(gen::GAIN_DELAY * div / 8, kHoldMax);   // counted in frames of the normal quality
        if (hopChange) { cnt = 0; qHead = 0; }
        if (modeChange) reset();
        if (cur.lowLatency) delayN = std::min(delayN + gen::LL_DELAY * div / 8, kHoldMax);
        th = thetaFor(cur);
        std::vector<double> wn(nb), ww(nb), wp(nb), wg(nb), wh(nb);
        for (int k = 0; k < nb; ++k) {
            double f = freq[k], fs = std::max(f, 30.0) / 1000.0;
            double lowW = 1.0 / (1.0 + (f / 500.0) * (f / 500.0)), highW = 1.0 / (1.0 + (2000.0 / std::max(f, 1.0)) * (2000.0 / std::max(f, 1.0)));
            double dT = std::pow((double)cur.detailTiltLow, lowW) * std::pow((double)cur.detailTiltHigh, highW);
            double aT = std::pow((double)cur.attackTiltLow, lowW) * std::pow((double)cur.attackTiltHigh, highW);
            double rT = std::pow((double)cur.releaseTiltLow, lowW) * std::pow((double)cur.releaseTiltHigh, highW);
            double dW = dT > 1.0 ? 1.0 / std::pow(dT, gen::TILT_DETAIL_EXP) : 1.0;   // measured: a tilt below 1 does not widen a lone tone's cut
            wn[k] = std::sqrt(th.bn0 * th.bn0 + th.qn * f * th.qn * f);
            ww[k] = std::sqrt(th.bw0 * th.bw0 + th.qw * f * th.qw * f);
            wp[k] = std::sqrt(th.bp0 * th.bp0 + th.qp * f * th.qp * f) * dW;
            double s1 = 1.0 / (1.0 + std::pow(th.w_fc / std::max(f, 1.0), th.w_sl));
            double dr = 1.0 / (1.0 + (std::max(f, 1.0) / th.w_fd) * (std::max(f, 1.0) / th.w_fd));
            W[k] = (1.0 + (th.w_hi - 1.0) * s1) * (th.w_dr + (1.0 - th.w_dr) * dr);
            double m, p; depthCurve(cur, f, m, p); Dm[k] = m; Dpre[k] = std::pow(10.0, p / 10.0);
            double ta = th.t_att * std::pow(fs, -th.t_pow) * aT, tr = th.t_rel * std::pow(fs, -th.t_powr) * rT;
            aAtt[k] = std::exp(-(double)hop / sr / std::max(ta, 1e-5)); aRel[k] = std::exp(-(double)hop / sr / std::max(tr, 1e-5));
            wHard[k] = gen::HARD_TILT_DB_OCT * std::log2(std::max(f, 20.0) / 1000.0);
            if (gen::HARD_LO_F > 0.0) wHard[k] += gen::HARD_LO_DB / (1.0 + (std::max(f, 1.0) / gen::HARD_LO_F) * (std::max(f, 1.0) / gen::HARD_LO_F));
            wg[k] = std::sqrt(100.0 * 100.0 + gen::GATE_Q * f * gen::GATE_Q * f);
            wh[k] = std::sqrt(gen::HARD_B0 * gen::HARD_B0 + gen::HARD_Q * f * gen::HARD_Q * f);
            gTilt[k] = th.g_tilt * std::log2(std::max(f, 30.0) / 1000.0);
            saTilt[k] = std::pow(10.0, gen::SA_T * std::log2(std::max(f, 30.0) / 1000.0) / 10.0);
        }
        sn.init(wn, sr, nb); sw.init(ww, sr, nb); sp.init(wp, sr, nb); sg.init(wg, sr, nb); sh.init(wh, sr, nb);
        for (int k = 0; k < nb; ++k) { gCnt[k] = sg.count(k); nCnt[k] = sn.count(k); }
        curveFor(cur, dispCurve);
    }

    static double ramp(double u) { u = std::clamp(u, 0.0, 1.0); return u * u * (3.0 - 2.0 * u); }

    void detect(const double* Pin, double* g, std::vector<double>& hq, int& hHead) {
        for (int k = 0; k < nb; ++k) Pn[k] = Pin[k] * Dpre[k];
        sn.run(Pn.data(), E.data(), gen::PASS_N);    // E used as scratch for the narrow mean
        std::swap(Pn, E);                            // Pn = narrow mean, E = weighted input
        if (cur.mode == 0) {
            double tot = 0.0, totT = 1e-14; for (int k = 0; k < nb; ++k) { tot += E[k]; totT += E[k] * saTilt[k]; }
            const bool share = th.sa_c > 1e-9;
            sg.run(E.data(), Sg.data());
            for (int k = 0; k < nb; ++k) Pg[k] = std::pow(E[k] + 1e-30, th.gam);
            sw.run(Pg.data(), E.data());
            const double ig = 1.0 / th.gam, span = 1.0 / (th.R1 - th.R0);
            for (int k = 0; k < nb; ++k) {
                double e = std::pow(std::max(E[k], 0.0), ig) + 1e-14;
                double R = 10.0 * std::log10((Pn[k] + 1e-14) / e);
                double S = 10.0 * std::log10(Sg[k] * gCnt[k] / (tot + 1e-14) + 1e-14) + gTilt[k];
                double g = th.c * ramp((R - th.R0) * span) * ramp((S - th.g_s0) / th.g_sw);
                if (share) g += th.sa_c * std::pow(std::min(Pn[k] * nCnt[k] * saTilt[k] / totT, 1.0), gen::SA_P);
                Gt[k] = -g * W[k] * Dm[k];
            }
        } else {
            const double lvlNorm = 8.0 / ((double)N * (double)N) * gen::HARD_BAND_NORM;
            const double T = lerpTab(gen::HARD_X, gen::HARD_T, gen::HARD_N, std::clamp((double)cur.depth, 0.0, 10.0)), K = gen::HARD_KNEE, ratio = gen::HARD_RATIO;
            const double dsc = std::exp(lerpTab(gen::DETAIL_X, gen::DETAIL_LN_C, gen::DETAIL_N, std::clamp((double)cur.detail, 0.0, 10.0)));
            sh.run(E.data(), Sg.data());             // the level detector's own band (Sg is free in this mode)
            for (int k = 0; k < nb; ++k) Pg[k] = std::pow(E[k] + 1e-30, th.gam);
            sw.run(Pg.data(), E.data());
            const double ig = 1.0 / th.gam, ta = gen::HARD_TON_A, tspan = 1.0 / gen::HARD_TON_RS;
            for (int k = 0; k < nb; ++k) {
                double e = std::pow(std::max(E[k], 0.0), ig) + 1e-14;
                double ton = ta + (1.0 - ta) * ramp((10.0 * std::log10((Sg[k] + 1e-14) / e) - gen::HARD_TON_R0) * tspan);
                double L = 10.0 * std::log10(Sg[k] * lvlNorm + 1e-20) + wHard[k];
                double over = L - T, r;
                if (over < -K / 2) r = 0.0; else if (over > K / 2) r = over; else r = (over + K / 2) * (over + K / 2) / (2.0 * K);
                Gt[k] = -ratio * dsc * Dm[k] * ton * r;
            }
        }
        if (keyOn) for (int k = 0; k < nb; ++k) Gt[k] *= keyGate;
        if (holdN > 0) {
            std::memcpy(hq.data() + (size_t)hHead * nb, Gt.data(), sizeof(double) * (size_t)nb);
            for (int i = 1; i <= holdN; ++i) {
                const double* o = hq.data() + (size_t)((hHead + kHoldMax + 1 - i) % (kHoldMax + 1)) * nb;
                for (int k = 0; k < nb; ++k) if (o[k] < Gt[k]) Gt[k] = o[k];
            }
            hHead = (hHead + 1) % (kHoldMax + 1);
        }
        for (int k = 0; k < nb; ++k) {
            double a = Gt[k] < g[k] ? aAtt[k] : aRel[k];
            g[k] = a * g[k] + (1.0 - a) * Gt[k];
        }
    }

    void analyse(int slot) {
        for (int c = 0; c < nch; ++c) {
            auto& X = Xq[c][slot];
            for (int i = 0; i < N; ++i) X[i] = {inRing[c][(pos + i) % N] * win[i], 0.f};
            fft.run(X.data(), false);
            if (keyOn) {
                for (int i = 0; i < N; ++i) kbuf[i] = {keyRing[c][(pos + i) % N] * win[i], 0.f};
                fft.run(kbuf.data(), false);
                for (int k = 0; k < nb; ++k) Pc[c][k] = (double)std::norm(kbuf[k]);
            } else
            for (int k = 0; k < nb; ++k) Pc[c][k] = (double)std::norm(X[k]);
        }
    }
    int detectAll() {
        const double l = nch == 2 ? std::clamp((double)cur.link, 0.0, 1.0) : 1.0;
        int nDet = (nch == 2 && l < 0.999) ? 2 : 1;
        for (int c = 0; c < nDet; ++c) {
            for (int k = 0; k < nb; ++k) {
                double mean = nch == 2 ? 0.5 * (Pc[0][k] + Pc[1][k]) : Pc[0][k];
                P[k] = nDet == 1 ? mean : (1.0 - l) * Pc[c][k] + l * mean;
            }
            keyGate = 1.0;
            if (keyOn) {
                double e = 0.0; for (int k = 0; k < nb; ++k) e += P[k];
                const double L = 10.0 * std::log10(2.0 * e / (0.375 * (double)N * (double)N) + 1e-20);      // dBFS rms of the frame
                keyGate = ramp((L - kKeyLo) / (kKeyHi - kKeyLo));
            }
            detect(P.data(), G[c].data(), Hq[c], hHead[c]);
            std::memcpy(Dq[c].data() + (size_t)dHead * nb, G[c].data(), sizeof(double) * (size_t)nb);
            std::memcpy(Gd[c].data(), Dq[c].data() + (size_t)((dHead + kHoldMax + 1 - delayN) % (kHoldMax + 1)) * nb, sizeof(double) * (size_t)nb);
        }
        dHead = (dHead + 1) % (kHoldMax + 1);
        if (nDet == 1 && nch == 2) Gd[1] = Gd[0];
        return nDet;
    }
    void shape(int c, bool linear) {
        sp.run(Gd[c].data(), Gs[c].data(), gen::PASS_P);
        double fsc = 1.0;
        if (nch == 2) fsc = c == 0 ? std::min(1.0, 1.0 - (double)cur.focus) : std::min(1.0, 1.0 + (double)cur.focus);
        const double mc = cur.maxCut;
        for (int k = 0; k < nb; ++k) {
            double g = std::max(-Gs[c][k] * fsc, 0.0);     // reduction, positive dB
            if (mc >= 0.0) g = mc <= 1e-6 ? 0.0 : g / std::pow(1.0 + std::pow(g / mc, 2.5), 0.4);   // soft limit towards max cut
            Gs[c][k] = -g;
        }
        makeFilter(Gs[c].data(), linear);
        for (int i = 0; i < kDisp; ++i) {
            double bk = dispF[i] * (double)N / sr; int k0 = std::min((int)bk, nb - 2); double t = std::min(bk - k0, 1.0);
            dispGR[c][i] = (float)(Gs[c][k0] + t * (Gs[c][k0 + 1] - Gs[c][k0])) * cur.mix;
            if (c == 0) dispIn[i] = (float)(10.0 * std::log10((Pc[0][k0] + 1e-20) * 8.0 / ((double)N * (double)N)));
        }
    }

    void frame() {
        analyse(qHead);
        int nDet = detectAll();
        int qOld = (qHead + kMaxLook + 1 - la) % (kMaxLook + 1);
        const float norm = 1.0f / ((float)N * (0.375f * (float)N / (float)hop));
        for (int c = 0; c < nch; ++c) {
            if (c == 1 && nDet == 1 && cur.focus == 0.f) { std::memcpy(dispGR[1], dispGR[0], sizeof(dispGR[0])); /* same filter as channel 0: H is still valid */ }
            else shape(c, cur.linearPhase);
            auto& X = Xq[c][qOld];
            for (int k = 0; k < nb; ++k) buf[k] = X[k] * H[k];
            for (int k = 1; k < nb - 1; ++k) buf[N - k] = std::conj(buf[k]);
            fft.run(buf.data(), true);
            for (int i = 0; i < N; ++i) outRing[c][(pos + i) % N] += buf[i].real() * win[i] * norm;
        }
        qHead = (qHead + 1) % (kMaxLook + 1);
    }

    void frameLL() {
        analyse(0);
        int nDet = detectAll();
        const float inv = 1.0f / (float)N;
        for (int c = 0; c < nch; ++c) {
            std::swap(irOld[c], irNew[c]);
            if (c == 1 && nDet == 1 && cur.focus == 0.f) { std::memcpy(dispGR[1], dispGR[0], sizeof(dispGR[0])); irNew[1] = irNew[0]; continue; }
            shape(c, false);
            for (int k = 0; k < nb; ++k) buf[k] = H[k];
            for (int k = 1; k < nb - 1; ++k) buf[N - k] = std::conj(buf[k]);
            fft.run(buf.data(), true);
            const int fade = LL / 4;
            for (int i = 0; i < LL; ++i) {
                float w = i < LL - fade ? 1.f : 0.5f + 0.5f * std::cos(3.14159265358979f * (float)(i - (LL - fade)) / (float)fade);
                irNew[c][i] = buf[i].real() * inv * w;
            }
        }
    }

    void makeFilter(const double* g, bool linear) {
        const float ln = 0.1151292546497f; // ln(10) / 20
        if (linear) { for (int k = 0; k < nb; ++k) H[k] = {std::exp((float)g[k] * ln), 0.f}; return; }
        for (int k = 0; k < nb; ++k) cep[k] = {(float)g[k] * ln, 0.f};
        for (int k = 1; k < nb - 1; ++k) cep[N - k] = cep[k];
        fft.run(cep.data(), true);
        const float inv = 1.0f / (float)N;
        cep[0] = {cep[0].real() * inv, 0.f};
        for (int i = 1; i < N / 2; ++i) cep[i] = {2.f * cep[i].real() * inv, 0.f};
        cep[N / 2] = {cep[N / 2].real() * inv, 0.f};
        for (int i = N / 2 + 1; i < N; ++i) cep[i] = {0.f, 0.f};
        fft.run(cep.data(), false);
        for (int k = 0; k < nb; ++k) H[k] = std::polar(std::exp(cep[k].real()), cep[k].imag());
    }

    static constexpr int kMaxLook = 4, kHoldMax = 128;
    static constexpr double kKeyLo = -60.0, kKeyHi = -48.0;      // dBFS rms of a key frame: no cut below, the full law above
    bool keyOn = false; double keyGate = 1.0;
    int holdN = 0, delayN = 0, lpExtra = 1152, rateExtra = 0, lpPos = 0, LL = 512, hp = 0;
    std::vector<float> lpRing[kMaxCh], hist[kMaxCh], irOld[kMaxCh], irNew[kMaxCh];
    std::vector<double> Hq[kMaxCh], Dq[kMaxCh], Gd[kMaxCh]; int hHead[kMaxCh] = {0, 0}, dHead = 0;
    double sr = 48000.0; int nch = 2, N = 2048, nb = 1025, hop = 256, look = 256, la = 1, dryLen = 0;
    int pos = 0, dryPos = 0, cnt = 0, qHead = 0;
    bool haveSettings = false; Settings cur; Theta th{};
    FFT fft; Smoother sn, sw, sp, sg, sh;
    std::vector<float> win, inRing[kMaxCh], keyRing[kMaxCh], outRing[kMaxCh], dry[kMaxCh];
    std::vector<std::complex<float>> Xq[kMaxCh][kMaxLook + 1], buf, cep, kbuf, H;
    std::vector<double> G[kMaxCh], Gs[kMaxCh], P, Pc[kMaxCh], Pn, Pg, E, Gt, W, Dm, Dpre, aAtt, aRel, wHard, Sg, gTilt, gCnt, saTilt, nCnt, freq;
};

} // namespace mr
