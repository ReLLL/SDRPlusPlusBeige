#include "writer.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <stdexcept>

namespace beige::recording {
Writer::Writer(WriterOptions options) : options(std::move(options)) {
    if (!this->options.rate || this->options.rate > 100000000 || this->options.basename.empty()
        || this->options.basename.find_first_of("/\\") != std::string::npos
        || this->options.segmentBytes < 8 || this->options.segmentBytes > 0xFFFFFF00ULL)
        throw std::invalid_argument("Unsupported recording format");
    this->options.segmentBytes -= this->options.segmentBytes % 8;
    worker = std::thread([this] { run(); });
}
Writer::~Writer() { finish(); join(); }
void Writer::join() { if (worker.joinable()) worker.join(); }
WriterState Writer::state() const { std::lock_guard<std::mutex> lock(mutex); return status; }
void Writer::finish() {
    { std::lock_guard<std::mutex> lock(mutex); status.accepting = false; }
    ready.notify_one();
}
void Writer::fail(const std::string& error) {
    { std::lock_guard<std::mutex> lock(mutex); if (status.error.empty()) status.error = error; status.accepting = false; }
    ready.notify_one();
}
bool Writer::push(const void* frames, size_t count) {
    if (!count) return true;
    std::lock_guard<std::mutex> lock(mutex);
    if (!status.accepting) return false;
    if (count > options.queueBytes / 8 || count * 8 > options.queueBytes - status.queuedBytes) {
        status.error = "Recording stopped: disk writing could not keep up. The saved file contains audio/IQ up to that point.";
        status.accepting = false; ready.notify_one(); return false;
    }
    try {
        queue.emplace_back(count);
        std::memcpy(queue.back().data(), frames, count * 8);
        status.queuedBytes += count * 8;
    } catch (const std::exception&) {
        status.error = "Recording stopped: not enough memory for the write queue.";
        status.accepting = false; ready.notify_one(); return false;
    }
    ready.notify_one(); return true;
}
void Writer::checkSpace() {
    if (std::filesystem::space(options.directory).available < options.reserveBytes)
        throw std::runtime_error("Recording stopped: disk space is low. Free some space before recording again.");
}
void Writer::header() {
    file.seekp(0);
    auto u16 = [&](uint16_t v) { char b[]{char(v), char(v >> 8)}; file.write(b, 2); };
    auto u32 = [&](uint32_t v) { char b[]{char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; file.write(b, 4); };
    const uint32_t bytes = uint32_t(segmentFrames * 8);
    file.write("RIFF", 4); u32(48 + bytes); file.write("WAVEfmt ", 8); u32(16);
    u16(3); u16(2); u32(options.rate); u32(options.rate * 8); u16(8); u16(32);
    file.write("fact", 4); u32(4); u32(uint32_t(segmentFrames)); file.write("data", 4); u32(bytes);
}
void Writer::open() {
    std::filesystem::create_directories(options.directory);
    checkSpace();
    unsigned index;
    { std::lock_guard<std::mutex> lock(mutex); index = status.segments + 1; }
    const auto path = options.directory / (options.basename + "_" + std::to_string(index) + ".wav");
    if (std::filesystem::exists(path)) throw std::runtime_error("A recording file already exists. Start a new recording.");
    file.open(path, std::ios::binary | std::ios::out | std::ios::in | std::ios::trunc);
    if (!file) throw std::runtime_error("Could not create the recording. Check the recordings folder and free space.");
    segmentFrames = 0; header();
    if (!file) throw std::runtime_error("Could not write the recording header.");
    { std::lock_guard<std::mutex> lock(mutex); status.path = path.string(); ++status.segments; }
}
void Writer::close() {
    if (!file.is_open()) return;
    // Recover a partial file after an I/O error when the filesystem permits it.
    file.clear(); header(); file.flush();
    const bool ok = bool(file);
    file.close();
    if (!ok) throw std::runtime_error("Could not finalize the recording. Check disk space and the saved file.");
}
void Writer::run() {
    try {
        open();
        auto checked = std::chrono::steady_clock::now();
        while (true) {
            std::vector<dsp::stereo_t> packet;
            {
                std::unique_lock<std::mutex> lock(mutex);
                ready.wait(lock, [&] { return !status.accepting || !queue.empty(); });
                if (queue.empty()) break;
                packet = std::move(queue.front()); queue.pop_front();
                status.queuedBytes -= packet.size() * 8;
            }
            if (std::chrono::steady_clock::now() - checked >= std::chrono::seconds(1)) {
                checkSpace(); checked = std::chrono::steady_clock::now();
                header(); file.seekp(0, std::ios::end); file.flush();
                if (!file) throw std::runtime_error("Recording stopped: could not update the recording file.");
            }
            size_t offset = 0;
            while (offset < packet.size()) {
                if (segmentFrames * 8 == options.segmentBytes) { close(); open(); }
                const size_t count = (std::min)(packet.size() - offset, size_t(options.segmentBytes / 8 - segmentFrames));
                file.write(reinterpret_cast<const char*>(packet.data() + offset), std::streamsize(count * 8));
                if (!file) throw std::runtime_error("Recording stopped: writing the file failed. Check the recordings folder and disk space.");
                segmentFrames += count; offset += count;
                { std::lock_guard<std::mutex> lock(mutex); status.frames += count; }
            }
        }
        close();
    } catch (const std::exception& error) {
        fail(error.what());
        try { close(); } catch (const std::exception&) {}
    }
    { std::lock_guard<std::mutex> lock(mutex); queue.clear(); status.queuedBytes = 0; status.accepting = false; status.done = true; }
}
}
