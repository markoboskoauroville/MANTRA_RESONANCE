#include <cstdio>
#include <cstdlib>
#include "../plugin/Params.hpp"

static double rmsDb(const std::vector<float>& a, const std::vector<float>& b, int from, int to) {
    double sa = 0, sb = 0; for (int i = from; i < to; ++i) { sa += (double)a[i] * a[i]; sb += (double)b[i] * b[i]; }
    return 10.0 * std::log10((sa + 1e-30) / (sb + 1e-30));
}

int main() {
    const int n = 48000 * 2; int fails = 0;
    mr::Engine e; e.prepare(48000.0, 2);
    const int L = e.latency();
    std::printf("latency %d samples\n", L);
    if (L != 2304) { std::printf("FAIL latency\n"); ++fails; }
    float norm[mr::kNumParams]; for (int i = 0; i < mr::kNumParams; ++i) norm[i] = (float)mr::defaultNorm(i);
    auto run = [&](std::vector<float>& x, std::vector<float>& y) {
        mr::Settings s; mr::makeSettings(s, [&](int id) { return norm[id]; });
        e.reset(); std::vector<float> x2(x), y2(n);
        const float* in[2] = {x.data(), x2.data()}; float* out[2] = {y.data(), y2.data()};
        for (int o = 0; o < n; o += 512) { const float* ip[2] = {in[0] + o, in[1] + o}; float* op[2] = {out[0] + o, out[1] + o}; e.process(ip, op, std::min(512, n - o), s); }
    };
    std::vector<float> x(n), y(n), d(n);
    unsigned r = 12345; for (int i = 0; i < n; ++i) { r = r * 1664525u + 1013904223u; x[i] = ((float)(r >> 8) / 8388608.0f - 1.0f) * 0.1f; }
    norm[mr::pDepth] = 0.f; run(x, y);
    double err = 0, ref = 0; for (int i = L + 4096; i < n; ++i) { double q = y[i] - x[i - L]; err += q * q; ref += (double)x[i - L] * x[i - L]; }
    std::printf("depth 0 reconstruction error %.1f dB\n", 10 * std::log10(err / ref + 1e-30));
    if (10 * std::log10(err / ref + 1e-30) > -80.0) { std::printf("FAIL reconstruction\n"); ++fails; }
    for (int i = 0; i < n; ++i) x[i] = 0.1414f * std::sin(2.0 * 3.14159265358979 * 4000.0 * i / 48000.0);
    norm[mr::pDepth] = 0.5f; run(x, y);
    for (int i = 0; i < n; ++i) d[i] = i >= L ? x[i - L] : 0.f;
    double g = rmsDb(y, d, 48000, n - 100);
    std::printf("4 kHz sine, depth 5: gain %.2f dB\n", g);
    if (!(g < -0.5 && g > -40.0)) { std::printf("FAIL sine reduction\n"); ++fails; }
    std::vector<float> yd(n); norm[mr::pDelta] = 1.f; run(x, yd); norm[mr::pDelta] = 0.f;
    err = 0; ref = 0; for (int i = L + 4096; i < n; ++i) { double q = d[i] - y[i] - yd[i]; err += q * q; ref += (double)d[i] * d[i]; }
    std::printf("delta null %.1f dB\n", 10 * std::log10(err / ref + 1e-30));
    if (10 * std::log10(err / ref + 1e-30) > -80.0) { std::printf("FAIL delta\n"); ++fails; }
    norm[mr::pMode] = 1.f; norm[mr::pLinearPhase] = 1.f; norm[mr::pQuality] = 0.5f; run(x, y);
    for (int i = 0; i < n; ++i) if (!std::isfinite(y[i])) { std::printf("FAIL not finite\n"); ++fails; break; }
    std::printf("hard / linear / high: gain %.2f dB\n", rmsDb(y, d, 48000, n - 100));
    norm[mr::pMode] = 0.f; norm[mr::pQuality] = 0.f; norm[mr::pLinearPhase] = 1.f; run(x, y);
    std::printf("linear phase latency %d\n", e.latency()); if (e.latency() != 3456) { std::printf("FAIL linear-phase latency\n"); ++fails; }
    { std::vector<float> dl(n); for (int i = 0; i < n; ++i) dl[i] = i >= 3456 ? x[i - 3456] : 0.f; double gl = rmsDb(y, dl, 48000, n - 100); std::printf("linear phase: gain %.2f dB\n", gl); if (!(gl < -0.5 && gl > -40.0)) { std::printf("FAIL linear-phase reduction\n"); ++fails; } }
    norm[mr::pLinearPhase] = 0.f; norm[mr::pLowLatency] = 1.f; run(x, y);
    std::printf("low latency: latency %d\n", e.latency()); if (e.latency() != 0) { std::printf("FAIL low-latency latency\n"); ++fails; }
    { double gl = rmsDb(y, x, 48000, n - 100); std::printf("low latency, 4 kHz sine: gain %.2f dB\n", gl); if (!(gl < -0.5 && gl > -40.0)) { std::printf("FAIL low-latency reduction\n"); ++fails; }
      for (int i = 0; i < n; ++i) if (!std::isfinite(y[i])) { std::printf("FAIL low latency not finite\n"); ++fails; break; } }
    norm[mr::pDepth] = 0.f; run(x, y); norm[mr::pDepth] = 0.5f;
    err = 0; ref = 0; for (int i = 4096; i < n; ++i) { double q = y[i] - x[i]; err += q * q; ref += (double)x[i] * x[i]; }
    std::printf("low latency, depth 0: error against the input %.1f dB\n", 10 * std::log10(err / ref + 1e-30));
    if (10 * std::log10(err / ref + 1e-30) > -80.0) { std::printf("FAIL low-latency identity\n"); ++fails; }
    norm[mr::pLowLatency] = 0.f;
    {
        std::vector<float> ms2(n), key(n, 0.f), y0(n), y1(n), y2(n); unsigned q = 777;
        for (int i = 0; i < n; ++i) { q = q * 1664525u + 1013904223u; ms2[i] = ((float)(q >> 8) / 8388608.0f - 1.0f) * 0.1f; }
        auto runK = [&](const std::vector<float>& a, const std::vector<float>* k, std::vector<float>& o2) {
            mr::Settings s; mr::makeSettings(s, [&](int id) { return norm[id]; }); e.reset(); std::vector<float> r2(n);
            for (int o = 0; o < n; o += 512) { const int m = std::min(512, n - o); const float* ip[2] = {a.data() + o, a.data() + o}; float* op[2] = {o2.data() + o, r2.data() + o};
                const float* kp[2] = {k ? k->data() + o : nullptr, k ? k->data() + o : nullptr}; e.process(ip, op, m, s, k ? kp : nullptr, k ? 2 : 0); }
        };
        auto differ = [&](const std::vector<float>& a, const std::vector<float>& b) { return std::memcmp(a.data(), b.data(), sizeof(float) * (size_t)n) != 0; };
        std::vector<float> tone(n); for (int i = 0; i < n; ++i) tone[i] = 0.1414f * std::sin(2.0 * 3.14159265358979 * 1000.0 * i / 48000.0);
        norm[mr::pDepth] = 0.8f;
        runK(ms2, nullptr, y0); runK(ms2, &tone, y1); if (differ(y0, y1)) { std::printf("FAIL switch off is not the plain effect\n"); ++fails; }
        norm[mr::pSidechain] = 1.f;
        runK(ms2, nullptr, y1); if (differ(y0, y1)) { std::printf("FAIL switch on without a key is not the plain effect\n"); ++fails; }
        runK(ms2, &key, y1); err = 0; ref = 0; for (int i = L + 4096; i < n; ++i) { double z = y1[i] - ms2[i - L]; err += z * z; ref += (double)ms2[i - L] * ms2[i - L]; }
        std::printf("silent key: error against the input %.1f dB\n", 10 * std::log10(err / ref + 1e-30)); if (10 * std::log10(err / ref + 1e-30) > -80.0) { std::printf("FAIL silent key\n"); ++fails; }
        for (double f : {1000.0, 250.0, 4000.0}) {
            std::vector<float> a(n), al(n); for (int i = 0; i < n; ++i) a[i] = 0.05f * std::sin(2.0 * 3.14159265358979 * f * i / 48000.0);
            for (int i = 0; i < n; ++i) al[i] = i >= L ? a[i - L] : 0.f;
            runK(a, &tone, y2); double gk = rmsDb(y2, al, 48000, n - 100); std::printf("key 1 kHz, main %.0f Hz: gain %.2f dB\n", f, gk);
            if (f == 1000.0 ? !(gk < -3.0) : !(gk > -0.5)) { std::printf("FAIL key cut\n"); ++fails; }
        }
        norm[mr::pSidechain] = 0.f; norm[mr::pDepth] = 0.5f;
    }
    std::printf("texts: %s | %s | %s | %s | %s\n", mr::textOf(mr::pBand0 + mr::bFreq, mr::defaultNorm(mr::pBand0 + mr::bFreq)).c_str(), mr::textOf(mr::pMaxCut, 1.0).c_str(),
                mr::textOf(mr::pStereoFocus, 0.5).c_str(), mr::textOf(mr::pDetailTiltLow, 0.5).c_str(), mr::textOf(mr::pBand0 + 8 + mr::bShape, mr::defaultNorm(mr::pBand0 + 8 + mr::bShape)).c_str());
    std::printf(fails ? "CORE TEST FAILED (%d)\n" : "core test passed\n", fails);
    return fails ? 1 : 0;
}
