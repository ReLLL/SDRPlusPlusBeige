#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>

namespace beige {
// Parse RIFF chunks instead of assuming a 44-byte header. Float WAV recordings
// can contain fact/JUNK/metadata chunks before their interleaved I/Q samples.
class IQWavReader {
public:
    explicit IQWavReader(const std::string& path) : file(path, std::ios::binary | std::ios::ate) {
        if (!file) throw std::runtime_error("Could not open the IQ WAV file.");
        const auto length = file.tellg();
        if (length < 12) throw std::runtime_error("The IQ WAV file is incomplete.");
        file.seekg(0);
        std::array<unsigned char, 16> bytes{};
        file.read(reinterpret_cast<char*>(bytes.data()), 12);
        if (std::memcmp(bytes.data(), "RIFF", 4) || std::memcmp(bytes.data() + 8, "WAVE", 4))
            throw std::runtime_error("This file is not a RIFF WAV recording.");
        const uint64_t end = uint64_t(u32(bytes.data() + 4)) + 8;
        if (end > uint64_t(length) || end < 12) throw std::runtime_error("The IQ WAV file is truncated.");
        bool format = false, data = false;
        uint64_t offset = 12;
        for (int chunk = 0; offset + 8 <= end && chunk < 4096; ++chunk) {
            file.seekg(std::streamoff(offset));
            file.read(reinterpret_cast<char*>(bytes.data()), 8);
            const uint32_t size = u32(bytes.data() + 4);
            if (!file || uint64_t(size) > end - offset - 8) throw std::runtime_error("The IQ WAV contains an incomplete chunk.");
            if (!std::memcmp(bytes.data(), "fmt ", 4)) {
                if (size < 16) throw std::runtime_error("The IQ WAV format is incomplete.");
                file.read(reinterpret_cast<char*>(bytes.data()), 16);
                codec = u16(bytes.data()); channels = u16(bytes.data() + 2); rate = u32(bytes.data() + 4);
                alignment = u16(bytes.data() + 12); bits = u16(bytes.data() + 14); format = true;
            } else if (!std::memcmp(bytes.data(), "data", 4) && !data) {
                dataOffset = offset + 8; dataBytes = size; data = true;
            }
            if (format && data) break;
            offset += 8 + uint64_t(size) + (size & 1);
        }
        if (!format || !data || !rate || rate > 100000000 || channels != 2
            || !((codec == 1 && bits == 16) || (codec == 3 && bits == 32))
            || alignment != channels * bits / 8 || dataBytes < alignment || dataBytes % alignment)
            throw std::runtime_error("IQ WAV must contain stereo PCM16 or IEEE Float32 samples with a valid sample rate.");
        rewind();
    }
    uint32_t getSampleRate() const { return rate; }
    uint16_t getBitDepth() const { return bits; }
    uint16_t getChannelCount() const { return channels; }
    bool float32() const { return codec == 3 && bits == 32; }
    bool isValid() const { return true; }
    void close() { file.close(); }
    void rewind() { file.clear(); file.seekg(std::streamoff(dataOffset)); position = 0; }
    bool readSamples(void* destination, size_t size) {
        auto* output = static_cast<char*>(destination);
        size_t copied = 0;
        while (copied < size) {
            if (position == dataBytes) rewind();
            const size_t count = (std::min)(size - copied, size_t(dataBytes - position));
            file.read(output + copied, std::streamsize(count));
            const size_t read = size_t(file.gcount());
            copied += read; position += read;
            if (read != count) { std::memset(output + copied, 0, size - copied); return false; }
        }
        return true;
    }
private:
    static uint16_t u16(const unsigned char* b) { return uint16_t(b[0]) | uint16_t(b[1]) << 8; }
    static uint32_t u32(const unsigned char* b) { return uint32_t(u16(b)) | uint32_t(u16(b + 2)) << 16; }
    std::ifstream file;
    uint32_t rate = 0;
    uint16_t codec = 0, channels = 0, bits = 0, alignment = 0;
    uint64_t dataOffset = 0, dataBytes = 0, position = 0;
};
}
