#pragma once
#include <dsp/types.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace beige::iqreplay {
// Listening-only effects: every replay session owns independent DSP history.
class AudioEffect {
public:
    virtual ~AudioEffect() = default;
    virtual void process(const dsp::stereo_t* input, int count, std::vector<dsp::stereo_t>& output) = 0;
};
using AudioEffectFactory = std::function<std::unique_ptr<AudioEffect>(int mode, int rate)>;
void registerAudioEffect(const std::string& receiver, void* owner, AudioEffectFactory factory);
void removeAudioEffect(const std::string& receiver, void* owner);

class AudioEffectSession {
public:
    AudioEffectSession(std::string receiver, int mode, int rate);
    void process(const dsp::stereo_t* input, int count, std::vector<dsp::stereo_t>& output);
private:
    std::string receiver;
    int mode, rate;
    uint64_t revision = 0;
    bool failed = false;
    std::unique_ptr<AudioEffect> effect;
};
}
