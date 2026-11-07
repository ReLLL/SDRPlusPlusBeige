#pragma once
#include <iq_replay/audio_effect.h>
#include "af_nr.h"
#include "audio_resampler.h"
#include <radio_interface.h>
#include <deque>
#ifdef BEIGE_NEURAL_AUDIO
#include "neural_audio.h"
#endif

namespace dsp {
struct ReplayNRStats {
    std::atomic<int> method{0}, status{0}; // 0 bypass, 1 NR2, 2 neural
    std::atomic<uint64_t> inputFrames{0}, outputFrames{0};
    std::atomic<float> scaling{1}, cpu{-1};
    std::atomic<bool> appleFFT{false};
};

class ReplayAudioNR : public beige::iqreplay::AudioEffect {
public:
    ReplayAudioNR(int mode, int rate, std::shared_ptr<AFNR_OMLSA_MCRA> classic,
        std::shared_ptr<ReplayNRStats> stats
#ifdef BEIGE_NEURAL_AUDIO
        , std::shared_ptr<NeuralVoiceNR> voice
#endif
        ) : mode(mode), rate(rate), classic(std::move(classic)), stats(std::move(stats))
#ifdef BEIGE_NEURAL_AUDIO
        , voice(std::move(voice))
#endif
        {}

    void process(const stereo_t* input, int count, std::vector<stereo_t>& output) override {
        try { processAudio(input, count, output); }
        catch (...) { stats->status = -1; stats->cpu = -1; throw; }
    }
private:
    void processAudio(const stereo_t* input, int count, std::vector<stereo_t>& output) {
        int method = mode != RADIO_IFACE_MODE_RAW && classic->allowed ? 1 : 0;
#ifdef BEIGE_NEURAL_AUDIO
        const bool voiceMode = mode == RADIO_IFACE_MODE_USB || mode == RADIO_IFACE_MODE_LSB
            || mode == RADIO_IFACE_MODE_AM || mode == RADIO_IFACE_MODE_DSB || mode == RADIO_IFACE_MODE_NFM;
        if (voice->allowed && voiceMode) method = 2;
#endif
        if (method != previous) {
            nr2.reset();
#ifdef BEIGE_NEURAL_AUDIO
            neural.reset();
#endif
            previous = method;
            stats->status = 0; stats->cpu = -1; stats->scaling = 1;
        }
        stats->method = method;
        output.clear();
        if (method == 0) output.assign(input, input + count);
        else if (method == 1) {
            if (!nr2) {
                nr2 = std::make_unique<AFNR_OMLSA_MCRA>();
                nr2->allowed = true;
                nr2->omlsa_mcra.setSampleRate(48000);
                const int block = nr2->omlsa_mcra.blockSize();
                scratch.resize(size_t(block) * 4 + 1024);
                pending.clear(); pending.reserve(1024);
                // OM-LSA emits bursts. Fixed-rate output with bounded startup
                // padding prevents gaps in the paced replay listening queue.
                queued.assign(size_t(std::ceil(double(block + 2048) * rate / 48000)), stereo_t{});
                if (rate != 48000) { down.configure(rate, 48000); up.configure(48000, rate); }
                meter.reset();
            }
            const auto start = AudioCpuMeter::now();
            auto flush = [&] {
                if (pending.empty()) return;
                int written = 0;
                nr2->process(pending.data(), int(pending.size()), scratch.data(), written);
                for (int i = 0; i < written; ++i) {
                    if (rate == 48000) queued.push_back(scratch[i]);
                    else up.push(scratch[i], [&](stereo_t value) { queued.push_back(value); });
                }
                pending.clear();
            };
            for (int i = 0; i < count; ++i) {
                auto append = [&](stereo_t value) { pending.push_back(value); if (pending.size() == 1024) flush(); };
                if (rate == 48000) append(input[i]);
                else down.push(input[i], append);
            }
            flush();
            if (queued.size() > size_t(rate) || queued.size() < size_t(count))
                throw std::runtime_error("Replay NR2 audio queue lost synchronization");
            output.reserve(size_t(count));
            for (int i = 0; i < count; ++i) { output.push_back(queued.front()); queued.pop_front(); }
            meter.add(start, count, rate);
            stats->cpu = meter.percent.load(); stats->scaling = nr2->displayedScaling.load();
            stats->status = 1;
        }
#ifdef BEIGE_NEURAL_AUDIO
        else if (method == 2) {
            if (!neural) {
                neural = std::make_unique<NeuralVoiceNR>();
                neural->modelPath = voice->modelPath;
                neural->sampleRate = rate;
                neural->allowed = true;
            }
            neural->clarityOptions = voice->clarityOptions.load();
            output.resize(size_t(count));
            neural->process(input, count, output.data());
            stats->cpu = neural->cpuMeter.percent.load(); stats->status = neural->status.load();
            stats->appleFFT = neural->appleFFT.load();
        }
#endif
        stats->inputFrames += count; stats->outputFrames += output.size();
    }
    int mode, rate, previous = -1;
    std::shared_ptr<AFNR_OMLSA_MCRA> classic;
    std::shared_ptr<ReplayNRStats> stats;
    std::unique_ptr<AFNR_OMLSA_MCRA> nr2;
    std::vector<stereo_t> pending, scratch;
    std::deque<stereo_t> queued;
    AudioResampler<stereo_t> down, up;
    AudioCpuMeter meter;
#ifdef BEIGE_NEURAL_AUDIO
    std::shared_ptr<NeuralVoiceNR> voice;
    std::unique_ptr<NeuralVoiceNR> neural;
#endif
};
}
