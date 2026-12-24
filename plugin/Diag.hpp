#pragma once
#ifdef MR_DIAG
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
namespace mr {
enum KeyWhy { wSwitchOff, wNoElement, wInactive, wPullError, wNoList, wNullData, wShort, wOk, kWhys };
inline const char* whyName(int i) { static const char* const n[kWhys] = {"switch_off", "no_element", "bus_inactive", "pull_error", "no_buffer_list", "null_data", "short_buffer", "ok"}; return n[i]; }
struct Diag {
    std::atomic<unsigned> why[kWhys]{}, blocks{0}, processed{0}, multiple{0}, silentFlag{0};
    std::atomic<int> lastErr{0}, elements{-1}, inputType{-1}, buffers{-1}, bytes{-1}, frames{-1}, keyCh{-1};
    std::atomic<float> sw{-1.f}, peak{0.f}, mainPeak{0.f};
    std::atomic<bool> run{true};
    std::mutex m; FILE* f = nullptr; std::thread t; void* who = nullptr;
    static void up(std::atomic<float>& a, float x) { if (x > a.load(std::memory_order_relaxed)) a.store(x, std::memory_order_relaxed); }
    void say(const char* fmt, ...) {
        std::lock_guard<std::mutex> g(m); if (!f) return;
        const double now = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::fprintf(f, "%.3f pid %d au %p ", now, (int)getpid(), who);
        va_list a; va_start(a, fmt); std::vfprintf(f, fmt, a); va_end(a); std::fputc('\n', f); std::fflush(f);
    }
    explicit Diag(void* w) : who(w) {
        const char* h = std::getenv("HOME"); f = std::fopen((std::string(h ? h : "/tmp") + "/Library/Logs/MantraResonance-diag.log").c_str(), "a");
        say("OPEN");
        t = std::thread([this] {
            unsigned last = 0;
            while (run) {
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                const unsigned b = blocks; if (b == last) continue; last = b;
                std::string s; for (int i = 0; i < kWhys; ++i) { const unsigned c = why[i].exchange(0); if (c) s += std::string(" ") + whyName(i) + "=" + std::to_string(c); }
                say("BLOCKS total=%u%s | switch=%.2f elements=%d type=%d err=%d buffers=%d bytes=%d frames=%d key_channels=%d silent_flag=%u key_peak=%.6f main_peak=%.6f processed=%u multiple=%u",
                    b, s.c_str(), sw.load(), elements.load(), inputType.load(), lastErr.load(), buffers.load(), bytes.load(), frames.load(), keyCh.load(), silentFlag.exchange(0), peak.exchange(0.f), mainPeak.exchange(0.f), processed.load(), multiple.load());
            }
        });
    }
    ~Diag() { run = false; if (t.joinable()) t.join(); say("CLOSE"); if (f) std::fclose(f); }
};
}
#endif
