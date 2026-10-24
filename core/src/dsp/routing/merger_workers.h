#pragma once
#include <dsp/stream.h>
#include <atomic>
#include <functional>

// Keep worker ownership outside exported Merger/SecondaryStream object layouts.
namespace dsp::routing::merger_workers {
void start(void* owner, untyped_stream* input, std::function<void(const std::atomic<bool>&)> run);
void stop(void* owner, untyped_stream* input = nullptr);
}
