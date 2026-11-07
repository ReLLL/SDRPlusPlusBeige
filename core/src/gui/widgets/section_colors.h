#pragma once
#include <imgui/imgui.h>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace beige::sectioncolors {
struct Colors {
    ImVec4 normal, hovered, active, text;
};

inline uint64_t hash(std::string_view title) {
    title = title.substr(0, title.find("##"));
    uint64_t value = 14695981039346656037ULL;
    for (unsigned char byte : title) { value ^= byte; value *= 1099511628211ULL; }
    value ^= value >> 33;
    value *= 0xff51afd7ed558ccdULL;
    value ^= value >> 33;
    value *= 0xc4ceb9fe1a85ec53ULL;
    return value ^ (value >> 33);
}

inline float luminance(const ImVec4& color) {
    const auto linear = [](float value) {
        return value <= .04045f ? value / 12.92f : std::pow((value + .055f) / 1.055f, 2.4f);
    };
    return .2126f * linear(color.x) + .7152f * linear(color.y) + .0722f * linear(color.z);
}

inline ImVec4 mix(const ImVec4& color, float destination, float amount) {
    return ImVec4(color.x + (destination - color.x) * amount,
        color.y + (destination - color.y) * amount, color.z + (destination - color.z) * amount, 1);
}

inline ImVec4 readable(const ImVec4& color, bool whiteText) {
    const auto sufficient = [whiteText](const ImVec4& value) {
        const float light = luminance(value);
        return whiteText ? light <= .178f : light >= .18f;
    };
    if (sufficient(color)) return color;
    float low = 0, high = 1;
    for (int i = 0; i < 12; ++i) {
        const float amount = (low + high) * .5f;
        if (sufficient(mix(color, whiteText ? 0.f : 1.f, amount))) high = amount;
        else low = amount;
    }
    return mix(color, whiteText ? 0.f : 1.f, high);
}

inline Colors fromHash(uint64_t value) {
    const float hue = float(value & 0xffffff) / 16777216.f;
    const float saturation = .62f + .30f * float((value >> 24) & 0xffff) / 65535.f;
    const float brightness = .58f + .42f * float((value >> 40) & 0xffff) / 65535.f;
    ImVec4 color(0, 0, 0, 1);
    ImGui::ColorConvertHSVtoRGB(hue, saturation, brightness, color.x, color.y, color.z);
    const bool whiteText = luminance(color) < .179f;
    return {readable(color, whiteText), readable(mix(color, 1, .12f), whiteText),
        readable(mix(color, 0, .12f), whiteText), whiteText ? ImVec4(1, 1, 1, 1) : ImVec4(0, 0, 0, 1)};
}

inline bool header(const char* title, const Colors& colors, bool enabled) {
    if (!enabled) return ImGui::CollapsingHeader(title);
    ImGui::PushStyleColor(ImGuiCol_Header, colors.normal);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, colors.hovered);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, colors.active);
    ImGui::PushStyleColor(ImGuiCol_Text, colors.text);
    const bool open = ImGui::CollapsingHeader(title);
    ImGui::PopStyleColor(4);
    return open;
}
}
