#include <dsp/routing/merger.h>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <thread>

using Merger = dsp::routing::Merger<dsp::stereo_t>;

// Hold a real reader inside read() until its owner explicitly stops it.
struct GatedStream : dsp::stream<dsp::stereo_t> {
    std::mutex mutex;
    std::condition_variable ready;
    bool entered = false, stopped = false, exited = false;
    int read() override {
        std::unique_lock<std::mutex> lock(mutex);
        entered = true; ready.notify_all();
        ready.wait(lock, [&] { return stopped; });
        exited = true;
        return -1;
    }
    void stopReader() override {
        std::lock_guard<std::mutex> lock(mutex);
        stopped = true; ready.notify_all();
    }
    void waitForReader() {
        std::unique_lock<std::mutex> lock(mutex);
        assert(ready.wait_for(lock, std::chrono::seconds(2), [&] { return entered; }));
    }
    void assertJoined() {
        std::lock_guard<std::mutex> lock(mutex);
        assert(stopped && exited);
    }
};

int run() {
    {
        GatedStream input;
        auto merger = new Merger;
        merger->bindStream(0, &input);
        input.waitForReader();
        delete merger; // DAB can own a bound merger which has never started.
        input.assertJoined();
    }
    {
        GatedStream input;
        Merger merger;
        merger.bindStream(0, &input);
        input.waitForReader();
        merger.unbindStream(&input);
        input.assertJoined(); // Safe to destroy/reuse the input as soon as unbind returns.
    }
    {
        dsp::stream<dsp::stereo_t> input;
        Merger merger;
        merger.bindStream(0, &input);
        for (int cycle = 0; cycle < 10; ++cycle) {
            merger.start();
            for (int i = 0; i < 64; ++i) { input.writeBuf[i] = {float(cycle), float(i)}; }
            assert(input.swap(64));
            const int count = merger.getOutput()->readFor(std::chrono::seconds(2));
            assert(count == 64);
            for (int i = 0; i < count; ++i) {
                assert(merger.getOutput()->readBuf[i].l == cycle && merger.getOutput()->readBuf[i].r == i);
            }
            merger.getOutput()->flush();
            merger.stop();
        }
        merger.unbindStream(&input);
    }
    return 0;
}

int main() { std::_Exit(run()); }
