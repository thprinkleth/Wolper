#include "SoundStream.h"

#include <audioclientactivationparams.h>
#include <emmintrin.h>
#include <ks.h>
#include <ksmedia.h>
#include <wrl/implements.h>

#include <chrono>
#include <cmath>
#include <semaphore>

namespace {
    using Microsoft::WRL::ComPtr;

    // Taken as 7.1 and mixed here: on a 7.1 device Windows' own stereo mix is a quarter as loud as what is played.
    constexpr int kTakenChannels = 8;

    void MixToStereo(const float* taken, const UINT32 count, const float gain, std::vector<std::int16_t>& stereo) {
        stereo.resize(static_cast<std::size_t>(count) * Capture::SoundChannels);
        const __m128 beside = _mm_set1_ps(0.7071f);
        const __m128 scale = _mm_set1_ps(gain * 32768.0f);
        const __m128 lowest = _mm_set1_ps(-32768.0f);
        const __m128 highest = _mm_set1_ps(32767.0f);
        for (UINT32 index = 0; index < count; ++index, taken += kTakenChannels) {
            // Left and right come first in each of the two: front, centre, bass, then back, side.
            const __m128 front = _mm_loadu_ps(taken);
            const __m128 around = _mm_loadu_ps(taken + 4);
            const __m128 centre = _mm_shuffle_ps(front, front, _MM_SHUFFLE(2, 2, 2, 2));
            const __m128 others = _mm_add_ps(centre, _mm_add_ps(around, _mm_movehl_ps(around, around)));
            const __m128 mixed = _mm_mul_ps(_mm_add_ps(front, _mm_mul_ps(others, beside)), scale);
            const __m128i rounded = _mm_cvtps_epi32(_mm_max_ps(_mm_min_ps(mixed, highest), lowest));
            _mm_storeu_si32(&stereo[index * 2], _mm_packs_epi32(rounded, rounded));
        }
    }

    // Windows calls it on a thread of its own.
    class Answer : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
    public:
        STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) override {
            given.release();
            return S_OK;
        }

        std::binary_semaphore given{0};
    };

    // Null where Windows can't do it.
    ComPtr<IAudioClient> ClientFor(const Capture::SoundStream::Programs programs) {
        AUDIOCLIENT_ACTIVATION_PARAMS wanted{AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK, {{GetCurrentProcessId(), programs == Capture::SoundStream::Programs::ThisOne ? PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE : PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE}}};
        PROPVARIANT parameters{};
        parameters.vt = VT_BLOB;
        parameters.blob = {sizeof(wanted), reinterpret_cast<BYTE*>(&wanted)};
        const auto answer = Microsoft::WRL::Make<Answer>();
        ComPtr<IActivateAudioInterfaceAsyncOperation> asked;
        if (!answer || FAILED(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &parameters, answer.Get(), &asked)) || !answer->given.try_acquire_for(std::chrono::seconds(5))) return nullptr;
        HRESULT result = E_FAIL;
        ComPtr<IUnknown> given;
        ComPtr<IAudioClient> client;
        if (SUCCEEDED(asked->GetActivateResult(&result, &given)) && SUCCEEDED(result)) given.As(&client);
        return client;
    }
} // namespace

namespace Capture {
    ComPtr<IMMDevice> SoundDeviceWith(IMMDeviceEnumerator* devices, const std::string& id) {
        ComPtr<IMMDevice> device;
        devices->GetDevice(std::wstring(id.begin(), id.end()).c_str(), &device);
        return device;
    }

    SoundStream::SoundStream(IMMDevice* device) {
        if (device && !Open(device)) Close();
    }

    SoundStream::SoundStream(const Programs programs, const HANDLE arrived) : client_(ClientFor(programs)) {
        if (client_ && !Start(AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, arrived)) Close();
    }

    SoundStream::~SoundStream() {
        Close();
    }

    bool SoundStream::Opened() const {
        return packets_ != nullptr;
    }

    bool SoundStream::Open(IMMDevice* device) {
        ComPtr<IMMEndpoint> endpoint;
        EDataFlow flow = eRender;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&endpoint))) || FAILED(endpoint->GetDataFlow(&flow)) || FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client_)) || !Start(flow == eRender ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0)) return false;
        DWORD ownControls = 0;
        if (flow == eRender && SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, &volume_)) && SUCCEEDED(volume_->QueryHardwareSupport(&ownControls)) && ownControls & ENDPOINT_HARDWARE_SUPPORT_VOLUME) volume_.Reset();
        return true;
    }

    bool SoundStream::Start(DWORD flags, const HANDLE arrived) {
        WAVEFORMATEXTENSIBLE format{};
        format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        format.Format.nChannels = kTakenChannels;
        format.Format.nSamplesPerSec = SoundRate;
        format.Format.wBitsPerSample = 32;
        format.Format.nBlockAlign = kTakenChannels * sizeof(float);
        format.Format.nAvgBytesPerSec = SoundRate * format.Format.nBlockAlign;
        format.Format.cbSize = sizeof(format) - sizeof(format.Format);
        format.Samples.wValidBitsPerSample = 32;
        format.dwChannelMask = KSAUDIO_SPEAKER_7POINT1_SURROUND;
        format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        constexpr REFERENCE_TIME kept = 10'000'000;
        flags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        return SUCCEEDED(client_->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, kept, 0, &format.Format, nullptr)) && (!arrived || SUCCEEDED(client_->SetEventHandle(arrived))) && SUCCEEDED(client_->GetService(IID_PPV_ARGS(&packets_))) && SUCCEEDED(client_->Start());
    }

    void SoundStream::Close() {
        if (client_) client_->Stop();
        volume_.Reset();
        packets_.Reset();
        client_.Reset();
    }

    // Takes back what Windows turned the device down by, so a clip is as loud whatever the player listens at.
    float SoundStream::Gain() const {
        float decibels = 0.0f;
        return volume_ && SUCCEEDED(volume_->GetMasterVolumeLevel(&decibels)) ? std::pow(10.0f, -decibels / 20.0f) : 1.0f;
    }

    void SoundStream::Fetch(const Take& take) {
        if (!Opened()) return;
        const float gain = Gain();
        UINT32 waiting = 0;
        HRESULT result = packets_->GetNextPacketSize(&waiting);
        while (SUCCEEDED(result) && waiting) {
            BYTE* data = nullptr;
            UINT32 count = 0;
            DWORD flags = 0;
            UINT64 time = 0;
            result = packets_->GetBuffer(&data, &count, &flags, nullptr, &time);
            if (FAILED(result)) break;
            const bool silent = flags & AUDCLNT_BUFFERFLAGS_SILENT;
            if (!silent) MixToStereo(reinterpret_cast<const float*>(data), count, gain, stereo_);
            packets_->ReleaseBuffer(count);
            take(silent ? nullptr : stereo_.data(), count, static_cast<long long>(time));
            result = packets_->GetNextPacketSize(&waiting);
        }
        if (FAILED(result)) Close();
    }
} // namespace Capture
