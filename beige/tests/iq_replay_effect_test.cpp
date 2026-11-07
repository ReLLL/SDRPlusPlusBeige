#include <iq_replay/audio_effect.h>
#include <utils/flog.h>
#include <atomic>
#include <cassert>
#include <stdexcept>
#include <thread>

namespace flog {
std::string __toString__(const char* value) { return value; }
std::string formatString(const char* message, const std::vector<std::string>&) { return message; }
void __log__(Type, const char*, const std::vector<std::string>&) {}
}

using namespace beige::iqreplay;
struct Effect : AudioEffect {
    int calls = 0;
    void process(const dsp::stereo_t* in, int count, std::vector<dsp::stereo_t>& out) override {
        out.assign(in, in + count);
        for (auto& sample : out) sample.l += ++calls;
    }
};
struct Failing : AudioEffect {
    void process(const dsp::stereo_t*, int, std::vector<dsp::stereo_t>&) override { throw std::runtime_error("test"); }
};
int main() {
    int owner = 0, other = 0;
    dsp::stereo_t input{2, 3};
    std::vector<dsp::stereo_t> out;
    AudioEffectSession first("Radio", 4, 48000), second("Radio", 4, 48000), isolated("Other", 4, 48000);
    first.process(&input, 1, out); assert(out[0].l == 2 && out[0].r == 3);
    registerAudioEffect("Radio", &owner, [](int mode, int rate) {
        assert(mode == 4 && rate == 48000); return std::make_unique<Effect>();
    });
    first.process(&input, 1, out); assert(out[0].l == 3 && out[0].r == 3);
    first.process(&input, 1, out); assert(out[0].l == 4);
    second.process(&input, 1, out); assert(out[0].l == 3); // Fresh seek, independent history.
    isolated.process(&input, 1, out); assert(out[0].l == 2);
    removeAudioEffect("Radio", &other);
    first.process(&input, 1, out); assert(out[0].l == 5);
    removeAudioEffect("Radio", &owner);
    first.process(&input, 1, out); assert(out[0].l == 2);
    registerAudioEffect("Radio", &owner, [](int, int) { return std::make_unique<Failing>(); });
    for (int i = 0; i < 5; ++i) { first.process(&input, 1, out); assert(out[0].l == 2); }
    registerAudioEffect("Radio", &owner, [](int, int) -> std::unique_ptr<AudioEffect> { throw std::runtime_error("factory"); });
    first.process(&input, 1, out); assert(out[0].l == 2);
    registerAudioEffect("Radio", &owner, [](int, int) { return std::make_unique<Effect>(); });
    first.process(&input, 1, out); assert(out[0].l == 3); // Recovery after replacement.
    std::atomic<bool> done{false};
    std::thread worker([&] {
        while (!done) { first.process(&input, 1, out); assert(out.size() == 1 && out[0].r == 3); }
    });
    for (int i = 0; i < 1000; ++i) {
        registerAudioEffect("Radio", &owner, [](int, int) { return std::make_unique<Effect>(); });
        removeAudioEffect("Radio", &owner);
    }
    done = true; worker.join();
    first.process(&input, 1, out); assert(out[0].l == 2);
}
