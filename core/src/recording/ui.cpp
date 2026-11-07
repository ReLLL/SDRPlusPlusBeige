#include "recording.h"
#include <imgui.h>
#include <gui/style.h>
#include <algorithm>

namespace beige::recording {
void drawButton(const std::string& receiver) {
    const auto s = state();
    if (s.finishing) ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, s.active ? ImVec4(.56f, .12f, .16f, 1) : ImVec4(.64f, .15f, .21f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(.76f, .20f, .26f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(.52f, .10f, .15f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, .97f, .97f, 1));
    if (ImGui::Button(s.active ? "Stop###record" : s.finishing ? "Saving###record" : "Record###record",
        ImVec2(65 * style::uiScale, 0))) {
        if (s.active) stop(); else ImGui::OpenPopup("record_choice");
    }
    ImGui::PopStyleColor(4);
    if (s.finishing) ImGui::EndDisabled();
    const auto button = ImGui::GetItemRectMin();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", s.active
        ? "Stop and save this recording."
        : "Record full-spectrum IQ or the current listening audio, including NR and replay.\nFiles are saved in Beige's recordings folder.");
    if (ImGui::IsPopupOpen("record_choice")) {
        const auto* viewport = ImGui::GetMainViewport();
        const float menuWidth = 210 * style::uiScale;
        const float x = std::clamp(button.x, viewport->WorkPos.x,
            (std::max)(viewport->WorkPos.x, viewport->WorkPos.x + viewport->WorkSize.x - menuWidth));
        ImGui::SetNextWindowPos(ImVec2(x, button.y - 4 * style::uiScale), ImGuiCond_Appearing, ImVec2(0, 1));
        ImGui::SetNextWindowSize(ImVec2(menuWidth, 0), ImGuiCond_Appearing);
    }
    if (ImGui::BeginPopup("record_choice")) {
        ImGui::TextDisabled("RECORD");
        if (ImGui::MenuItem("Full spectrum (IQ)")) start(Mode::Spectrum, receiver);
        if (ImGui::MenuItem("Current audio")) start(Mode::Audio, receiver);
        ImGui::EndPopup();
    }
}
void drawDialog() {
    static bool wasActive = false;
    static std::string seenError;
    static uint64_t seenAttempt = 0;
    const auto s = state();
    if (s.attempt != seenAttempt) { seenError.clear(); seenAttempt = s.attempt; }
    if (takeBlocked()) ImGui::OpenPopup("Recording in progress");
    ImGui::SetNextWindowSize(ImVec2(400 * style::uiScale, 0), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("Recording in progress", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", s.mode == Mode::Audio
            ? "Stop audio recording before changing frequency, playback position or receiver settings."
            : "Stop spectrum recording before changing the spectrum range, zoom or source settings.");
        ImGui::Spacing();
        if (ImGui::Button("Stop recording", ImVec2(130 * style::uiScale, 0))) { stop(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Keep recording", ImVec2(130 * style::uiScale, 0))) ImGui::CloseCurrentPopup();
        if (!s.active) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!s.error.empty() && s.error != seenError) { seenError = s.error; ImGui::OpenPopup("Recording could not continue"); }
    if (ImGui::BeginPopupModal("Recording could not continue", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 380 * style::uiScale);
        ImGui::TextUnformatted(s.error.c_str()); ImGui::PopTextWrapPos();
        if (!s.path.empty()) { if (ImGui::Button("Show saved file")) reveal(); ImGui::SameLine(); }
        if (ImGui::Button("OK")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (wasActive && !s.active && s.error.empty()) seenError.clear();
    wasActive = s.active;
}
}
