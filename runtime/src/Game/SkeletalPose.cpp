#include "SkeletalPose.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>

#include "SDK.hpp"
#include "src/Platform/ReadableMemory.h"

namespace SkeletalPose {
    namespace {
        constexpr int MaximumBones = 2048;

        template<typename T>
        struct ArrayView {
            T* data = nullptr;
            std::int32_t count = 0;
            std::int32_t capacity = 0;
        };

        template<typename T>
        bool ReadArray(const TArray<T>& source, ArrayView<T>& result, ReadableMemory::RegionCache& memory) {
            static_assert(sizeof(result) == sizeof(source));
            std::memcpy(&result, &source, sizeof(result));
            return result.count > 0 && result.count <= MaximumBones && result.capacity >= result.count && memory.IsReadable(result.data, static_cast<std::size_t>(result.count) * sizeof(T));
        }

        bool Finite(const FVector& v) {
            return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z);
        }

        bool Finite(const FMatrix& m) {
            for (const auto* row : {&m.XPlane, &m.YPlane, &m.ZPlane, &m.WPlane})
                if (!Finite(FVector{row->X, row->Y, row->Z}) || !std::isfinite(row->W)) return false;
            return true;
        }

        int BoneIndex(const USkeletalMesh* mesh, const FName& bone, ReadableMemory::RegionCache& memory) {
            TMap<FName, int> map;
            static_assert(sizeof(map) == sizeof(mesh->UnknownData00));
            std::memcpy(&map, mesh->UnknownData00, sizeof(map));
            const auto count = map.GetMaxIndex();
            if (count <= 0 || count > MaximumBones || map.GetCapacity() < count || map.GetAllocationBitCount() < count || map.GetAllocationBitCount() > MaximumBones || map.GetAllocationBitCapacity() < map.GetAllocationBitCount()) return -1;
            const auto* entries = map.GetElements();
            const auto* allocated = map.GetAllocationData();
            if (!memory.IsReadable(entries, static_cast<std::size_t>(count) * sizeof(*entries)) || !memory.IsReadable(allocated, ((static_cast<std::size_t>(count) + 31) / 32) * sizeof(*allocated))) return -1;
            // Only the bounded name table is visited; no skeleton traversal or
            // bone evaluation is needed. Sparse allocation holes are skipped.
            for (int index = 0; index < count; ++index) {
                if (!(allocated[index / 32] & (1u << (index % 32)))) continue;
                const auto& pair = entries[index].Pair;
                if (pair.Key.Index == bone.Index && pair.Key.Number == bone.Number) return pair.Value;
            }
            return -1;
        }

        FMatrix BoneMatrix(const FBoneAtom& atom) {
            const auto q = atom.Rotation;
            const float s = atom.Scale;
            FMatrix m{};
            m.WPlane.X = atom.Translation.X;
            m.WPlane.Y = atom.Translation.Y;
            m.WPlane.Z = atom.Translation.Z;
            m.WPlane.W = 1;
            m.XPlane.X = s * (1 - 2 * (q.Y * q.Y + q.Z * q.Z));
            m.XPlane.Y = s * 2 * (q.X * q.Y + q.W * q.Z);
            m.XPlane.Z = s * 2 * (q.X * q.Z - q.W * q.Y);
            m.YPlane.X = s * 2 * (q.X * q.Y - q.W * q.Z);
            m.YPlane.Y = s * (1 - 2 * (q.X * q.X + q.Z * q.Z));
            m.YPlane.Z = s * 2 * (q.Y * q.Z + q.W * q.X);
            m.ZPlane.X = s * 2 * (q.X * q.Z + q.W * q.Y);
            m.ZPlane.Y = s * 2 * (q.Y * q.Z - q.W * q.X);
            m.ZPlane.Z = s * (1 - 2 * (q.X * q.X + q.Y * q.Y));
            return m;
        }

        bool ValidAtom(const FBoneAtom& atom) {
            const auto q = atom.Rotation;
            const float norm = q.X * q.X + q.Y * q.Y + q.Z * q.Z + q.W * q.W;
            return Finite(atom.Translation) && std::isfinite(atom.Scale) && std::abs(atom.Scale) >= 1e-6f && std::isfinite(norm) && std::abs(norm - 1.f) <= .01f;
        }

