#include "PictureFeed.h"

#include <utility>

namespace Capture {
    using Microsoft::WRL::ComPtr;

    std::unique_ptr<PictureFeed> PictureFeed::Make(ID3D11Device* game, const D3D11_TEXTURE2D_DESC& screen, const HWND window, ID3D11Device* encoder, const int width, const int height, Mark mark) {
        std::unique_ptr<PictureFeed> feed(new PictureFeed());
        feed->painter_ = ScreenPainter::Make(game, screen, DXGI_FORMAT_NV12, width, height, std::move(mark));
        feed->pointer_ = std::make_unique<Pointer>(game, window);
        return feed->painter_ && feed->MakeSlots(game, encoder, width, height) ? std::move(feed) : nullptr;
    }

    bool PictureFeed::MakeSlots(ID3D11Device* game, ID3D11Device* encoder, const int width, const int height) {
        D3D11_TEXTURE2D_DESC description{};
        description.Width = static_cast<UINT>(width);
        description.Height = static_cast<UINT>(height);
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = DXGI_FORMAT_NV12;
        description.SampleDesc.Count = 1;
        description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_VIDEO_ENCODER;
        description.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
        for (Slot& slot : slots_) {
            slot.picture = std::make_shared<ComPtr<ID3D11Texture2D>>();
            ComPtr<ID3D11Texture2D>& texture = *slot.picture;
            ComPtr<ID3D11Texture2D> onGame;
            ComPtr<IDXGIResource> resource;
            HANDLE shared = nullptr;
            if (FAILED(encoder->CreateTexture2D(&description, nullptr, &texture)) || FAILED(texture.As(&resource)) || FAILED(resource->GetSharedHandle(&shared)) || FAILED(game->OpenSharedResource(shared, IID_PPV_ARGS(&onGame)))) return false;
            slot.onGame = CanvasOn(game, onGame.Get());
            if (slot.onGame.empty()) return false;
        }
        return true;
    }

    void PictureFeed::Put(const GameScreen& screen, const std::uint64_t frame, const long long time) {
        // Windows holds a game back once it has this many frames waiting for the graphics card, so what is older is drawn.
        // Asking the card instead, with a query or a fence, makes the game wait for its driver on a slow processor.
        constexpr std::uint64_t mostWaiting = 3;
        while (passedOn_ < put_ && frame - slots_[passedOn_ % SlotCount].frame > mostWaiting)
            ++passedOn_;
        Slot& slot = slots_[put_ % SlotCount];
        if (put_ - taken_ >= SlotCount || slot.picture.use_count() > 1) return;
        painter_->Draw(screen, pointer_->Latest(), slot.onGame);
        slot.frame = frame;
        slot.time = time;
        ++put_;
    }

    std::optional<PictureFeed::Taken> PictureFeed::Take() {
        if (taken_ == passedOn_) return std::nullopt;
        // For the next picture: looking is too slow for the game's frame.
        pointer_->Look();
        const Slot& slot = slots_[taken_ % SlotCount];
        Taken taken{slot.picture, slot.time};
        ++taken_;
        return taken;
    }
} // namespace Capture
