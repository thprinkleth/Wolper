#include "FireModes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <type_traits>

#include "src/Game/FlashEvents.h"
#include "src/Game/LiveObjects.h"
#include "src/Platform/ReadableMemory.h"

namespace FireModes {
    namespace {
        using FlashEvents::EventCode;
        using FlashEvents::RingSize;

        constexpr int MaximumFireModes = 16;
        constexpr int DeviceSlots = static_cast<int>(std::extent_v<decltype(ATgPawn::m_EquippedDevices)>);

        static_assert(static_cast<int>(EWeaponFireType::EWFT_InstantHit) == 0);
        static_assert(std::extent_v<decltype(ATgPawn::r_nFlashEvent)> == RingSize);

        LiveObjects::ClassName pawnClass{"TgPawn"};
        LiveObjects::ClassName deviceClass{"TgDevice"};
        LiveObjects::ClassName deviceFormClass{"TgDeviceForm"};
        LiveObjects::ClassName deviceFireClass{"TgDeviceFire"};

        // Every shot asks again, so a mode read once is kept while its pawn holds the same device and form.
        struct CacheEntry {
            const ATgPawn* pawn = nullptr;
            int pawnId = 0;
            int slot = -1;
            int deviceId = 0;
            int fireMode = -1;
            const ATgDevice* device = nullptr;
            const UTgDeviceForm* form = nullptr;
            Mode value{};
        };

        std::array<CacheEntry, 64> cache{};
        std::size_t cached = 0;
        std::size_t next = 0;

        ATgDevice* EquippedDevice(ATgPawn* pawn, int slot, int deviceId) {
            const auto holds = [&](int index) {
                ATgDevice* device = pawn->m_EquippedDevices[index];
                return LiveObjects::LiveAs(device, deviceClass) && device->r_nDeviceId == deviceId ? device : nullptr;
            };
            if (ATgDevice* device = holds(slot)) return device;
            for (int index = 0; index < DeviceSlots; ++index) {
                if (index == slot) continue;
                if (ATgDevice* device = holds(index)) return device;
            }
            return nullptr;
        }

        const UTgDeviceFire* DeviceFire(ReadableMemory::RegionCache& memory, ATgDevice* device, int fireMode) {
            LiveObjects::ArrayView<UTgDeviceFire*> modes{};
            std::memcpy(&modes, &device->m_FireMode, sizeof(modes));
            if (!modes.data || modes.count <= fireMode || modes.count > MaximumFireModes || modes.capacity < modes.count || !memory.IsReadable(modes.data, static_cast<std::size_t>(modes.count) * sizeof(*modes.data))) return nullptr;

            UTgDeviceFire* fire = nullptr;
            std::memcpy(&fire, modes.data + fireMode, sizeof(fire));
            return LiveObjects::LiveAs(fire, deviceFireClass) ? fire : nullptr;
        }

        template<typename T>
        bool ReadNative(ReadableMemory::RegionCache& memory, std::uintptr_t address, std::size_t offset, T& value) {
            if (!address || offset > (std::numeric_limits<std::uintptr_t>::max)() - address) return false;
            const auto* source = reinterpret_cast<const void*>(address + offset);
            if (!memory.IsReadable(source, sizeof(T))) return false;
            std::memcpy(&value, source, sizeof(T));
            return true;
        }

        Mode FormMode(ReadableMemory::RegionCache& memory, ATgPawn* pawn, int slot, int deviceId, int fireMode) {
            if (slot >= static_cast<int>(std::size(pawn->c_EquipForm))) return {};
            UTgDeviceForm* const form = pawn->c_EquipForm[slot];
            if (!LiveObjects::LiveAs(form, deviceFormClass) || form->PawnOwner != pawn || form->c_EquipDeviceInfo.nDeviceId != deviceId) return {};

            LiveObjects::ArrayView<FModeData> modes{};
            static_assert(sizeof(modes) == sizeof(form->ModeDatas));
            static_assert(sizeof(FModeData) == 0x28);
            std::memcpy(&modes, &form->ModeDatas, sizeof(modes));
            if (!modes.data || modes.count <= fireMode || modes.count > MaximumFireModes || modes.capacity < modes.count || !memory.IsReadable(modes.data, static_cast<std::size_t>(modes.count) * sizeof(*modes.data))) return {};

            // UTgDeviceForm initialization (0x14106e8d0) builds ModeDatas in the order of this native setup
            // vector. Its mode setup is also consumed by UTgDeviceFire initialization, even with no device actor.
            std::uintptr_t setup = 0;
            static_assert(sizeof(setup) == sizeof(form->m_pAmSetup));
            std::memcpy(&setup, &form->m_pAmSetup, sizeof(setup));

            std::uintptr_t begin = 0;
            std::uintptr_t end = 0;
            if (!ReadNative(memory, setup, 0x23C, begin) || !ReadNative(memory, setup, 0x244, end) || !begin || end < begin) return {};

            const auto bytes = end - begin;
            if (bytes % sizeof(std::uintptr_t) != 0 || bytes / sizeof(std::uintptr_t) != static_cast<std::size_t>(modes.count)) return {};

            std::uintptr_t nativeMode = 0;
            int attackType = 0;
            if (!ReadNative(memory, begin, static_cast<std::size_t>(fireMode) * sizeof(nativeMode), nativeMode) || !ReadNative(memory, nativeMode, 0x120, attackType)) return {};

            FModeData mode{};
            std::memcpy(&mode, modes.data + fireMode, sizeof(mode));
            return DecodeClientMode(attackType, mode.c_fEffectRadius, mode.c_fMaxRange);
        }

