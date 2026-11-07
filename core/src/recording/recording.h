#pragma once
#include <dsp/types.h>
#include <string>

namespace beige::recording {
enum class Mode { None, Audio, Spectrum };
enum class Change { Frequency, Position, Spectrum, Receiver, AudioFormat };
struct State {
    Mode mode = Mode::None;
    bool active = false, finishing = false;
    uint32_t rate = 0;
    uint64_t frames = 0;
    uint64_t attempt = 0;
    unsigned segments = 0;
    std::string receiver, path, error;
};
bool start(Mode mode, const std::string& receiver);
void stop();
void tick();
void shutdown();
State state();
bool active();
bool allow(Change change, const std::string& receiver = "");
bool allowVFO(const void* vfo, Change change = Change::Frequency);
void interrupt(const std::string& reason);
void audioChanged(void* key, const std::string& reason);
void captureAudio(void* key, const dsp::stereo_t* data, size_t count, int rate);
void drawButton(const std::string& receiver);
void drawDialog();
bool takeBlocked();
void reveal();
}
