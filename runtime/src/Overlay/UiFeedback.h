#pragma once

namespace UiFeedback {
    enum class Sound {
        Click,
        ToggleOn,
        ToggleOff,
        Slider,
        Confirm,
    };

    void BeginFrame(bool enabled, float volume, float pitch);
    void EndFrame();

    void Play(Sound sound, bool force = false);
} // namespace UiFeedback
