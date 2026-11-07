#include "replay_audio_nr.h"
#include <cassert>
#include <cmath>
#include <iostream>

char* sdrppResourcesDirectory = nullptr;
namespace sigpath { Event<bool> txState; }
namespace flog {
std::string __toString__(const char* value) { return value; }
std::string __toString__(int value) { return std::to_string(value); }
std::string formatString(const char* message, const std::vector<std::string>&) { return message; }
void __log__(Type, const char* message, const std::vector<std::string>&) { std::cerr << message << '\n'; }
}

int main(int argc, char** argv) {
    assert(argc == 3);
    sdrppResourcesDirectory = argv[1];
    auto classic = std::make_shared<dsp::AFNR_OMLSA_MCRA>();
    auto stats = std::make_shared<dsp::ReplayNRStats>();
#ifdef BEIGE_NEURAL_AUDIO
    auto voice = std::make_shared<dsp::NeuralVoiceNR>();
    voice->modelPath = argv[2];
#endif
    auto make = [&](int mode, int rate) {
        return std::make_unique<dsp::ReplayAudioNR>(mode, rate, classic, stats
#ifdef BEIGE_NEURAL_AUDIO
            , voice
#endif
        );
    };
    std::vector<dsp::stereo_t> output;
    for (int rate : {8000, 16000, 44100, 48000, 96000, 192000}) {
        auto effect = make(RADIO_IFACE_MODE_AM, rate);
        std::vector<dsp::stereo_t> input(rate * 2);
        for (size_t i = 0; i < input.size(); ++i) {
            const float v = .1f * std::sin(2 * 3.141592653589793 * 900 * i / rate);
            input[i] = {v, v * .5f};
        }
        classic->allowed = true;
        int offset = 0, step = 0;
        while (offset < int(input.size())) {
            const int chunk = (std::min)(int(input.size()) - offset, std::array<int,4>{1,317,1024,4096}[step++ % 4]);
            effect->process(input.data() + offset, chunk, output);
            assert(output.size() == size_t(chunk));
            for (auto sample : output) assert(std::isfinite(sample.l) && sample.l == sample.r);
            assert(stats->status == 1);
            offset += chunk;
        }
        classic->allowed = false;
        effect->process(input.data(), 317, output);
        for (int i = 0; i < 317; ++i) assert(output[i].l == input[i].l && output[i].r == input[i].r);
        assert(stats->method == 0);
#ifdef BEIGE_NEURAL_AUDIO
        voice->allowed = true;
        for (unsigned options : {0, 1, 2, 4, 7, 0}) {
            voice->clarityOptions = options;
            effect->process(input.data(), 4096, output);
            assert(output.size() == 4096 && stats->method == 2 && stats->status == 1);
            for (auto sample : output) assert(std::isfinite(sample.l) && sample.l == sample.r);
        }
        voice->allowed = false;
#endif
        // RAW keeps the checked preference but passes stereo unchanged.
        classic->allowed = true;
        effect = make(RADIO_IFACE_MODE_RAW, rate);
        effect->process(input.data(), 317, output);
        for (int i = 0; i < 317; ++i) assert(output[i].l == input[i].l && output[i].r == input[i].r);
        assert(stats->method == 0);
        classic->allowed = false;
    }
}
