#pragma once

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <mutex>

namespace Capture {
    // The mouse pointer over the game's window. Windows shows it on top, so the game's own pictures come without it.
    class Pointer {
    public:
        struct Shown {
            // Null while it doesn't show.
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> look;
            // Where it goes, as parts of the window.
            float left = 0.0f;
            float top = 0.0f;
            float width = 0.0f;
            float height = 0.0f;
        };

        Pointer(ID3D11Device* game, const HWND window) : device_(game), window_(window) {}

        // Recorder's thread. Finds out what it looks like and where it is right now.
        void Look();
        // Presentation thread. What the last look found.
        const Shown& Latest();

    private:
        bool Load(HCURSOR pointer);

        const Microsoft::WRL::ComPtr<ID3D11Device> device_;
        const HWND window_;
        // The one shown last.
        HCURSOR loaded_ = nullptr;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> look_;
        SIZE size_{};
        POINT tip_{};
        std::mutex mutex_;
        Shown found_;
        // The presentation thread's own: it never waits for the other one.
        Shown latest_;
    };
} // namespace Capture
