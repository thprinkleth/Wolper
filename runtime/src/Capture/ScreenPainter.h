#pragma once

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <memory>

#include "src/Capture/Pointer.h"

namespace Capture {
    // What the game is about to show.
    struct GameScreen {
        static GameScreen Of(ID3D11Device* game, ID3D11Texture2D* texture);

        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        // Null where shaders can't read it.
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    };

    // For pictures of that height, or of the screen's where that is less, in the screen's shape and with even sides.
    SIZE PictureSize(const D3D11_TEXTURE2D_DESC& screen, int height);

    // The two planes of a picture as the encoder takes it, NV12.
    struct Planes {
        // False where that device can't draw on them.
        bool Open(ID3D11Device* device, ID3D11Texture2D* picture);

        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> luma;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> chroma;
    };

    // A small picture laid over all others, with colours as strong as they are opaque.
    struct Mark {
        // Null for none.
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> look;
        // Its place, in whole pixels of both planes.
        float left = 0.0f;
        float top = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
    };

    // Draws the game's screen, the mark and the pointer into the encoder's pictures, in their size and colours. It works on
    // the game's own device: a second one drawing for the recorder makes the graphics card switch between the two, which
    // costs the game far more time than the drawing itself.
    class ScreenPainter {
    public:
        // Null where the device can't do it.
        static std::unique_ptr<ScreenPainter> Make(ID3D11Device* game, const D3D11_TEXTURE2D_DESC& screen, int width, int height, Mark mark);

        // Presentation thread. Leaves the game's drawing state as it was.
        void Draw(const GameScreen& screen, const Pointer::Shown& pointer, const Planes& planes);

    private:
        explicit ScreenPainter(ID3D11Device* game) : game_(game) {}
        ID3D11ShaderResourceView* Copied(ID3D11Texture2D* screen);

        float width_ = 0.0f;
        float height_ = 0.0f;
        const Microsoft::WRL::ComPtr<ID3D11Device> game_;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> corners_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> luma_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> chroma_;
        // For what lies over the screen.
        Microsoft::WRL::ComPtr<ID3D11PixelShader> overLuma_;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> overChroma_;
        Microsoft::WRL::ComPtr<ID3D11BlendState> over_;
        Mark mark_;
        // Made for the first screen that shaders can't read: it is copied here first.
        GameScreen copy_;
    };
} // namespace Capture
