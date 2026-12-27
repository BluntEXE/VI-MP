// SPDX-License-Identifier: GPL-3.0-or-later
// The devices voice chat uses on Linux (the Windows ones are in client/voice.cpp). Speakers are PengVIn's: one stereo
// stream of the host's audio table, so whatever sound system the host plays through carries it. The microphone is
// not in the host's API, so it is read here: the PulseAudio API (also served by PipeWire's pulse server) first, ALSA
// second, both loaded when needed, so a machine without either only loses the microphone.
#include <windows.h>
#include <vhshim.h>

#include "voice.h"
#include "voice_linux.hpp"
#include "voice_pump.hpp"

#include <dlfcn.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>

namespace voice {
namespace {

pengvin_audio_api_t g_audio{};
bool g_haveAudio = false;

std::atomic<bool> g_run{false};

struct Capture {
    virtual ~Capture() = default;
    virtual std::string name() const = 0;
    virtual bool read(int16_t *frame) = 0;  // kFrame mono samples at 48 kHz, waits for them
};

struct PaSampleSpec {
    int format;
    uint32_t rate;
    uint8_t channels;
};
struct PaBufferAttr {
    uint32_t maxlength, tlength, prebuf, minreq, fragsize;
};

class PulseCapture : public Capture {
public:
    ~PulseCapture() override {
        // All three objects are owned by the capture worker, not an audio callback.
        if (stream_) stream_unref_(stream_);
        if (ctx_) { context_disconnect_(ctx_); context_unref_(ctx_); }
        if (ml_) mainloop_free_(ml_);
        if (lib_) dlclose(lib_);
    }
    bool open(const std::string &device, std::string &why) {
        lib_ = dlopen("libpulse.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!lib_) { why = "no libpulse"; return false; }
#define LOAD(name) if (!(name##_ = reinterpret_cast<decltype(name##_)>(dlsym(lib_, "pa_" #name)))) { why = "missing pa_" #name; return false; }
        LOAD(mainloop_new) LOAD(mainloop_free) LOAD(mainloop_get_api) LOAD(mainloop_iterate)
        LOAD(context_new) LOAD(context_connect) LOAD(context_get_state) LOAD(context_disconnect) LOAD(context_unref)
        LOAD(stream_new) LOAD(stream_connect_record) LOAD(stream_get_state) LOAD(stream_peek) LOAD(stream_drop) LOAD(stream_unref)
#undef LOAD
        ml_ = mainloop_new_();
        if (!ml_ || !(ctx_ = context_new_(mainloop_get_api_(ml_), "VI:MP"))) { why = "could not create PulseAudio context"; return false; }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        const auto ready = [&](void* handle, int (*state)(const void*), int wanted) {
            while (g_run.load() && std::chrono::steady_clock::now() < deadline) {
                const int current = state(handle);
                if (current == wanted) return true;
                if (current > wanted || !step()) break; // failed or terminated
            }
            return false;
        };
        // Do not autospawn an audio daemon for a resource; a refused/stalled connection falls back.
        if (context_connect_(ctx_, nullptr, 1 /* PA_CONTEXT_NOAUTOSPAWN */, nullptr) < 0 ||
            !ready(ctx_, context_get_state_, 4 /* PA_CONTEXT_READY */)) { why = "sound server unavailable"; return false; }
        const PaSampleSpec spec{3 /* PA_SAMPLE_S16LE */, kRate, 1};
        const PaBufferAttr attr{~0u, ~0u, ~0u, ~0u, kFrame * 2};
        stream_ = stream_new_(ctx_, "voice", &spec, nullptr);
        if (!stream_ || stream_connect_record_(stream_, device.empty() ? nullptr : device.c_str(), &attr, 0) < 0 ||
            !ready(stream_, stream_get_state_, 2 /* PA_STREAM_READY */)) { why = "microphone unavailable"; return false; }
        name_ = device.empty() ? "default (PulseAudio or PipeWire)" : device;
        return true;
    }
    std::string name() const override { return name_; }
    bool read(int16_t *frame) override {
        size_t copied = 0;
        constexpr size_t bytes = kFrame * sizeof(*frame);
        while (g_run.load() && copied < bytes) {
            if (!left_) {
                if (stream_get_state_(stream_) != 2 || stream_peek_(stream_, &data_, &left_) < 0) return false;
                if (!left_) { if (!step()) return false; continue; }
            }
            const size_t n = std::min(left_, bytes - copied);
            auto* dst = reinterpret_cast<unsigned char*>(frame) + copied;
            if (data_) {
                std::memcpy(dst, data_, n);
                data_ = static_cast<const unsigned char*>(data_) + n;
            } else std::memset(dst, 0, n); // PulseAudio hole
            copied += n;
            left_ -= n;
            if (!left_ && stream_drop_(stream_) < 0) return false;
        }
        return copied == bytes;
    }
private:
    bool step() {
        const int n = mainloop_iterate_(ml_, 0 /* never block */, nullptr);
        if (n == 0) std::this_thread::sleep_for(std::chrono::milliseconds(4));
        return n >= 0;
    }
    void* lib_ = nullptr; void* ml_ = nullptr; void* ctx_ = nullptr; void* stream_ = nullptr;
    size_t left_ = 0; const void* data_ = nullptr;
    void* (*mainloop_new_)() = nullptr;
    void (*mainloop_free_)(void*) = nullptr;
    void* (*mainloop_get_api_)(void*) = nullptr;
    int (*mainloop_iterate_)(void*, int, int*) = nullptr;
    void* (*context_new_)(void*, const char*) = nullptr;
    int (*context_connect_)(void*, const char*, int, const void*) = nullptr;
    int (*context_get_state_)(const void*) = nullptr;
    void (*context_disconnect_)(void*) = nullptr;
    void (*context_unref_)(void*) = nullptr;
    void* (*stream_new_)(void*, const char*, const PaSampleSpec*, const void*) = nullptr;
    int (*stream_connect_record_)(void*, const char*, const PaBufferAttr*, int) = nullptr;
    int (*stream_get_state_)(const void*) = nullptr;
    int (*stream_peek_)(void*, const void**, size_t*) = nullptr;
    int (*stream_drop_)(void*) = nullptr;
    void (*stream_unref_)(void*) = nullptr;
    std::string name_;
};

class AlsaCapture : public Capture {
public:
    ~AlsaCapture() override {
        if (pcm_ && close_) close_(pcm_);
        if (lib_) dlclose(lib_);
    }
    bool open(std::string &why) {
        lib_ = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
        if (!lib_) {
            why = "no libasound";
            return false;
        }
        auto openFn = reinterpret_cast<int (*)(void **, const char *, int, int)>(dlsym(lib_, "snd_pcm_open"));
        auto params = reinterpret_cast<int (*)(void *, int, int, unsigned, unsigned, int, unsigned)>(dlsym(lib_, "snd_pcm_set_params"));
        readi_ = reinterpret_cast<long (*)(void *, void *, unsigned long)>(dlsym(lib_, "snd_pcm_readi"));
        recover_ = reinterpret_cast<int (*)(void *, int, int)>(dlsym(lib_, "snd_pcm_recover"));
        close_ = reinterpret_cast<int (*)(void *)>(dlsym(lib_, "snd_pcm_close"));
        if (!openFn || !params || !readi_ || !recover_ || !close_) {
            why = "libasound lacks snd_pcm_*";
            return false;
        }
        if (openFn(&pcm_, "default", 1 /* SND_PCM_STREAM_CAPTURE */, 1 /* SND_PCM_NONBLOCK */) < 0) {
            pcm_ = nullptr;
            why = "ALSA could not open its default capture device";
            return false;
        }
        if (params(pcm_, 2 /* S16_LE */, 3 /* RW_INTERLEAVED */, 1, kRate, 1, 100000) < 0) {
            why = "ALSA's default capture device would not take 48 kHz mono";
            return false;
        }
        return true;
    }
    std::string name() const override { return "default (ALSA)"; }
    bool read(int16_t *frame) override {
        int got = 0;
        while (g_run.load() && got < kFrame) {
            long n = readi_(pcm_, frame + got, static_cast<unsigned long>(kFrame - got));
            if (n == -EAGAIN || !n) { std::this_thread::sleep_for(std::chrono::milliseconds(4)); continue; }
            if (n == -EINTR) continue;
            if (n < 0) {
                // snd_pcm_recover on ESTRPIPE may sleep indefinitely waiting for resume.
                if (n != -EPIPE) return false;
                if (recover_(pcm_, static_cast<int>(n), 1) < 0) return false;
                continue;
            }
            got += static_cast<int>(n);
        }
        return got == kFrame;
    }

private:
    void *lib_ = nullptr, *pcm_ = nullptr;
    long (*readi_)(void *, void *, unsigned long) = nullptr;
    int (*recover_)(void *, int, int) = nullptr;
    int (*close_)(void *) = nullptr;
};

std::unique_ptr<Capture> openCapture(const std::string &device, void (*log)(const char *)) {
    const char *forced = std::getenv("VIMP_VOICE_BACKEND");
    const std::string want = forced ? forced : "auto";
    std::string whyPulse = "skipped", whyAlsa = "skipped";
    if (want == "auto" || want == "pulse") {
        auto p = std::make_unique<PulseCapture>();
        if (p->open(device, whyPulse)) return p;
    }
    if (g_run.load() && (want == "auto" || want == "alsa")) {
        auto a = std::make_unique<AlsaCapture>();
        if (a->open(whyAlsa)) return a;
    }
    char line[400];
    std::snprintf(line, sizeof line, "voice: no microphone backend worked (PulseAudio: %s; ALSA: %s): you can hear, not talk", whyPulse.c_str(),
                  whyAlsa.c_str());
    log(line);
    return nullptr;
}

std::thread g_thread;

Core *g_core = nullptr;
void (*g_log)(const char *) = nullptr;

// The microphone has its own thread: its reads come in the sound server's chunks, not in 20 ms steps, and the
// speakers must not follow that.
void micLoop(Core *core, Capture *mic, void (*log)(const char *)) {
    int16_t frame[kFrame];
    while (g_run.load()) {
        if (!mic->read(frame)) {
            if (!g_run.load()) return;
            log("voice: the microphone stopped answering: you can hear, not talk");
            core->micState = -1;
            return;
        }
        core->capture(frame, GetTickCount64());
    }
}

void loop(Core *core, void (*log)(const char *)) {
    const std::string inId = core->deviceIds().first;
    const auto source = inputSource(core->listenOnly(), core->fakeMic.load());
    const bool fake = source == InputSource::TestTone;
    std::unique_ptr<Capture> mic = source == InputSource::Microphone ? openCapture(inId, log) : nullptr;
    if (!g_run.load()) return;
    const uint32_t stream = g_audio.stream_open(g_audio.ctx, kRate, 2, 1.0f);
    {
        const std::string name = mic ? mic->name() : (fake ? "test tone" : "");
        std::lock_guard<std::mutex> lk(core->devMu);
        core->micName = name;
        core->speakerName = stream ? "PengVIn" : "";
    }
    core->micState = (mic || fake) ? 1 : (source == InputSource::None ? 0 : -1);
    core->speakerState = stream ? 1 : -1;
    if (!stream) {
        log("voice: PengVIn gave no audio stream: voice is off");
        g_run = false;
        return;
    }
    char line[300];
    std::snprintf(line, sizeof line, "voice: devices open (48 kHz, 20 ms frames): microphone \"%s\", speakers \"PengVIn\"",
                  mic ? mic->name().c_str() : (fake ? "test tone" : "none"));
    log(line);

    size_t qMin = ~size_t(0), qMax = 0, qNow = 0;
    uint32_t wrote = 0, refused = 0, dropped = 0;
    Sink sink{[&] {
                  qNow = g_audio.stream_queued(g_audio.ctx, stream);
                  qMin = std::min(qMin, qNow);
                  qMax = std::max(qMax, qNow);
                  return qNow;
              },
              [&](const float *s, size_t n) {
                  ++wrote;
                  if (g_audio.stream_write(g_audio.ctx, stream, s, n) < n) ++refused;
              }};
    {
        float silence[kFrame * 2] = {};
        for (int i = 0; i < 3; ++i) g_audio.stream_write(g_audio.ctx, stream, silence, kFrame * 2);
    }
    std::thread micThread;
    if (mic) micThread = std::thread(micLoop, core, mic.get(), log);

    uint32_t fakeT = 0;
    uint64_t statAt = GetTickCount64();
    auto next = std::chrono::steady_clock::now();
    int16_t frame[kFrame];
    while (g_run.load()) {
        next += std::chrono::milliseconds(20);
        std::this_thread::sleep_until(next);
        const uint64_t now = GetTickCount64();
        const int16_t *use = nullptr;
        if (fake) {
            for (int i = 0; i < kFrame; ++i, ++fakeT) {
                const float t = static_cast<float>(fakeT) / kRate;
                const float pitch = (fakeT / (kRate * 2 / 5)) % 2 ? 330.f : 220.f;
                const float env = std::fabs(std::sin(3.14159265f * 3.f * t));
                frame[i] = static_cast<int16_t>(9000.f * env * std::sin(6.2831853f * pitch * t));
            }
            use = frame;
        }
        if (!pump(*core, use, now, sink)) ++dropped;
        if (now - statAt >= 10000) {
            statAt = now;
            std::snprintf(line, sizeof line, "voice: speakers: queue %zu to %zu (now %zu), wrote %u frames, %u short writes, %u dropped",
                          qMin == ~size_t(0) ? 0 : qMin, qMax, qNow, wrote, refused, dropped);
            log(line);
            qMin = ~size_t(0);
            qMax = 0;
        }
    }
    if (micThread.joinable()) micThread.join();
    g_audio.stream_close(g_audio.ctx, stream);
}

std::string run(const char *cmd) {
    std::string out;
    FILE *p = popen(cmd, "r");
    if (!p) return out;
    char buf[512];
    while (std::fgets(buf, sizeof buf, p)) out += buf;
    pclose(p);
    return out;
}

}  // namespace

void voiceLinuxConfigure(const pengvin_audio_api_t &audio, bool present) {
    g_audio = audio;
    g_haveAudio = present && audio.stream_open && audio.stream_write && audio.stream_queued && audio.stream_close;
}

std::vector<Device> devices(bool microphones) {
    std::vector<Device> list;
    if (!microphones) return list;
    std::string def = run("pactl get-default-source 2>/dev/null");
    while (!def.empty() && (def.back() == '\n' || def.back() == '\r')) def.pop_back();
    const std::string all = run("pactl list sources 2>/dev/null");
    Device cur;
    size_t pos = 0;
    while (pos < all.size()) {
        size_t eol = all.find('\n', pos);
        if (eol == std::string::npos) eol = all.size();
        std::string l = all.substr(pos, eol - pos);
        pos = eol + 1;
        const size_t a = l.find_first_not_of(" \t");
        if (a == std::string::npos) continue;
        l = l.substr(a);
        if (l.rfind("Name: ", 0) == 0) {
            if (!cur.id.empty() && cur.id.find(".monitor") == std::string::npos) list.push_back(cur);
            cur = Device{};
            cur.id = l.substr(6);
            cur.name = cur.id;
            cur.isDefault = cur.id == def;
        } else if (l.rfind("Description: ", 0) == 0 && !cur.id.empty()) {
            cur.name = l.substr(13);
        }
    }
    if (!cur.id.empty() && cur.id.find(".monitor") == std::string::npos) list.push_back(cur);
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].isDefault && i) std::swap(list[0], list[i]);
    return list;
}

bool startDevices(Core &core, void (*log)(const char *)) {
    if (!g_haveAudio) {
        log("voice: this PengVIn has no audio streams: voice is off");
        return false;
    }
    if (g_run.load()) return true;
    // A device-open failure ends the worker, but does not make its std::thread unjoinable.
    if (g_thread.joinable()) g_thread.join();
    g_run = true;
    g_core = &core;
    g_log = log;
    g_thread = std::thread(loop, &core, log);
    return true;
}

void stopDevices() {
    g_run = false;
    if (g_thread.joinable()) g_thread.join();
    g_core = nullptr;
    g_log = nullptr;
}

void restartDevices() {
    Core* core = g_core;
    auto log = g_log;
    if (!core) return;
    stopDevices();
    startDevices(*core, log);
}

}  // namespace voice
