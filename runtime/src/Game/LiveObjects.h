#pragma once

#include <cstddef>
#include <cstring>
#include "SDK.hpp"

// Tells whether an engine pointer still leads to a live object of a class. Every raw dereference runs under __try, so a
// stale pointer faults here without VirtualQuery overhead.
namespace LiveObjects {

    struct Registry {
        void** data;
        int unused;
        int count;
    };

    template<class T>
    struct ArrayView {
        T* data;
        int count;
        int capacity;
    };

    static_assert(sizeof(Registry) == sizeof(TAntiCheatArray<UObject*>));
    static_assert(sizeof(ArrayView<void*>) == sizeof(TArray<void*>));

    inline bool ReadObjectIndex(const UObject* object, int* index) noexcept {
        __try {
            *index = object->ObjectInternalInteger;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // A live object's GObjects slot points back at it, guaranteeing it is readable to the end of its class.
    inline bool Registered(const UObject* object) {
        int index = -1;
        if (!object || !UObject::GObjects || !ReadObjectIndex(object, &index) || index < 0) return false;

        Registry registry{};
        std::memcpy(&registry, UObject::GObjects, sizeof(registry));
        if (index >= registry.count || registry.count > 4000000 || !registry.data) return false;

        return UObject::GetGlobalObjects().GetByIndex(index) == object;
    }

    // StaticClass's first call walks all objects; classes here match by name once and by pointer thereafter.
    struct ClassName {
        const char* name;
        const UClass* found = nullptr;
    };

    inline bool NameIs(const UObject* object, const char* name) noexcept {
        __try {
            Registry names{};
            std::memcpy(&names, FName::GNames, sizeof(names));
            const int index = object->Name.Index;
            if (!names.data || index < 0 || index >= names.count || names.count > 4000000) return false;

            const FNameEntry* entry = FName::GetGlobalNames().GetByIndex(index);
            if (!entry || entry->IsWide()) return false;

            for (std::size_t i = 0; i < 128; ++i) {
                if (entry->Name[i] != name[i]) return false;
                if (!name[i]) return true;
            }
            return false;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    inline bool OfClass(const UObject* object, ClassName& wanted) noexcept {
        __try {
            const UClass* cls = object->Class;
            for (int depth = 0; cls && depth < 64; ++depth) {
                if (cls == wanted.found) return true;
                if (!wanted.found && NameIs(cls, wanted.name)) {
                    wanted.found = cls;
                    return true;
                }
                cls = static_cast<const UClass*>(cls->SuperField);
            }
            return false;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    inline bool LiveAs(const UObject* object, ClassName& wanted) {
        return Registered(object) && OfClass(object, wanted);
    }

} // namespace LiveObjects
