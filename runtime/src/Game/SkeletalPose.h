#pragma once

#include <cstddef>

namespace SDK {
    class UObject;
    class UClass;
    class USkeletalMeshComponent;
    struct FName;
    struct FMatrix;
} // namespace SDK
namespace ReadableMemory {
    class RegionCache;
}

namespace SkeletalPose {
    // Reads only. The caller owns a synchronous game-thread memory cache and
    // must reset it between passes; no engine pointer is retained here.
    bool IsRegistered(const SDK::UObject* object, std::size_t size, ReadableMemory::RegionCache& memory);
    bool IsInstance(const SDK::UObject* object, const SDK::UClass* expected, std::size_t size, ReadableMemory::RegionCache& memory);
    bool ReadBoneTransform(SDK::USkeletalMeshComponent* mesh, const SDK::FName& bone, SDK::FMatrix& world, ReadableMemory::RegionCache& memory);
    // The bone's reference (bind) pose in the mesh's own component space, from
    // its skeletal mesh rather than any animated or parent pose.
    bool ReadReferenceBoneTransform(SDK::USkeletalMeshComponent* mesh, const SDK::FName& bone, SDK::FMatrix& component, ReadableMemory::RegionCache& memory);
} // namespace SkeletalPose
