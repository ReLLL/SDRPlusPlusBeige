#include <gui/widgets/waterfall.h>
#include <cassert>
#include <thread>

int main() {
    // A real WaterFall before its first usable GUI resize has a one-pixel
    // placeholder framebuffer. FFT acquisition must not paint a 600-pixel row.
    ImGui::WaterFall waterfall;
    waterfall.setRawFFTSize(128);
    for (int frame = 0; frame < 20; ++frame) {
        float* buffer = waterfall.getFFTBuffer();
        assert(buffer);
        for (int i = 0; i < 128; ++i) buffer[i] = -60;
        waterfall.pushFFT();
    }
    // Also proves pushFFT released the acquisition mutex for another thread.
    std::thread other([&] {
        auto* buffer = waterfall.getFFTBuffer();
        assert(buffer); waterfall.pushFFT();
    });
    other.join();
}
