#pragma once

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

#include "src/Capture/Pointer.h"
#include "src/Capture/ScreenPainter.h"

namespace Capture {
    // Brings the game's finished pictures to the encoder. Neither side ever waits for the other: a picture that finds no
    // room is left out.
    class PictureFeed {
    public:
        struct Taken {
            // On the encoder's device.
            std::shared_ptr<const Microsoft::WRL::ComPtr<ID3D11Texture2D>> picture;
            long long time = 0;
        };

        // For pictures like `screen` of that window, to be taken as NV12 of that size and with the mark on them. Null where
        // the devices can't do it.
        static std::unique_ptr<PictureFeed> Make(ID3D11Device* game, const D3D11_TEXTURE2D_DESC& screen, HWND window, ID3D11Device* encoder, int width, int height, Mark mark = {});

        // Presentation thread, in the game's frame of that number. Also passes on the pictures put in before that are drawn by
        // now. The recorder's thread has to look for them: on a busy processor Windows gives a thread that is woken its turn
        // at once, in place of the game.
        void Put(const GameScreen& screen, std::uint64_t frame, long long time);
        // Recorder's thread. The next one, if there is one by now.
        std::optional<Taken> Take();

    private:
        // For what waits to be drawn, what the encoder keeps to itself, and a recorder that gets its turn late.
        static constexpr std::size_t SlotCount = 12;

        struct Slot {
            // The encoder holds it too while it reads it.
            std::shared_ptr<Microsoft::WRL::ComPtr<ID3D11Texture2D>> picture;
            Canvas onGame;
            std::uint64_t frame = 0;
            long long time = 0;
        };

        PictureFeed() = default;
        bool MakeSlots(ID3D11Device* game, ID3D11Device* encoder, int width, int height);

        std::unique_ptr<ScreenPainter> painter_;
        std::unique_ptr<Pointer> pointer_;
        std::array<Slot, SlotCount> slots_;
        std::uint64_t put_ = 0;
        std::atomic<std::uint64_t> passedOn_ = 0;
        std::atomic<std::uint64_t> taken_ = 0;
    };
} // namespace Capture
