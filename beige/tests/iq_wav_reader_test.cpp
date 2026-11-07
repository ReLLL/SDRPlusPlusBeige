#include "iq_wav_reader.h"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <vector>

int main() {
    const auto root = std::filesystem::temp_directory_path() / ("beige-iq-wav-"
        + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(root);
    auto make = [&](bool floating, unsigned channels, bool empty = false) {
        std::string data = "RIFF";
        auto u16 = [&](unsigned v) { data += char(v); data += char(v >> 8); };
        auto u32 = [&](unsigned v) { u16(v); u16(v >> 16); };
        u32(0); data += "WAVEJUNK"; u32(3); data += "odd"; data += char(0);
        data += "fmt "; u32(16); u16(floating ? 3 : 1); u16(channels); u32(800000);
        u32(800000 * channels * (floating ? 4 : 2)); u16(channels * (floating ? 4 : 2)); u16(floating ? 32 : 16);
        data += "fact"; u32(4); u32(2); data += "data"; u32(empty ? 0 : (floating ? 16 : 8));
        if (!empty) {
            if (floating) {
                const float samples[]{.2f, -.4f, 2.5f, -1.5f};
                data.append(reinterpret_cast<const char*>(samples), sizeof(samples));
            } else { u16(1); u16(2); u16(3); u16(4); }
        }
        data += "LIST"; u32(4); data += "tail";
        const unsigned length = data.size() - 8;
        for (int i = 0; i < 4; ++i) data[4 + i] = char(length >> (i * 8));
        return data;
    };
    const auto path = root / "baseband_7100000Hz.wav";
    auto save = [&](const std::string& data) { std::ofstream file(path, std::ios::binary); file.write(data.data(), data.size()); };
    for (bool floating : {false, true}) {
        save(make(floating, 2));
        beige::IQWavReader reader(path.string());
        assert(reader.float32() == floating && reader.getSampleRate() == 800000 && reader.getChannelCount() == 2);
        const size_t bytes = floating ? 16 : 8;
        std::vector<char> expected(bytes), output(bytes * 12 + 7);
        assert(reader.readSamples(expected.data(), expected.size()));
        assert(reader.readSamples(output.data(), output.size()));
        for (size_t i = 0; i < output.size(); ++i) assert(output[i] == expected[i % bytes]);
        reader.rewind();
        assert(reader.readSamples(output.data(), bytes));
        assert(std::memcmp(output.data(), expected.data(), bytes) == 0);
    }
    for (std::string bad : {make(false, 1), make(true, 2, true), std::string("RIFFbad"),
                           make(false, 2).substr(0, 50), std::string(44, '\0')}) {
        save(bad);
        bool rejected = false;
        try { beige::IQWavReader reader(path.string()); } catch (const std::runtime_error&) { rejected = true; }
        assert(rejected);
    }
    std::filesystem::remove_all(root);
}