        EventCode CodeOf(int packedEvent) {
            return static_cast<EventCode>((static_cast<std::uint32_t>(packedEvent) >> 16) & 0xffu);
        }
    } // namespace

    Mode Read(ReadableMemory::RegionCache& memory, ATgPawn* pawn, int slot, int deviceId, int fireMode) {
        if (slot < 0 || slot >= DeviceSlots || deviceId <= 0 || fireMode < 0 || fireMode >= MaximumFireModes) return {};
        if (!LiveObjects::LiveAs(pawn, pawnClass) || pawn->bDeleteMe) return {};

        const int pawnId = pawn->r_nPawnId;
        const ATgDevice* const equipped = pawn->m_EquippedDevices[slot];
        const UTgDeviceForm* const form = slot < static_cast<int>(std::size(pawn->c_EquipForm)) ? pawn->c_EquipForm[slot] : nullptr;
        for (std::size_t i = 0; i < cached; ++i) {
            const auto& entry = cache[i];
            if (entry.pawn == pawn && entry.pawnId == pawnId && entry.slot == slot && entry.deviceId == deviceId && entry.fireMode == fireMode && entry.device == equipped && entry.form == form) return entry.value;
        }

        Mode result = FormMode(memory, pawn, slot, deviceId, fireMode);
        if (ATgDevice* const device = EquippedDevice(pawn, slot, deviceId)) {
            if (const UTgDeviceFire* fire = DeviceFire(memory, device, fireMode)) {
                result = {true, fire->m_nShotsPerFire, static_cast<int>(fire->m_nFireType.GetValue()), static_cast<bool>(fire->m_bIsAOE), result.maximumRange};
            }
        }

        if (result.valid) {
            cache[next] = {pawn, pawnId, slot, deviceId, fireMode, equipped, form, result};
            next = (next + 1) % cache.size();
            cached = (std::min)(cached + 1, cache.size());
        }
        return result;
    }

    bool RepeatedShots::Take(ReadableMemory::RegionCache& memory, ATgPawn* pawn, std::int64_t sequence, std::int64_t latest, int device, double time, double sinceLastRead) {
        const bool known = sequence_ >= 0 && sequence_ < sequence && latest - sequence_ < RingSize;
        const auto earlier = static_cast<std::size_t>(known ? sequence_ % RingSize : 0);
        const bool earlierOpens = afterStart_;
        const double readSpan = time - readAt_ + sinceLastRead;
        sequence_ = sequence;
        afterStart_ = known && CodeOf(pawn->r_nFlashEvent[earlier]) == EventCode::Start;
        readAt_ = time;

        const auto entry = static_cast<std::size_t>(sequence % RingSize);
        if (!known || CodeOf(pawn->r_nFlashEvent[entry]) != EventCode::Fire || pawn->r_nFlashEvent[earlier] != pawn->r_nFlashEvent[entry]) return false;

        const float refire = pawn->r_vFlashRefireTime[entry];
        if (pawn->r_nFlashFireInfo[earlier] != pawn->r_nFlashFireInfo[entry] || pawn->r_vFlashRefireTime[earlier] != refire || !(refire > readSpan) || (!earlierOpens && !(refire > LongestFlashRead))) return false;

        const auto packed = static_cast<std::uint32_t>(pawn->r_nFlashEvent[entry]);
        return !Read(memory, pawn, static_cast<int>(packed & 0xffu), device, static_cast<int>((packed >> 8) & 0xffu)).Instant();
    }
} // namespace FireModes
