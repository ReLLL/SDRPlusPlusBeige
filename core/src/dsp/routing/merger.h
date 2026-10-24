#pragma once
#include "../sink.h"
#include "merger_workers.h"
#include "core.h"
#include <atomic>
#include <utils/flog.h>
#include <ctm.h>

// Merge inputs by priority. Reader workers must retire before their owner/input.
namespace dsp::routing {
    template <class T>
    class Merger : public Sink<T> {
        using base_type = Sink<T>;
        dsp::stream<T> out;
    public:
        Merger() {
            this->registerOutput(&out);
            out.origin = "merger.out";
            running = true;
        }

        virtual ~Merger() {
            if (base_type::_block_init) { unbindAll(); }
        }

        dsp::stream<T>* getOutput() { return &out; }

        // Imported plugins carry private copies of the old virtual methods.
        // Host stream control must explicitly use the current implementation.
        void startManaged() {
            std::lock_guard<std::recursive_mutex> lock(base_type::ctrlMtx);
            assert(base_type::_block_init);
            if (base_type::running) { return; }
            base_type::running = true;
            Merger::doStart();
        }

        void stopManaged() {
            std::lock_guard<std::recursive_mutex> lock(base_type::ctrlMtx);
            if (!base_type::_block_init || !base_type::running) { return; }
            Merger::doStop();
            base_type::running = false;
        }

        void bindStream(int priority, stream<T>* input) {
            std::lock_guard<std::recursive_mutex> lock(base_type::ctrlMtx);
            if (!base_type::_block_init) { base_type::init(nullptr); }
            std::lock_guard<std::mutex> streamsLock(streamMtx);
            for (const auto& s : secondaryStreams) {
                if (s->astream == input) { throw std::runtime_error("Tried to bind a stream that is already bound"); }
            }
            auto s = std::make_shared<SecondaryStream<T>>();
            s->priority = priority;
            s->astream = input;
            s->receivedData.reserve(maxQueuedSamples);
            secondaryStreams.push_back(s);
            input->clearReadStop();
            startReader(s);
        }

        void doStart() override {
            {
                std::lock_guard<std::mutex> lock(dataReadyMutex);
                running = true;
                proceedWithoutWait = true;
            }
            {
                std::lock_guard<std::mutex> lock(streamMtx);
                for (const auto& s : secondaryStreams) {
                    s->astream->clearReadStop();
                    startReader(s);
                }
            }
            base_type::workerThread = std::thread([this] {
                while (Merger::run() >= 0) {}
            });
        }

        void doStop() override {
            {
                std::lock_guard<std::mutex> lock(dataReadyMutex);
                running = false;
            }
            dataReady.notify_all();
            merger_workers::stop(this);
            base_type::doStop();
            std::lock_guard<std::mutex> lock(streamMtx);
            for (const auto& s : secondaryStreams) { s->astream->clearReadStop(); }
        }

        void unbindStream(stream<T>* input) {
            std::lock_guard<std::recursive_mutex> lock(base_type::ctrlMtx);
            merger_workers::stop(this, input);
            std::lock_guard<std::mutex> streamsLock(streamMtx);
            for (auto it = secondaryStreams.begin(); it != secondaryStreams.end(); ++it) {
                if ((*it)->astream == input) {
                    secondaryStreams.erase(it);
                    input->clearReadStop();
                    return;
                }
            }
        }

        void unbindAll() {
            std::lock_guard<std::recursive_mutex> lock(base_type::ctrlMtx);
            stopManaged();
            // stop() is inert if the processing block never started.
            merger_workers::stop(this);
            std::lock_guard<std::mutex> streamsLock(streamMtx);
            for (const auto& s : secondaryStreams) { s->astream->clearReadStop(); }
            secondaryStreams.clear();
        }

        // Preserve the order and types of every existing public/private field.
        bool proceedWithoutWait = false;
        int SWITCH_DELAY = 100;
        int lastSeenBestPriority = 0;
        long long lastSeenBestTime = 0;
        bool running;

        int run() override {
            SetThreadName("merger.run");
            {
                std::unique_lock<std::mutex> lock(dataReadyMutex);
                dataReady.wait(lock, [this] { return proceedWithoutWait || !running; });
                if (!running) { return -1; }
                proceedWithoutWait = false;
            }
            std::lock_guard<std::mutex> streamsLock(streamMtx);
            std::shared_ptr<SecondaryStream<T>> best;
            const auto now = currentTimeMillis();
            for (const auto& s : secondaryStreams) {
                std::lock_guard<std::mutex> lock(s->dataLock);
                if (s->receivedData.empty()) { continue; }
                if (now - lastSeenBestTime < SWITCH_DELAY && s->priority > lastSeenBestPriority) { continue; }
                if (!best || s->priority < best->priority) { best = s; }
            }
            if (!best) { return 1; }
            lastSeenBestPriority = best->priority;
            lastSeenBestTime = now;
            for (const auto& s : secondaryStreams) {
                std::lock_guard<std::mutex> lock(s->dataLock);
                if (s == best) {
                    const int count = (std::min)(s->receivedData.size(), std::size_t(1024));
                    std::copy_n(s->receivedData.begin(), count, out.writeBuf);
                    if (!out.swap(count)) { return -1; }
                    s->receivedData.erase(s->receivedData.begin(), s->receivedData.begin() + count);
                    if (!s->receivedData.empty()) {
                        std::lock_guard<std::mutex> wake(dataReadyMutex);
                        proceedWithoutWait = true;
                    }
                }
                else { s->receivedData.clear(); }
            }
            return 1;
        }

        template<class TT>
        struct SecondaryStream {
            SecondaryStream() : receivedData(), dataLock() {
                priority = 0;
                astream = nullptr;
            }
            stream<T>* astream;
            int priority;
            std::vector<TT> receivedData;
            std::mutex dataLock;
        };

        std::vector<std::shared_ptr<SecondaryStream<T>>> secondaryStreams;
        std::condition_variable dataReady;
        std::mutex dataReadyMutex;
        std::mutex streamMtx;

    private:
        static constexpr std::size_t maxQueuedSamples = 65536;
        void startReader(const std::shared_ptr<SecondaryStream<T>>& s) {
            merger_workers::start(this, s->astream, [this, s](const std::atomic<bool>& stopping) {
                SetThreadName("merger.rd");
                while (!stopping) {
                    const int count = s->astream->read();
                    if (count < 0) { break; }
                    if (stopping) { s->astream->flush(); break; }
                    {
                        std::lock_guard<std::mutex> lock(s->dataLock);
                        const std::size_t keep = (std::min)(std::size_t(count), maxQueuedSamples);
                        const std::size_t old = (std::min)(s->receivedData.size(), maxQueuedSamples - keep);
                        if (old < s->receivedData.size()) {
                            s->receivedData.erase(s->receivedData.begin(), s->receivedData.end() - old);
                        }
                        s->receivedData.insert(s->receivedData.end(), s->astream->readBuf + count - keep, s->astream->readBuf + count);
                    }
                    s->astream->flush();
                    {
                        std::lock_guard<std::mutex> lock(dataReadyMutex);
                        proceedWithoutWait = true;
                    }
                    dataReady.notify_one();
                }
            });
        }
    };
}
