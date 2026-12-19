#include "DirectInputBatchHook.h"

#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <wrl/client.h>

#include "DetourTransaction.h"
#include "HookRuntime.h"
#include "src/Platform/DebugLog.h"

namespace {
    using GetDeviceData_t = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8W*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
    using DeviceCall_t = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8W*);

    // IDirectInputDevice8W vtable slots.
    constexpr size_t kUnacquireSlot = 8;
    constexpr size_t kGetDeviceDataSlot = 10;
    constexpr size_t kPollSlot = 25;
    constexpr DWORD kBatchSize = 64;

    GetDeviceData_t g_originalGetDeviceData = nullptr;
    DeviceCall_t g_originalPoll = nullptr;
    DeviceCall_t g_originalUnacquire = nullptr;

    // Records fetched from g_device that the host has not read yet. Only the
    // host window thread uses this state.
    IDirectInputDevice8W* g_device = nullptr;
    bool g_deviceNeedsPoll = true;
    std::array<DIDEVICEOBJECTDATA, kBatchSize> g_records{};
    DWORD g_recordCount = 0;
    DWORD g_nextRecord = 0;
    // A batch's DI_BUFFEROVERFLOW is reported with its first record.
    HRESULT g_batchResult = DI_OK;

    bool IsHostThread() {
        const HWND host = HookRuntime::window;
        return host && GetWindowThreadProcessId(host, nullptr) == GetCurrentThreadId();
    }

    DWORD PendingRecords() {
        return g_recordCount - g_nextRecord;
    }

    bool NeedsPoll(IDirectInputDevice8W* device) {
        DIDEVCAPS caps{};
        caps.dwSize = sizeof(caps);
        return FAILED(device->GetCapabilities(&caps)) || (caps.dwFlags & DIDC_POLLEDDATAFORMAT) != 0;
    }

    HRESULT FetchBatch(IDirectInputDevice8W* device) {
        if (device != g_device) {
            g_device = device;
            g_deviceNeedsPoll = NeedsPoll(device);
            DebugLog::Print("DirectInput batching device=%p needsPoll=%d", static_cast<void*>(device), g_deviceNeedsPoll ? 1 : 0);
        }
        DWORD count = kBatchSize;
        const HRESULT result = g_originalGetDeviceData(device, sizeof(DIDEVICEOBJECTDATA), g_records.data(), &count, 0);
        g_recordCount = SUCCEEDED(result) ? count : 0;
        g_nextRecord = 0;
        g_batchResult = result;
        return result;
    }

    HRESULT STDMETHODCALLTYPE HookedGetDeviceData(IDirectInputDevice8W* device, const DWORD recordSize, const LPDIDEVICEOBJECTDATA records, const LPDWORD inOut, const DWORD flags) {
        if (recordSize != sizeof(DIDEVICEOBJECTDATA) || !inOut || (flags != 0 && flags != DIGDD_PEEK) || !IsHostThread()) return g_originalGetDeviceData(device, recordSize, records, inOut, flags);

        if (PendingRecords() == 0) {
            // Flushes, peeks, and large reads gain nothing from a batch.
            if (!records || flags != 0 || *inOut >= kBatchSize) return g_originalGetDeviceData(device, recordSize, records, inOut, flags);
            const HRESULT result = FetchBatch(device);
            if (PendingRecords() == 0) {
                *inOut = 0;
                return result;
            }
        } else if (device != g_device) {
            return g_originalGetDeviceData(device, recordSize, records, inOut, flags);
        }

        // Pending records come before the device's. A null buffer flushes or
        // counts them like the device's own records.
        const DWORD requested = *inOut;
        DWORD served = std::min(requested, PendingRecords());
        if (records) std::copy_n(g_records.data() + g_nextRecord, served, records);
        HRESULT result = g_batchResult;
        if (flags == 0) {
            g_nextRecord += served;
            g_batchResult = DI_OK;
        }
        if (served < requested) {
            DWORD more = requested == INFINITE ? INFINITE : requested - served;
            const HRESULT moreResult = g_originalGetDeviceData(device, recordSize, records ? records + served : nullptr, &more, flags);
            if (SUCCEEDED(moreResult)) {
                served += more;
                if (moreResult != DI_OK) result = moreResult;
            }
        }
        *inOut = served;
        return result;
    }

    HRESULT STDMETHODCALLTYPE HookedPoll(IDirectInputDevice8W* device) {
        // The host polls after every record. Polling a device that does not
        // need it has no effect, and the pending records were already read.
        if (IsHostThread() && device == g_device && !g_deviceNeedsPoll && PendingRecords() != 0) return DI_NOEFFECT;
        return g_originalPoll(device);
    }

    HRESULT STDMETHODCALLTYPE HookedUnacquire(IDirectInputDevice8W* device) {
        // An unacquired device returns no further records, and its data format
        // may change before it is acquired again.
        if (IsHostThread() && device == g_device) {
            g_device = nullptr;
            g_recordCount = 0;
            g_nextRecord = 0;
        }
        return g_originalUnacquire(device);
    }
} // namespace

namespace DirectInputBatchHook {
    bool Install() {
        Microsoft::WRL::ComPtr<IDirectInput8W> directInput;
        Microsoft::WRL::ComPtr<IDirectInputDevice8W> mouse;
        HRESULT result = DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void**>(directInput.GetAddressOf()), nullptr);
        if (SUCCEEDED(result)) result = directInput->CreateDevice(GUID_SysMouse, mouse.GetAddressOf(), nullptr);
        if (FAILED(result)) {
            DebugLog::Print("DirectInput mouse creation failed: hr=0x%08lX", static_cast<unsigned long>(result));
            return false;
        }

        // The host's mouse is the same kind of device, so its calls reach the
        // same implementations.
        void** const vtable = *reinterpret_cast<void***>(mouse.Get());
        g_originalUnacquire = reinterpret_cast<DeviceCall_t>(vtable[kUnacquireSlot]);
        g_originalGetDeviceData = reinterpret_cast<GetDeviceData_t>(vtable[kGetDeviceDataSlot]);
        g_originalPoll = reinterpret_cast<DeviceCall_t>(vtable[kPollSlot]);

        DetourTransaction transaction("DirectInput");
        transaction.Attach(&g_originalUnacquire, HookedUnacquire, "Unacquire");
        transaction.Attach(&g_originalGetDeviceData, HookedGetDeviceData, "GetDeviceData");
        transaction.Attach(&g_originalPoll, HookedPoll, "Poll");
        const bool attached = transaction.Commit();
        DebugLog::Print("DirectInput detours attached=%d GetDeviceData=%p Poll=%p Unacquire=%p", attached ? 1 : 0, reinterpret_cast<void*>(g_originalGetDeviceData), reinterpret_cast<void*>(g_originalPoll), reinterpret_cast<void*>(g_originalUnacquire));
        return attached;
    }
} // namespace DirectInputBatchHook
