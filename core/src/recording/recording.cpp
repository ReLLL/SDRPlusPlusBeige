#include "recording.h"
#include "writer.h"
#include <audio/rewind.h>
#include <iq_replay/replay.h>
#include <signal_path/signal_path.h>
#include <gui/gui.h>
#include <core.h>
#include <http_debug_server.h>
#include "../../../decoder_modules/radio/src/radio_interface.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <sstream>
#ifdef __APPLE__
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace beige::recording {
namespace {
std::shared_ptr<Writer> writer;
struct Target {
    Mode mode;
    std::string receiver;
    void* key;
    void* vfo;
    uint32_t rate;
    std::shared_ptr<Writer> writer;
};
std::shared_ptr<const Target> target;
std::atomic<bool> blocked{false};
std::unique_ptr<dsp::stream<dsp::complex_t>> iq;
std::thread iqReader;
State current;
std::mutex stateMutex;
bool initialized = false;

void initialize() {
    if (initialized) return;
    initialized = true;
    using namespace httpdebug::procfs;
    registerEndpoint("/recording/status", [] {
        const auto s = state();
        return json{{"active", s.active}, {"finishing", s.finishing}, {"mode", int(s.mode)},
            {"receiver", s.receiver}, {"rate", s.rate}, {"frames", s.frames}, {"segments", s.segments},
            {"path", s.path}, {"error", s.error}, {"blocked", blocked.load()}}.dump();
    }, nullptr, Type::String);
    registerEndpoint("/recording/start", [] { return "audio or spectrum"; }, [](const std::string& value) {
        if (value == "audio" || value == "spectrum") start(value == "audio" ? Mode::Audio : Mode::Spectrum, gui::waterfall.selectedVFO);
    }, Type::String);
    registerEndpoint("/recording/stop", [] { return active() ? "false" : "true"; }, [](const std::string&) { stop(); }, Type::Bool);
}
}
bool active() { return bool(std::atomic_load(&target)); }
bool allow(Change change, const std::string& receiver) {
    const auto t = std::atomic_load(&target);
    if (!t) return true;
    const bool audio = t->mode == Mode::Audio && (receiver.empty() || receiver == t->receiver);
    const bool denied = change == Change::Spectrum || (audio && (change == Change::Frequency
        || change == Change::Position || change == Change::Receiver || change == Change::AudioFormat));
    if (denied) blocked = true;
    return !denied;
}
bool allowVFO(const void* vfo, Change change) {
    const auto t = std::atomic_load(&target);
    return !t || vfo != t->vfo || allow(change);
}
bool takeBlocked() { return blocked.exchange(false); }
State state() {
    State result;
    { std::lock_guard<std::mutex> lock(stateMutex); result = current; }
    result.active = active();
    const auto w = std::atomic_load(&writer);
    if (w) {
        const auto s = w->state();
        result.finishing = !result.active && !s.done;
        result.frames = s.frames; result.path = s.path; result.error = s.error; result.segments = s.segments;
    }
    return result;
}
void captureAudio(void* key, const dsp::stereo_t* data, size_t count, int rate) {
    const auto t = std::atomic_load(&target);
    if (!t || t->mode != Mode::Audio || t->key != key) return;
    if (uint32_t(rate) != t->rate) { t->writer->fail("Audio recording stopped because the audio sample rate changed."); return; }
    t->writer->push(data, count);
}
void interrupt(const std::string& reason) {
    const auto t = std::atomic_load(&target);
    if (t) t->writer->fail(reason);
    std::atomic_store(&target, std::shared_ptr<const Target>{});
}
void audioChanged(void* key, const std::string& reason) {
    const auto t = std::atomic_load(&target);
    if (t && t->mode == Mode::Audio && (!key || t->key == key)) interrupt(reason);
}
void stop() {
    const auto w = std::atomic_load(&writer);
    if (w) w->finish();
    std::atomic_store(&target, std::shared_ptr<const Target>{});
    if (iq) {
        sigpath::iqFrontEnd.unbindIQStream(iq.get());
        iq->stopReader();
        if (iqReader.joinable()) iqReader.join();
        iq.reset();
    }
}
void tick() {
    initialize();
    const auto w = std::atomic_load(&writer);
    if (!w) return;
    const auto s = w->state();
    if (!s.accepting && (active() || iq)) stop();
    if (s.done) {
        auto final = state(); final.active = final.finishing = false;
        { std::lock_guard<std::mutex> lock(stateMutex); current = final; }
        w->join(); std::atomic_store(&writer, std::shared_ptr<Writer>{});
    }
}
bool start(Mode requested, const std::string& receiver) {
    initialize(); tick();
    if (active() || std::atomic_load(&writer)) return false;
    std::lock_guard<std::mutex> lock(stateMutex);
    const auto attempt = current.attempt + 1;
    current = {}; current.mode = requested; current.receiver = receiver;
    current.attempt = attempt;
    if (requested != Mode::Audio && requested != Mode::Spectrum) return false;
    if (requested == Mode::Spectrum && !gui::mainWindow.isPlaying()) {
        current.error = "Start reception before recording the full spectrum."; return false;
    }
    void* key = nullptr;
    double rate = sigpath::iqFrontEnd.getSampleRate();
    double frequency = gui::waterfall.getCenterFrequency();
    if (requested == Mode::Audio) {
        const auto it = sigpath::sinkManager.streams.find(receiver);
        if (it == sigpath::sinkManager.streams.end()) { current.error = "Select an audio receiver before recording."; return false; }
        key = it->second; rate = sigpath::sinkManager.getStreamSampleRate(receiver);
        int demod = -1;
        if (core::modComManager.interfaceExists(receiver) && core::modComManager.getModuleName(receiver) == "radio")
            core::modComManager.callInterface(receiver, RADIO_IFACE_CMD_GET_MODE, nullptr, &demod);
        const auto history = rewind::state(); const auto replay = iqreplay::state();
        if (demod == RADIO_IFACE_MODE_RAW || rate < 8000 || rate > 192000) {
            current.error = "Select an audio modulation (not RAW) before recording audio."; return false;
        }
        if (history.paused || (!gui::mainWindow.isPlaying() && !replay.replaying && history.live)) {
            current.error = "Start reception or resume replay before recording audio."; return false;
        }
        frequency += sigpath::vfoManager.getOffset(receiver);
        if (replay.replaying && replay.receiver == receiver && history.live) frequency = replay.frequency;
    }
    if (!std::isfinite(rate) || rate < 1 || rate > 100000000 || !std::isfinite(frequency)) {
        current.error = "The current sample rate or frequency cannot be recorded."; return false;
    }
    current.rate = uint32_t(std::llround(rate));
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    std::ostringstream name;
    name << (requested == Mode::Spectrum ? "baseband_" : "audio_") << std::fixed << std::setprecision(0)
         << frequency << "Hz_" << std::put_time(&utc, "%Y%m%dT%H%M%SZ") << '_'
         << std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();
    try {
        WriterOptions options;
        options.directory = std::filesystem::path(core::getRoot()) / "recordings";
        options.basename = name.str(); options.rate = current.rate;
        auto w = std::make_shared<Writer>(options);
        std::atomic_store(&writer, w);
        const auto vfo = gui::waterfall.vfos.find(receiver);
        void* vfoKey = requested == Mode::Audio && vfo != gui::waterfall.vfos.end() ? vfo->second : nullptr;
        std::atomic_store(&target, std::make_shared<const Target>(Target{requested, receiver, key, vfoKey, current.rate, w}));
        if (requested == Mode::Spectrum) {
            iq = std::make_unique<dsp::stream<dsp::complex_t>>();
            auto* input = iq.get();
            iqReader = std::thread([input, w] {
                while (true) {
                    const int count = input->read();
                    if (count < 0) break;
                    w->push(input->readBuf, size_t(count)); input->flush();
                }
            });
            sigpath::iqFrontEnd.bindIQStream(input);
        }
        return true;
    } catch (const std::exception& error) {
        std::atomic_store(&target, std::shared_ptr<const Target>{});
        if (iq) { iq->stopReader(); if (iqReader.joinable()) iqReader.join(); iq.reset(); }
        const auto w = std::atomic_load(&writer);
        if (w) w->fail(error.what());
        current.error = error.what(); return false;
    }
}
void shutdown() { stop(); const auto w = std::atomic_load(&writer); if (w) w->join(); tick(); }
void reveal() {
#ifdef __APPLE__
    const auto path = state().path;
    if (path.empty()) return;
    char* args[]{const_cast<char*>("open"), const_cast<char*>("-R"), const_cast<char*>(path.c_str()), nullptr};
    pid_t pid;
    if (posix_spawn(&pid, "/usr/bin/open", nullptr, nullptr, args, environ) == 0)
        std::thread([pid] { waitpid(pid, nullptr, 0); }).detach();
#endif
}
}
