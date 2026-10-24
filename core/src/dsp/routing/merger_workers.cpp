#include "merger_workers.h"
#include <memory>
#include <thread>
#include <unordered_map>
#include <vector>

namespace dsp::routing::merger_workers {
namespace {
struct Reader {
    untyped_stream* input;
    std::atomic<bool> stopping{false};
    std::thread thread;
};
struct Registry {
    std::mutex mutex;
    std::unordered_map<void*, std::vector<std::shared_ptr<Reader>>> owners;
};
Registry& registry() { static Registry state; return state; }
}

void start(void* owner, untyped_stream* input, std::function<void(const std::atomic<bool>&)> run) {
    auto& state = registry();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto& readers = state.owners[owner];
    for (const auto& reader : readers) { if (reader->input == input) { return; } }
    auto reader = std::make_shared<Reader>();
    reader->input = input;
    reader->thread = std::thread([reader, run = std::move(run)] { run(reader->stopping); });
    readers.push_back(std::move(reader));
}

void stop(void* owner, untyped_stream* input) {
    std::vector<std::shared_ptr<Reader>> removed;
    auto& state = registry();
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        auto found = state.owners.find(owner);
        if (found == state.owners.end()) { return; }
        auto& readers = found->second;
        for (auto it = readers.begin(); it != readers.end();) {
            if (!input || (*it)->input == input) {
                (*it)->stopping = true;
                removed.push_back(std::move(*it));
                it = readers.erase(it);
            }
            else { ++it; }
        }
        if (readers.empty()) { state.owners.erase(found); }
    }
    for (const auto& reader : removed) { reader->input->stopReader(); }
    for (const auto& reader : removed) { if (reader->thread.joinable()) { reader->thread.join(); } }
}
}
