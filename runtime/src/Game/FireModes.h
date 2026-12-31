#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace SDK {
    class ATgPawn;
} // namespace SDK
namespace ReadableMemory {
    class RegionCache;
} // namespace ReadableMemory

// What a device's fire mode shoots, read from the pawn's equipped device, or where the client has no device
// actor (other players' devices online), from its device form and the native setup the form was built from.
namespace FireModes {
    struct Mode {
        bool valid = false;
        int shotsPerFire = 0;
        int type = -1; // EWeaponFireType.
        bool aoe = false;
        float maximumRange = 0.0f;

        bool Instant() const {
            return valid && type == 0;
        }

        // How many projectiles one fire event of this mode shoots; a FireMulti event counts its own.
        unsigned Projectiles(std::uint32_t packedEvent, bool multi) const {
            const auto projectiles = static_cast<unsigned>(std::clamp(shotsPerFire, 1, 64));
            return multi ? (std::max)(projectiles, std::clamp(packedEvent >> 24, 1u, 64u)) : projectiles;
        }
    };

    inline Mode DecodeClientMode(const int attackType, const float effectRadius, const float maximumRange) {
        if (!std::isfinite(effectRadius) || effectRadius < 0.0f || !std::isfinite(maximumRange) || maximumRange < 0.0f) return {};

        int type = -1;
        // UTgDeviceFire's native initializer (0x14106d580), mirrored only for
        // unconditional instant/projectile cases. Cosmetic FxInstantFire is
        // not the weapon's fire type; unverified/custom cases stay excluded.
        switch (attackType) {
            case 0x55:
            case 0x271F:
            case 0x2730:
                type = 0;
                break;
            case 0xB1:
            case 0x280B:
                type = 1;
                break;
            default:
                return {};
        }

        return {true, 0, type, effectRadius > 1.0f, maximumRange};
    }

    // Game thread. Returns an invalid mode when nothing could be read.
    Mode Read(ReadableMemory::RegionCache& memory, SDK::ATgPawn* pawn, int slot, int deviceId, int fireMode);

    // The longest a pawn's events may wait to be read for RepeatedShots to tell them apart, in seconds.
    constexpr float LongestFlashRead = 0.25f;

    // Follows the flash events of one equip slot. The server flashes one projectile shot twice when the shooter's spawn
    // request arrives after its own fire (TgDevice.ProjectileFire, then the queued spawn).
    class RepeatedShots {
    public:
        // Takes each of the slot's events in order and tells whether it repeats the shot before it. The newest event on
        // the pawn is `latest`, and `sinceLastRead` how long before `time` the pawn was read last.
        bool Take(ReadableMemory::RegionCache& memory, SDK::ATgPawn* pawn, std::int64_t sequence, std::int64_t latest, int device, double time, double sinceLastRead);

    private:
        std::int64_t sequence_ = -1;
        bool afterStart_ = false;
        double readAt_ = 0.0;
    };
} // namespace FireModes
