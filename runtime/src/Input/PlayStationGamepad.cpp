#include "PlayStationGamepad.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <windows.h>

#include <cfgmgr32.h>
#include <hidsdi.h>
#include <Xinput.h>

#include "InputBinding.h"

namespace {
    using InputBinding::GamepadButton;

    constexpr USHORT SonyVendor = 0x054C;
    constexpr std::size_t MaxControllers = 8;

    struct SharedState {
        volatile LONG readerStarted;
        volatile LONG connected;
        volatile LONG buttons;
    };

    // One reader serves every Wolper module in the process.
    SharedState* Shared() {
        static SharedState* const state = []() -> SharedState* {
            wchar_t name[96]{};
            swprintf_s(name, L"Local\\WolperPlayStationGamepad-%lu", GetCurrentProcessId());
            const HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedState), name);
            if (!mapping) return nullptr;
            return static_cast<SharedState*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState)));
        }();
        return state;
    }

    enum class Model {
        DualShock4,
        DualSense
    };

    bool ModelOf(const USHORT product, Model& model) {
        switch (product) {
            case 0x05C4:
            case 0x09CC:
            case 0x0BA0:
                model = Model::DualShock4;
                return true;
            case 0x0CE6:
            case 0x0DF2:
                model = Model::DualSense;
                return true;
            default:
                return false;
        }
    }

    // face: d-pad hat in the low nibble, then Square, Cross, Circle, Triangle.
    // shoulders: L1, R1, L2, R2, Share or Create, Options, L3, R3.
    std::uint32_t DecodeButtons(const BYTE face, const BYTE shoulders, const BYTE leftTrigger, const BYTE rightTrigger) {
        std::uint32_t buttons = 0;
        const auto set = [&](const GamepadButton button, const bool down) {
            if (down) buttons |= 1u << (static_cast<int>(button) - InputBinding::GamepadFirst);
        };

        // 0 is up, then clockwise in eighths; 8 is centred.
        const int hat = face & 0x0F;
        set(GamepadButton::DpadUp, hat == 7 || hat == 0 || hat == 1);
        set(GamepadButton::DpadRight, hat >= 1 && hat <= 3);
        set(GamepadButton::DpadDown, hat >= 3 && hat <= 5);
        set(GamepadButton::DpadLeft, hat >= 5 && hat <= 7);
        set(GamepadButton::X, (face & 0x10) != 0);
        set(GamepadButton::A, (face & 0x20) != 0);
        set(GamepadButton::B, (face & 0x40) != 0);
        set(GamepadButton::Y, (face & 0x80) != 0);
        set(GamepadButton::LeftBumper, (shoulders & 0x01) != 0);
        set(GamepadButton::RightBumper, (shoulders & 0x02) != 0);
        set(GamepadButton::Back, (shoulders & 0x10) != 0);
        set(GamepadButton::Start, (shoulders & 0x20) != 0);
        set(GamepadButton::LeftStick, (shoulders & 0x40) != 0);
        set(GamepadButton::RightStick, (shoulders & 0x80) != 0);
        set(GamepadButton::LeftTrigger, leftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
        set(GamepadButton::RightTrigger, rightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
        return buttons;
    }

    class Controller {
    public:
        static std::unique_ptr<Controller> Open(const std::wstring& path) {
            // No access rights, so devices held exclusively, like keyboards, open without being disturbed.
            const HANDLE probe = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (probe == INVALID_HANDLE_VALUE) return nullptr;
            HIDD_ATTRIBUTES attributes{};
            attributes.Size = sizeof(attributes);
            Model model{};
            const bool known = HidD_GetAttributes(probe, &attributes) && attributes.VendorID == SonyVendor && ModelOf(attributes.ProductID, model);
            CloseHandle(probe);
            if (!known) return nullptr;

            auto controller = std::unique_ptr<Controller>(new Controller(path, model));
            controller->file_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (controller->file_ == INVALID_HANDLE_VALUE) return nullptr;

            PHIDP_PREPARSED_DATA preparsed = nullptr;
            if (!HidD_GetPreparsedData(controller->file_, &preparsed)) return nullptr;
            HIDP_CAPS caps{};
            const bool hasCaps = HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS;
            HidD_FreePreparsedData(preparsed);
            if (!hasCaps || caps.InputReportByteLength == 0) return nullptr;
            // A wired DualSense sends 64-byte reports; over Bluetooth its largest report is longer.
            controller->wired_ = caps.InputReportByteLength == 64;
            controller->report_.resize(caps.InputReportByteLength);

            controller->overlapped_.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!controller->overlapped_.hEvent || !controller->BeginRead()) return nullptr;
            return controller;
        }

        Controller(const Controller&) = delete;
        Controller& operator=(const Controller&) = delete;

        ~Controller() {
            if (pending_) {
                DWORD size = 0;
                CancelIoEx(file_, &overlapped_);
                GetOverlappedResult(file_, &overlapped_, &size, TRUE);
            }
            if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
            if (overlapped_.hEvent) CloseHandle(overlapped_.hEvent);
        }

        const std::wstring& Path() const {
            return path_;
        }
        HANDLE ReadEvent() const {
            return overlapped_.hEvent;
        }
        std::uint32_t Buttons() const {
            return buttons_;
        }

        // False once the controller is gone.
        bool CompleteRead() {
            pending_ = false;
            DWORD size = 0;
            if (!GetOverlappedResult(file_, &overlapped_, &size, FALSE)) return false;
            Decode(size);
            return BeginRead();
        }

    private:
        Controller(std::wstring path, const Model model) : path_(std::move(path)), model_(model) {}

        bool BeginRead() {
            if (!ReadFile(file_, report_.data(), static_cast<DWORD>(report_.size()), nullptr, &overlapped_) && GetLastError() != ERROR_IO_PENDING) return false;
            pending_ = true;
            return true;
        }

        void Decode(const DWORD size) {
            if (size == 0) return;
            const BYTE* report = report_.data();
            // The DualShock 4 layout (sticks, face, shoulders, counter, triggers) is also
            // a Bluetooth DualSense's short report. Full DualSense reports put the
            // triggers and counter between the sticks and the buttons.
            const auto dualShock4 = [&](const DWORD base) {
                if (size >= base + 9) buttons_ = DecodeButtons(report[base + 4], report[base + 5], report[base + 7], report[base + 8]);
            };
            const auto dualSense = [&](const DWORD base) {
                if (size >= base + 9) buttons_ = DecodeButtons(report[base + 7], report[base + 8], report[base + 4], report[base + 5]);
            };

            switch (report[0]) {
                case 0x01:
                    if (model_ == Model::DualSense && wired_) {
                        dualSense(1);
                    } else {
                        dualShock4(1);
                    }
                    break;
                case 0x11:
                    if (model_ == Model::DualShock4) dualShock4(3);
                    break;
                case 0x31:
                    if (model_ == Model::DualSense) dualSense(2);
                    break;
                default:
                    break;
            }
        }

        std::wstring path_;
        Model model_;
        bool wired_ = false;
        HANDLE file_ = INVALID_HANDLE_VALUE;
        OVERLAPPED overlapped_{};
        bool pending_ = false;
        std::vector<BYTE> report_;
        std::uint32_t buttons_ = 0;
    };

    std::vector<std::wstring> HidDevicePaths(GUID& hid) {
        for (;;) {
            ULONG length = 0;
            if (CM_Get_Device_Interface_List_SizeW(&length, &hid, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) return {};
            std::vector<wchar_t> list(length);
            const CONFIGRET result = CM_Get_Device_Interface_ListW(&hid, nullptr, list.data(), length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
            if (result == CR_BUFFER_SMALL) continue;
            if (result != CR_SUCCESS) return {};

            std::vector<std::wstring> paths;
            for (const wchar_t* path = list.data(); *path; path += wcslen(path) + 1)
                paths.emplace_back(path);
            return paths;
        }
    }

    void OpenNewControllers(std::vector<std::unique_ptr<Controller>>& controllers, GUID& hid) {
        for (const std::wstring& path : HidDevicePaths(hid)) {
            if (controllers.size() >= MaxControllers) return;
            const bool open = std::any_of(controllers.begin(), controllers.end(), [&](const auto& controller) { return controller->Path() == path; });
            if (open) continue;
            if (auto controller = Controller::Open(path)) controllers.push_back(std::move(controller));
        }
    }

    DWORD CALLBACK OnHidArrival(HCMNOTIFICATION, void* arrival, const CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA, DWORD) {
        if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL) SetEvent(static_cast<HANDLE>(arrival));
        return ERROR_SUCCESS;
    }

    // Runs for the life of the process. It sleeps until a report or a new HID
    // device arrives, so it costs nothing while no PlayStation controller is in.
    DWORD WINAPI ReadControllers(void*) {
        SharedState* const shared = Shared();
        GUID hid{};
        HidD_GetHidGuid(&hid);

        // Starts signalled for the first scan.
        const HANDLE arrival = CreateEventW(nullptr, FALSE, TRUE, nullptr);
        if (!arrival) return 0;
        CM_NOTIFY_FILTER filter{};
        filter.cbSize = sizeof(filter);
        filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
        filter.u.DeviceInterface.ClassGuid = hid;
        HCMNOTIFICATION notification = nullptr;
        const bool notified = CM_Register_Notification(&filter, arrival, &OnHidArrival, &notification) == CR_SUCCESS;
        const DWORD rescanInterval = notified ? INFINITE : 2000;

        std::vector<std::unique_ptr<Controller>> controllers;
        std::vector<HANDLE> waits;
        for (;;) {
            waits.assign(1, arrival);
            for (const auto& controller : controllers)
                waits.push_back(controller->ReadEvent());

            const DWORD signalled = WaitForMultipleObjects(static_cast<DWORD>(waits.size()), waits.data(), FALSE, rescanInterval);
            if (signalled == WAIT_OBJECT_0 || signalled == WAIT_TIMEOUT) {
                OpenNewControllers(controllers, hid);
            } else if (signalled > WAIT_OBJECT_0 && signalled < WAIT_OBJECT_0 + waits.size()) {
                const auto controller = controllers.begin() + (signalled - WAIT_OBJECT_0 - 1);
                if (!(*controller)->CompleteRead()) controllers.erase(controller);
            } else {
                return 0;
            }

            std::uint32_t buttons = 0;
            for (const auto& controller : controllers)
                buttons |= controller->Buttons();
            InterlockedExchange(&shared->buttons, static_cast<LONG>(buttons));
            InterlockedExchange(&shared->connected, controllers.empty() ? 0 : 1);
        }
    }

    void StartReader() {
        // The reader never ends, so it keeps its module loaded.
        HMODULE module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&ReadControllers), &module)) return;
        if (const HANDLE thread = CreateThread(nullptr, 0, &ReadControllers, nullptr, 0, nullptr)) CloseHandle(thread);
    }
} // namespace

namespace PlayStationGamepad {
    State Read() {
        SharedState* const shared = Shared();
        if (!shared) return {};
        if (!shared->readerStarted && InterlockedCompareExchange(&shared->readerStarted, 1, 0) == 0) StartReader();
        return {shared->connected != 0, static_cast<std::uint32_t>(shared->buttons)};
    }
} // namespace PlayStationGamepad
