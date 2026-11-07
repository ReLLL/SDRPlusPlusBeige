#include <recording/writer.h>
#include <cassert>
#include <chrono>
#include <cstring>
#include <fstream>
#include <limits>

using namespace beige::recording;
static uint32_t u32(const std::vector<char>& data, int offset) {
    uint32_t result = 0;
    for (int i = 0; i < 4; ++i) result |= uint32_t(uint8_t(data[offset + i])) << (8 * i);
    return result;
}
int main() {
    const auto root = std::filesystem::temp_directory_path() / ("beige-record-writer-"
        + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(root);
    WriterOptions options; options.directory = root; options.basename = "baseband_7100000Hz";
    options.reserveBytes = 0; options.segmentBytes = 80;
    std::vector<dsp::stereo_t> input(23);
    for (int i = 0; i < 23; ++i) input[i] = {float(i) / 4, -float(i) / 8};
    {
        Writer writer(options);
        assert(writer.push(input.data(), input.size()));
        writer.finish(); writer.join();
        const auto s = writer.state();
        assert(s.done && !s.accepting && s.error.empty() && s.frames == 23 && s.segments == 3 && !s.queuedBytes);
        assert(!writer.push(input.data(), 1));
    }
    std::vector<dsp::stereo_t> decoded;
    for (int part = 1; part <= 3; ++part) {
        std::ifstream file(root / (options.basename + "_" + std::to_string(part) + ".wav"), std::ios::binary | std::ios::ate);
        std::vector<char> bytes(size_t(file.tellg())); file.seekg(0); file.read(bytes.data(), bytes.size());
        assert(std::memcmp(bytes.data(), "RIFF", 4) == 0 && u32(bytes, 4) == bytes.size() - 8);
        assert(u32(bytes, 24) == 48000 && u32(bytes, 40) == 4 && u32(bytes, 52) == bytes.size() - 56);
        assert(uint8_t(bytes[20]) == 3 && uint8_t(bytes[22]) == 2 && uint8_t(bytes[34]) == 32);
        const auto old = decoded.size(); decoded.resize(old + (bytes.size() - 56) / 8);
        std::memcpy(decoded.data() + old, bytes.data() + 56, bytes.size() - 56);
    }
    assert(decoded.size() == input.size() && std::memcmp(input.data(), decoded.data(), input.size() * 8) == 0);
    options.basename = "overflow"; options.queueBytes = 8;
    {
        Writer writer(options);
        assert(!writer.push(input.data(), 2)); writer.join();
        assert(writer.state().done && !writer.state().error.empty() && writer.state().frames == 0);
    }
    options.basename = "disk-full"; options.reserveBytes = std::numeric_limits<uint64_t>::max();
    {
        Writer writer(options); writer.finish(); writer.join();
        assert(writer.state().done && !writer.state().error.empty() && writer.state().path.empty());
    }
    options.reserveBytes = 0; options.directory = root / "not-a-folder";
    std::ofstream(options.directory).put('x');
    {
        Writer writer(options); writer.finish(); writer.join();
        assert(writer.state().done && !writer.state().error.empty());
    }
    options.directory = root; options.basename = "../bad";
    bool rejected = false;
    try { Writer writer(options); } catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
    std::filesystem::remove_all(root);
}