        // The inverse of an affine row-vector transform.
        std::optional<FMatrix> Inverse(const FMatrix& m) {
            const auto &a = m.XPlane, &b = m.YPlane, &c = m.ZPlane, &w = m.WPlane;
            const float determinant = a.X * (b.Y * c.Z - b.Z * c.Y) - a.Y * (b.X * c.Z - b.Z * c.X) + a.Z * (b.X * c.Y - b.Y * c.X);
            if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12f) return std::nullopt;
            const auto plane = [determinant](float x, float y, float z) {
                FPlane result{};
                result.X = x / determinant;
                result.Y = y / determinant;
                result.Z = z / determinant;
                return result;
            };
            FMatrix result{};
            result.XPlane = plane(b.Y * c.Z - b.Z * c.Y, a.Z * c.Y - a.Y * c.Z, a.Y * b.Z - a.Z * b.Y);
            result.YPlane = plane(b.Z * c.X - b.X * c.Z, a.X * c.Z - a.Z * c.X, a.Z * b.X - a.X * b.Z);
            result.ZPlane = plane(b.X * c.Y - b.Y * c.X, a.Y * c.X - a.X * c.Y, a.X * b.Y - a.Y * b.X);
            const auto& r = result;
            result.WPlane.X = -(w.X * r.XPlane.X + w.Y * r.YPlane.X + w.Z * r.ZPlane.X);
            result.WPlane.Y = -(w.X * r.XPlane.Y + w.Y * r.YPlane.Y + w.Z * r.ZPlane.Y);
            result.WPlane.Z = -(w.X * r.XPlane.Z + w.Y * r.YPlane.Z + w.Z * r.ZPlane.Z);
            result.WPlane.W = 1;
            return result;
        }

        FMatrix Compose(const FMatrix& local, const FMatrix& parent) {
            const auto row = [&](const FPlane& p) {
                FPlane result{};
                result.X = p.X * parent.XPlane.X + p.Y * parent.YPlane.X + p.Z * parent.ZPlane.X + p.W * parent.WPlane.X;
                result.Y = p.X * parent.XPlane.Y + p.Y * parent.YPlane.Y + p.Z * parent.ZPlane.Y + p.W * parent.WPlane.Y;
                result.Z = p.X * parent.XPlane.Z + p.Y * parent.YPlane.Z + p.Z * parent.ZPlane.Z + p.W * parent.WPlane.Z;
                result.W = p.W;
                return result;
            };
            return {row(local.XPlane), row(local.YPlane), row(local.ZPlane), row(local.WPlane)};
        }
    } // namespace

    bool IsRegistered(const SDK::UObject* object, const std::size_t size, ReadableMemory::RegionCache& memory) {
        if (!memory.IsReadable(object, size) || !UObject::GObjects || !memory.IsReadable(UObject::GObjects, sizeof(*UObject::GObjects))) return false;
        const int index = object->ObjectInternalInteger;
        const auto count = UObject::GetGlobalObjects().Num();
        if (index < 0 || static_cast<std::size_t>(index) >= count || count > 16000000) return false;
        std::uintptr_t entries = 0;
        std::memcpy(&entries, UObject::GObjects, sizeof(entries));
        const auto offset = static_cast<std::uintptr_t>(index) * sizeof(UObject*);
        if (!entries || offset > std::numeric_limits<std::uintptr_t>::max() - entries || !memory.IsReadable(reinterpret_cast<const void*>(entries + offset), sizeof(UObject*))) return false;
        return UObject::GetGlobalObjects().GetByIndex(index) == object;
    }

    bool ReadBoneTransform(USkeletalMeshComponent* mesh, const FName& bone, FMatrix& world, ReadableMemory::RegionCache& memory) {
        if (bone.Index <= 0 || bone.Number < 0 || !IsInstance(mesh, USkeletalMeshComponent::StaticClass(), sizeof(*mesh), memory) || !IsInstance(mesh->SkeletalMesh, USkeletalMesh::StaticClass(), sizeof(*mesh->SkeletalMesh), memory)) return false;
        int index = BoneIndex(mesh->SkeletalMesh, bone, memory);
        if (index < 0 || index >= MaximumBones) return false;
        auto* pose = mesh;
        if (mesh->ParentAnimComponent) {
            ArrayView<int> mapping;
            if (!ReadArray(mesh->ParentBoneMap, mapping, memory) || index >= mapping.count || !IsInstance(mesh->ParentAnimComponent, USkeletalMeshComponent::StaticClass(), sizeof(*mesh->ParentAnimComponent), memory)) return false;
            index = mapping.data[index];
            pose = mesh->ParentAnimComponent;
            if (pose == mesh) return false;
        }
        ArrayView<FBoneAtom> poses;
        if (!ReadArray(pose->SpaceBases, poses, memory) || index < 0 || index >= poses.count) return false;
        FBoneAtom atom;
        std::memcpy(&atom, poses.data + index, sizeof(atom));
        if (!ValidAtom(atom) || !Finite(mesh->LocalToWorld)) return false;
        // Native GetBoneMatrix uses the parent's pose but this component's
        // LocalToWorld. Keeping that distinction matters for attached skins.
        const auto result = Compose(BoneMatrix(atom), mesh->LocalToWorld);
        if (!Finite(result)) return false;
        world = result;
        return true;
    }

    bool ReadReferenceBoneTransform(USkeletalMeshComponent* mesh, const FName& bone, FMatrix& component, ReadableMemory::RegionCache& memory) {
        if (bone.Index <= 0 || bone.Number < 0 || !IsInstance(mesh, USkeletalMeshComponent::StaticClass(), sizeof(*mesh), memory) || !IsInstance(mesh->SkeletalMesh, USkeletalMesh::StaticClass(), sizeof(*mesh->SkeletalMesh), memory)) return false;
        const int index = BoneIndex(mesh->SkeletalMesh, bone, memory);
        ArrayView<FBoneAtom> inverses;
        if (index < 0 || !ReadArray(mesh->SkeletalMesh->RefBasesInvMatrix, inverses, memory) || index >= inverses.count) return false;
        FBoneAtom atom;
        std::memcpy(&atom, inverses.data + index, sizeof(atom));
        if (!ValidAtom(atom)) return false;
        // Skinning maps the reference pose to the identity, so each stored
        // inverse inverts to that bone's reference transform.
        const auto result = Inverse(BoneMatrix(atom));
        if (!result || !Finite(*result)) return false;
        component = *result;
        return true;
    }

    bool IsInstance(const SDK::UObject* object, const SDK::UClass* expected, const std::size_t size, ReadableMemory::RegionCache& memory) {
        if (!expected || !IsRegistered(object, size, memory)) return false;
        const auto* type = object->Class;
        for (unsigned depth = 0; type && depth < 64; ++depth) {
            if (type == expected) return true;
            type = static_cast<const UClass*>(type->SuperField);
        }
        return false;
    }
} // namespace SkeletalPose
