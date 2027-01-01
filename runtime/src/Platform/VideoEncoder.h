#pragma once

#include <windows.h>
#include <d3d11.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>
#include <wrl/client.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

// H.264 through Windows' Media Foundation, on the graphics card's own encoder or on Windows'. Built only for products that
// link WolperVideoEncoder. The caller starts Media Foundation on the thread that uses a session.
namespace VideoEncoder {
    constexpr long long TicksPerSecond = 10'000'000;

    struct Format {
        // Both even.
        int width = 0;
        int height = 0;
        int framesPerSecond = 0;
        std::uint32_t bitsPerSecond = 0;
        // Leaves B-pictures to the encoder, which then may hand pictures over in another order than they are shown in.
        // Otherwise it makes none.
        bool mayReorder = false;
        // Spends as little of the graphics card on each picture as the encoder can. They look hardly worse for it.
        bool light = false;
    };

    // A media type of the format's size and rate, its colours in BT.709 at studio range.
    HRESULT MakeType(const GUID& subtype, const Format& format, Microsoft::WRL::ComPtr<IMFMediaType>& type);

    // A picture on the graphics card, in NV12, as the encoder takes it. Once nothing reads the texture any more, `owner` is
    // let go of on any thread. Times are in ticks. Null when Windows has no memory for it.
    Microsoft::WRL::ComPtr<IMFSample> SampleOf(ID3D11Texture2D* texture, long long time, long long duration, std::shared_ptr<const void> owner);

    class Session {
    public:
        // Waits for the next picture. Null after the last.
        using NextPicture = std::function<Microsoft::WRL::ComPtr<IMFSample>()>;
        using Encoded = std::function<void(Microsoft::WRL::ComPtr<IMFSample> sample)>;

        // An encoder of that adapter, which takes textures, or null where it has none or no session left. Without an adapter
        // any graphics card's, or Windows' own on the processor: they take pictures in memory.
        static std::unique_ptr<Session> Open(const Format& format, int framesPerKey, IDXGIAdapter* adapter, bool hardware = true);
        ~Session();

        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;

        // Encodes all of them on the calling thread. False when the encoder gave up.
        bool Run(const NextPicture& next, const Encoded& encoded);
        // For `next`: the picture it is about to give becomes a key frame.
        void MakeNextKey();
        // The device its pictures have to be on, null for one that takes them in memory. The encoder uses it from threads of
        // its own, so it is protected for that.
        ID3D11Device* Device() const;
        IMFDXGIDeviceManager* Manager() const;
        // What it encodes to, whole from the first encoded picture on.
        Microsoft::WRL::ComPtr<IMFMediaType> Type() const;

    private:
        Session() = default;
        HRESULT Start(const Format& format, int framesPerKey, IDXGIAdapter* adapter);
        HRESULT UseDevice(IDXGIAdapter* adapter, IMFAttributes* attributes);
        HRESULT TakeOne(const Encoded& encoded);
        bool RunInTurn(const NextPicture& next, const Encoded& encoded);
        bool RunByEvents(const NextPicture& next, const Encoded& encoded);

        Microsoft::WRL::ComPtr<IMFActivate> source_;
        Microsoft::WRL::ComPtr<IMFTransform> transform_;
        // Only an encoder that works beside its caller has these.
        Microsoft::WRL::ComPtr<IMFMediaEventGenerator> events_;
        Microsoft::WRL::ComPtr<ID3D11Device> device_;
        Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> manager_;
    };
} // namespace VideoEncoder
