#include "VideoEncoder.h"

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <wrl/implements.h>

#include <cwchar>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

namespace VideoEncoder {
    using Microsoft::WRL::ComPtr;

    namespace {
        // An encoder that doesn't take one still encodes.
        void Set(ICodecAPI* settings, const GUID& name, const UINT32 value) {
            VARIANT held{};
            held.vt = VT_UI4;
            held.ulVal = value;
            settings->SetValue(&name, &held);
        }

        std::vector<ComPtr<IMFActivate>> Encoders(const bool hardware) {
            const MFT_REGISTER_TYPE_INFO from{MFMediaType_Video, MFVideoFormat_NV12};
            const MFT_REGISTER_TYPE_INFO to{MFMediaType_Video, MFVideoFormat_H264};
            const UINT32 kind = hardware ? MFT_ENUM_FLAG_HARDWARE : MFT_ENUM_FLAG_SYNCMFT;
            IMFActivate** found = nullptr;
            UINT32 count = 0;
            if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, kind | MFT_ENUM_FLAG_SORTANDFILTER, &from, &to, &found, &count))) return {};
            std::vector<ComPtr<IMFActivate>> encoders(count);
            for (UINT32 index = 0; index < count; ++index)
                encoders[index].Attach(found[index]);
            CoTaskMemFree(found);
            return encoders;
        }

        bool MadeFor(IMFActivate* encoder, IDXGIAdapter* adapter) {
            constexpr std::wstring_view prefix = L"VEN_";
            wchar_t vendor[32]{};
            DXGI_ADAPTER_DESC card{};
            if (FAILED(encoder->GetString(MFT_ENUM_HARDWARE_VENDOR_ID_Attribute, vendor, static_cast<UINT32>(std::size(vendor)), nullptr)) || FAILED(adapter->GetDesc(&card))) return false;
            return std::wstring_view(vendor).starts_with(prefix) && std::wcstoul(vendor + prefix.size(), nullptr, 16) == card.VendorId;
        }

        // Told by Media Foundation that nothing uses the sample of a picture any more.
        class LetGo : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFAsyncCallback> {
        public:
            explicit LetGo(std::shared_ptr<const void> owner) : owner_(std::move(owner)) {}

            STDMETHODIMP GetParameters(DWORD*, DWORD*) override {
                return E_NOTIMPL;
            }

            STDMETHODIMP Invoke(IMFAsyncResult*) override {
                owner_.reset();
                return S_OK;
            }

        private:
            std::shared_ptr<const void> owner_;
        };
    } // namespace

    HRESULT MakeType(const GUID& subtype, const Format& format, ComPtr<IMFMediaType>& type) {
        HRESULT result = MFCreateMediaType(&type);
        if (SUCCEEDED(result)) result = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(result)) result = type->SetGUID(MF_MT_SUBTYPE, subtype);
        if (SUCCEEDED(result)) result = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (SUCCEEDED(result)) result = MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(format.width), static_cast<UINT32>(format.height));
        if (SUCCEEDED(result)) result = MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(format.framesPerSecond), 1);
        if (SUCCEEDED(result)) result = MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        if (SUCCEEDED(result)) result = type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        if (SUCCEEDED(result)) result = type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        if (SUCCEEDED(result)) result = type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        if (SUCCEEDED(result)) result = type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
        return result;
    }

    ComPtr<IMFSample> SampleOf(ID3D11Texture2D* texture, const long long time, const long long duration, std::shared_ptr<const void> owner) {
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMF2DBuffer> picture;
        DWORD bytes = 0;
        if (FAILED(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), texture, 0, FALSE, &buffer)) || FAILED(buffer.As(&picture)) || FAILED(picture->GetContiguousLength(&bytes))) return nullptr;
        buffer->SetCurrentLength(bytes);

        ComPtr<IMFTrackedSample> tracked;
        ComPtr<IMFSample> sample;
        if (FAILED(MFCreateTrackedSample(&tracked)) || FAILED(tracked.As(&sample)) || FAILED(sample->AddBuffer(buffer.Get()))) return nullptr;
        if (FAILED(tracked->SetAllocator(Microsoft::WRL::Make<LetGo>(std::move(owner)).Get(), nullptr))) return nullptr;
        sample->SetSampleTime(time);
        sample->SetSampleDuration(duration);
        return sample;
    }

    std::unique_ptr<Session> Session::Open(const Format& format, const int framesPerKey, IDXGIAdapter* adapter, const bool hardware) {
        for (const auto& source : Encoders(hardware)) {
            if (adapter && !MadeFor(source.Get(), adapter)) continue;
            std::unique_ptr<Session> session(new Session());
            session->source_ = source;
            if (SUCCEEDED(session->Start(format, framesPerKey, adapter))) return session;
        }
        return nullptr;
    }

    Session::~Session() {
        if (source_) source_->ShutdownObject();
    }

    HRESULT Session::UseDevice(IDXGIAdapter* adapter, IMFAttributes* attributes) {
        UINT32 takesTextures = FALSE;
        if (attributes) attributes->GetUINT32(MF_SA_D3D11_AWARE, &takesTextures);
        if (!takesTextures) return MF_E_UNSUPPORTED_D3D_TYPE;
        HRESULT result = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device_, nullptr, nullptr);
        ComPtr<ID3D10Multithread> threads;
        if (SUCCEEDED(result)) result = device_.As(&threads);
        if (FAILED(result)) return result;
        threads->SetMultithreadProtected(TRUE);

        UINT token = 0;
        result = MFCreateDXGIDeviceManager(&token, &manager_);
        if (SUCCEEDED(result)) result = manager_->ResetDevice(device_.Get(), token);
        return SUCCEEDED(result) ? transform_->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, reinterpret_cast<ULONG_PTR>(manager_.Get())) : result;
    }

    HRESULT Session::Start(const Format& format, const int framesPerKey, IDXGIAdapter* adapter) {
        HRESULT result = source_->ActivateObject(IID_PPV_ARGS(&transform_));
        if (FAILED(result)) return result;
        ComPtr<IMFAttributes> attributes;
        UINT32 besideCaller = FALSE;
        if (SUCCEEDED(transform_->GetAttributes(&attributes))) attributes->GetUINT32(MF_TRANSFORM_ASYNC, &besideCaller);
        if (besideCaller) {
            result = attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
            if (SUCCEEDED(result)) result = transform_.As(&events_);
        }
        if (SUCCEEDED(result) && adapter) result = UseDevice(adapter, attributes.Get());
        if (FAILED(result)) return result;

        // A steady rate, so the size of what it makes can be told ahead.
        if (ComPtr<ICodecAPI> settings; SUCCEEDED(transform_.As(&settings))) {
            Set(settings.Get(), CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
            Set(settings.Get(), CODECAPI_AVEncCommonMeanBitRate, format.bitsPerSecond);
            Set(settings.Get(), CODECAPI_AVEncMPVGOPSize, static_cast<UINT32>(framesPerKey));
            if (!format.mayReorder) Set(settings.Get(), CODECAPI_AVEncMPVDefaultBPictureCount, 0);
            if (format.light) Set(settings.Get(), CODECAPI_AVEncCommonQualityVsSpeed, 0);
        }

        ComPtr<IMFMediaType> encoded;
        result = MakeType(MFVideoFormat_H264, format, encoded);
        if (SUCCEEDED(result)) result = encoded->SetUINT32(MF_MT_AVG_BITRATE, format.bitsPerSecond);
        if (SUCCEEDED(result)) result = encoded->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
        if (SUCCEEDED(result)) result = transform_->SetOutputType(0, encoded.Get(), 0);
        ComPtr<IMFMediaType> pictures;
        if (SUCCEEDED(result)) result = MakeType(MFVideoFormat_NV12, format, pictures);
        if (SUCCEEDED(result)) result = transform_->SetInputType(0, pictures.Get(), 0);
        if (SUCCEEDED(result)) result = transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        if (SUCCEEDED(result)) result = transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        return result;
    }

    HRESULT Session::TakeOne(const Encoded& encoded) {
        MFT_OUTPUT_STREAM_INFO info{};
        HRESULT result = transform_->GetOutputStreamInfo(0, &info);
        if (FAILED(result)) return result;
        ComPtr<IMFSample> room;
        if (!(info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))) {
            ComPtr<IMFMediaBuffer> buffer;
            result = MFCreateMemoryBuffer(info.cbSize, &buffer);
            if (SUCCEEDED(result)) result = MFCreateSample(&room);
            if (SUCCEEDED(result)) result = room->AddBuffer(buffer.Get());
            if (FAILED(result)) return result;
        }

        MFT_OUTPUT_DATA_BUFFER output{};
        output.pSample = room.Get();
        DWORD status = 0;
        result = transform_->ProcessOutput(0, 1, &output, &status);
        if (output.pEvents) output.pEvents->Release();
        if (!room) room.Attach(output.pSample);
        if (result == MF_E_TRANSFORM_STREAM_CHANGE) {
            ComPtr<IMFMediaType> changed;
            result = transform_->GetOutputAvailableType(0, 0, &changed);
            return SUCCEEDED(result) ? transform_->SetOutputType(0, changed.Get(), 0) : result;
        }

        if (SUCCEEDED(result)) encoded(std::move(room));
        return result;
    }

    bool Session::RunInTurn(const NextPicture& next, const Encoded& encoded) {
        const auto takeAll = [&] {
            HRESULT result = S_OK;
            while (SUCCEEDED(result))
                result = TakeOne(encoded);
            return result == MF_E_TRANSFORM_NEED_MORE_INPUT;
        };

        while (const auto picture = next())
            if (FAILED(transform_->ProcessInput(0, picture.Get(), 0)) || !takeAll()) return false;
        return SUCCEEDED(transform_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0)) && takeAll();
    }

    bool Session::RunByEvents(const NextPicture& next, const Encoded& encoded) {
        bool ending = false;
        while (true) {
            ComPtr<IMFMediaEvent> event;
            MediaEventType kind = MEUnknown;
            if (FAILED(events_->GetEvent(0, &event)) || FAILED(event->GetType(&kind)) || kind == MEError) return false;

            HRESULT result = S_OK;
            if (kind == METransformDrainComplete) return true;
            if (kind == METransformHaveOutput) {
                result = TakeOne(encoded);
            } else if (kind == METransformNeedInput && !ending) {
                const auto picture = next();
                ending = !picture;
                result = picture ? transform_->ProcessInput(0, picture.Get(), 0) : transform_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
            }
            if (FAILED(result)) return false;
        }
    }

    bool Session::Run(const NextPicture& next, const Encoded& encoded) {
        return events_ ? RunByEvents(next, encoded) : RunInTurn(next, encoded);
    }

    void Session::MakeNextKey() {
        if (ComPtr<ICodecAPI> settings; SUCCEEDED(transform_.As(&settings))) Set(settings.Get(), CODECAPI_AVEncVideoForceKeyFrame, 1);
    }

    ID3D11Device* Session::Device() const {
        return device_.Get();
    }

    IMFDXGIDeviceManager* Session::Manager() const {
        return manager_.Get();
    }

    ComPtr<IMFMediaType> Session::Type() const {
        ComPtr<IMFMediaType> type;
        transform_->GetOutputCurrentType(0, &type);
        return type;
    }
} // namespace VideoEncoder
