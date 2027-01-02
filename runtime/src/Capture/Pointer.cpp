#include "Pointer.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace {
    using Microsoft::WRL::ComPtr;

    // The pointer's pixels as Windows draws them on black and on white, one after the other.
    std::vector<std::uint8_t> DrawnTwice(const HCURSOR pointer, const SIZE size) {
        const BITMAPINFO info{.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = size.cx, .biHeight = -size.cy * 2, .biPlanes = 1, .biBitCount = 32}};
        void* pixels = nullptr;
        const HDC context = CreateCompatibleDC(nullptr);
        const HBITMAP bitmap = CreateDIBSection(context, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        std::vector<std::uint8_t> drawn;
        if (bitmap) {
            const HGDIOBJ before = SelectObject(context, bitmap);
            const std::size_t half = static_cast<std::size_t>(size.cx) * static_cast<std::size_t>(size.cy) * 4;
            std::memset(static_cast<std::uint8_t*>(pixels) + half, 255, half);
            if (DrawIconEx(context, 0, 0, pointer, size.cx, size.cy, 0, nullptr, DI_NORMAL) && DrawIconEx(context, 0, size.cy, pointer, size.cx, size.cy, 0, nullptr, DI_NORMAL)) {
                GdiFlush();
                drawn.assign(static_cast<std::uint8_t*>(pixels), static_cast<std::uint8_t*>(pixels) + half * 2);
            }
            SelectObject(context, before);
            DeleteObject(bitmap);
        }
        DeleteDC(context);
        return drawn;
    }
} // namespace

namespace Capture {
    bool Pointer::Load(const HCURSOR pointer) {
        if (pointer == loaded_) return look_ != nullptr;
        loaded_ = pointer;
        look_.Reset();

        ICONINFO icon{};
        if (!GetIconInfo(pointer, &icon)) return false;
        BITMAP shape{};
        GetObjectW(icon.hbmMask, sizeof(shape), &shape);
        // One without colours has two masks above each other.
        size_ = {shape.bmWidth, icon.hbmColor ? shape.bmHeight : shape.bmHeight / 2};
        tip_ = {static_cast<LONG>(icon.xHotspot), static_cast<LONG>(icon.yHotspot)};
        DeleteObject(icon.hbmMask);
        if (icon.hbmColor) DeleteObject(icon.hbmColor);

        std::vector<std::uint8_t> pixels = DrawnTwice(pointer, size_);
        if (pixels.empty()) return false;
        // What looks the same on both is opaque. On black the colours already are as strong as they are opaque.
        const std::size_t half = pixels.size() / 2;
        for (std::size_t pixel = 0; pixel < half; pixel += 4) {
            const int seenThrough = pixels[half + pixel + 1] - pixels[pixel + 1];
            pixels[pixel + 3] = static_cast<std::uint8_t>(255 - (std::max)(seenThrough, 0));
        }

        const D3D11_TEXTURE2D_DESC description{static_cast<UINT>(size_.cx), static_cast<UINT>(size_.cy), 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        const D3D11_SUBRESOURCE_DATA data{pixels.data(), static_cast<UINT>(size_.cx) * 4, 0};
        ComPtr<ID3D11Texture2D> texture;
        return SUCCEEDED(device_->CreateTexture2D(&description, &data, &texture)) && SUCCEEDED(device_->CreateShaderResourceView(texture.Get(), nullptr, &look_));
    }

    void Pointer::Look() {
        CURSORINFO pointer{.cbSize = sizeof(CURSORINFO)};
        RECT client{};
        Shown found;
        if (GetCursorInfo(&pointer) && (pointer.flags & CURSOR_SHOWING) && pointer.hCursor && ScreenToClient(window_, &pointer.ptScreenPos) && GetClientRect(window_, &client) && PtInRect(&client, pointer.ptScreenPos) && Load(pointer.hCursor)) {
            const auto across = static_cast<float>(client.right);
            const auto down = static_cast<float>(client.bottom);
            found = {look_, static_cast<float>(pointer.ptScreenPos.x - tip_.x) / across, static_cast<float>(pointer.ptScreenPos.y - tip_.y) / down, static_cast<float>(size_.cx) / across, static_cast<float>(size_.cy) / down};
        }
        const std::lock_guard lock(mutex_);
        found_ = std::move(found);
    }

    const Pointer::Shown& Pointer::Latest() {
        const std::unique_lock lock(mutex_, std::try_to_lock);
        if (lock) latest_ = found_;
        return latest_;
    }
} // namespace Capture
