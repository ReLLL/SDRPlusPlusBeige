#include "audio_effect.h"
#include <map>
#include <mutex>
#include <utils/flog.h>

namespace beige::iqreplay {
namespace {
struct Entry { void* owner; uint64_t revision; AudioEffectFactory factory; };
std::mutex mutex;
std::map<std::string, Entry> entries;
uint64_t sequence = 0;
}
void registerAudioEffect(const std::string& receiver, void* owner, AudioEffectFactory factory) {
    std::lock_guard<std::mutex> lock(mutex);
    entries[receiver] = {owner, ++sequence, std::move(factory)};
}
void removeAudioEffect(const std::string& receiver, void* owner) {
    std::lock_guard<std::mutex> lock(mutex);
    const auto it = entries.find(receiver);
    if (it != entries.end() && it->second.owner == owner) entries.erase(it);
}
AudioEffectSession::AudioEffectSession(std::string receiver, int mode, int rate)
    : receiver(std::move(receiver)), mode(mode), rate(rate) {}
void AudioEffectSession::process(const dsp::stereo_t* input, int count, std::vector<dsp::stereo_t>& output) {
    AudioEffectFactory factory;
    uint64_t next = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = entries.find(receiver);
        if (it != entries.end()) {
            next = it->second.revision;
            if (next != revision) factory = it->second.factory;
        }
    }
    try {
        if (next != revision) {
            effect.reset(); revision = next; failed = false;
            if (factory) effect = factory(mode, rate);
        }
        if (effect && !failed) { effect->process(input, count, output); return; }
    } catch (const std::exception& error) {
        failed = true;
        effect.reset();
        flog::warn("IQ replay audio effect failed; bypassing: {}", error.what());
    }
    output.assign(input, input + count);
}
}
