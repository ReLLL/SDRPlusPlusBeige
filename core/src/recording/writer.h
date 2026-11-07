#pragma once
#include <dsp/types.h>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace beige::recording {
struct WriterState {
    bool accepting = true, done = false;
    uint64_t frames = 0, queuedBytes = 0;
    unsigned segments = 0;
    std::string path, error;
};
struct WriterOptions {
    std::filesystem::path directory;
    std::string basename;
    uint32_t rate = 48000;
    uint64_t segmentBytes = 1024ULL * 1024 * 1024;
    uint64_t queueBytes = 32ULL * 1024 * 1024;
    uint64_t reserveBytes = 128ULL * 1024 * 1024;
};
// Stereo float32 WAV also stores complex IQ as I/Q channels. One writer thread
// owns every file operation; producers never wait for disk or an unbounded queue.
class Writer {
public:
    explicit Writer(WriterOptions options);
    ~Writer();
    bool push(const void* frames, size_t count);
    void finish();
    void fail(const std::string& error);
    WriterState state() const;
    void join();
private:
    WriterOptions options;
    mutable std::mutex mutex;
    std::condition_variable ready;
    WriterState status;
    std::deque<std::vector<dsp::stereo_t>> queue;
    std::thread worker;
    std::fstream file;
    uint64_t segmentFrames = 0;
    void run();
    void open();
    void close();
    void header();
    void checkSpace();
};
}
