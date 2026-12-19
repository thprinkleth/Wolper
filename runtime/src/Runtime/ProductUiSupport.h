#pragma once

#include <cstdint>

#include "ext/imgui/imgui.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Runtime/ProductExtension.h"

namespace ProductUiSupport {
    class ImGuiHostContext {
    public:
        ImGuiHostContext(ImGuiContext* context, ImGuiMemAllocFunc hostAllocate, ImGuiMemFreeFunc hostFree, void* hostUserData) : previousContext_(ImGui::GetCurrentContext()) {
            ImGui::SetCurrentContext(context);
            ImGui::GetAllocatorFunctions(&previousAllocate_, &previousFree_, &previousUserData_);
            ImGui::SetAllocatorFunctions(hostAllocate, hostFree, hostUserData);
        }

        ImGuiHostContext(ImGuiContext* context, int accent, ImGuiMemAllocFunc hostAllocate, ImGuiMemFreeFunc hostFree, void* hostUserData) : ImGuiHostContext(context, hostAllocate, hostFree, hostUserData) {
            OverlayMenuTheme::ApplyAccent(accent);
        }

        ~ImGuiHostContext() {
            UiWidgets::EndSearchRead();
            ImGui::SetAllocatorFunctions(previousAllocate_, previousFree_, previousUserData_);
            ImGui::SetCurrentContext(previousContext_);
        }

    private:
        ImGuiContext* previousContext_ = nullptr;
        ImGuiMemAllocFunc previousAllocate_ = nullptr;
        ImGuiMemFreeFunc previousFree_ = nullptr;
        void* previousUserData_ = nullptr;
    };

    inline void KeybindRow(const char* label, const char* id, int& value) {
        UiWidgets::KeybindRow(label, id, value);
    }

    inline std::uint32_t RebindResult() {
        return ProductExtension::Rendered | (UiWidgets::IsHotkeyRebinding() ? ProductExtension::Rebinding : 0u);
    }
} // namespace ProductUiSupport
