#pragma once

// Paladins (8.1.5838.0) SDK
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <locale>
#include "../src/Game/EngineTls.h"

#ifdef _MSC_VER
#pragma pack(push, 0x4)
#endif


inline PBYTE GName = 0;


namespace SDK
{
template<typename Fn>
inline Fn GetVFunction(const void *instance, std::size_t index)
{
	auto vtable = *reinterpret_cast<const void***>(const_cast<void*>(instance));
	return reinterpret_cast<Fn>(vtable[index]);
}

template<class T>
struct TArray
{
	friend struct FString;

public:
	inline TArray()
	{
		Data = nullptr;
		Count = Max = 0;
	};

	inline size_t Num() const
	{
		return Count;
	};

	inline T& operator[](size_t i)
	{
		return Data[i];
	};

	inline const T& operator[](size_t i) const
	{
		return Data[i];
	};

	inline bool IsValidIndex(size_t i) const
	{
		return i < Num();
	}

	inline T& GetByIndex(size_t i)
	{
		return Data[i];
	}

	inline const T& GetByIndex(size_t i) const
	{
		return Data[i];
	}

private:
	T* Data;
	int32_t Count;
	int32_t Max;
};

// UE3's TMap is a TSet of key/value pairs.  The generated SDK previously
// emitted every MapProperty as 0x48 bytes of opaque padding, which made maps
// impossible to inspect without guessing at their storage on each use.  This
// deliberately exposes a read-only view of the native layout; mutating a game
// map still belongs to the engine because its hashing and allocators are not
// represented here.
template<class KeyType, class ValueType>
struct TMap
{
	struct PairType
	{
		KeyType Key;
		ValueType Value;
	};

	struct ElementType
	{
		PairType Pair;
		int32_t HashNextId;
		int32_t HashIndex;
	};

	inline const ElementType* GetElements() const
	{
		return Elements;
	}

	inline int32_t GetMaxIndex() const
	{
		return ElementCount;
	}

	inline int32_t Num() const
	{
		return ElementCount - NumFreeIndices;
	}

	inline int32_t GetCapacity() const
	{
		return ElementCapacity;
	}

	inline int32_t GetAllocationBitCount() const
	{
		return AllocationNumBits;
	}

	inline int32_t GetAllocationBitCapacity() const
	{
		return AllocationMaxBits;
	}

	inline int32_t GetFreeCount() const
	{
		return NumFreeIndices;
	}

	inline const uint32_t* GetAllocationData() const
	{
		return AllocationIndirectData ? AllocationIndirectData : AllocationInlineData;
	}

	template<class KeyPredicate>
	inline const ValueType* FindByHash(uint32_t keyHash, const KeyPredicate& matches) const
	{
		if (!Elements || ElementCount <= 0 || ElementCapacity < ElementCount ||
			HashSize <= 0 || (HashSize & (HashSize - 1)) != 0)
		{
			return nullptr;
		}

		const uint32_t* allocationData = GetAllocationData();
		if (!Hash && HashSize != 1) return nullptr;
		const int32_t* hashData = Hash ? Hash : &InlineHash;
		if (!allocationData || !hashData) return nullptr;

		const int32_t bucket = static_cast<int32_t>(keyHash & static_cast<uint32_t>(HashSize - 1));
		int32_t elementIndex = hashData[bucket];
		for (int32_t hop = 0; elementIndex != -1 && hop < ElementCount; ++hop)
		{
			if (elementIndex < 0 || elementIndex >= ElementCount) return nullptr;

			const uint32_t unsignedIndex = static_cast<uint32_t>(elementIndex);
			if ((allocationData[unsignedIndex >> 5u] & (1u << (unsignedIndex & 31u))) == 0)
			{
				return nullptr;
			}

			const ElementType& element = Elements[elementIndex];
			if (element.HashIndex != bucket) return nullptr;
			if (matches(element.Pair.Key)) return &element.Pair.Value;
			elementIndex = element.HashNextId;
		}

		return nullptr;
	}

private:
	// TSparseArray<TSetElement<PairType>>::Data
	ElementType* Elements;
	int32_t ElementCount;
	int32_t ElementCapacity;

	// TSparseArray allocation flags (TBitArray<TInlineAllocator<4>>).
	// TInlineAllocator lays out its inline storage before the secondary
	// allocator, whose only state here is the indirect allocation pointer.
	uint32_t AllocationInlineData[4];
	uint32_t* AllocationIndirectData;
	int32_t AllocationNumBits;
	int32_t AllocationMaxBits;
	int32_t FirstFreeIndex;
	int32_t NumFreeIndices;

	// TSet's inline/heap hash table.  Iteration does not need either value.
	int32_t InlineHash;
	int32_t* Hash;
	int32_t HashSize;
};

static_assert(sizeof(TMap<int32_t, int32_t>) == 0x48, "Unexpected UE3 TMap layout");

template<class T>
struct TAntiCheatArray
{
	friend struct FString;
private:
	uintptr_t Decrypt(size_t i) {
		return reinterpret_cast<uintptr_t>(Data[i]) ^ GetXorKey(i);
	}

	T GetData(size_t i) {
		return reinterpret_cast<T>(Decrypt(i));
	}

public:
	TAntiCheatArray()
	{
		Data = nullptr;
		Count = Unk00 = 0;
	};

	size_t Num() const
	{
		return Count;
	};

	T operator[](size_t i)
	{
		return GetData(i);
	};

	T GetByIndex(size_t i)
	{
		return GetData(i);
	}

	bool IsValidIndex(size_t i)
	{
		uintptr_t addr = Decrypt(i);
		if (addr == NULL || IsBadReadPtr((void*)addr, 1))
			return false;
		return i < Num();
	}

private:
	T* Data;
	__int32 Unk00;
	__int32 Count;
};

struct FString : private TArray<wchar_t>
{
	inline FString()
	{
	}

	FString(const wchar_t* other)
	{
		Max = Count = *other ? std::wcslen(other) + 1 : 0;

		if (Count)
		{
			Data = const_cast<wchar_t*>(other);
		}
	};

	inline bool IsValid() const
	{
		return Data != nullptr;
	}

	inline const wchar_t* c_str() const
	{
		return Data;
	}

	std::string ToString() const
	{
		auto length = std::wcslen(Data);

		std::string str(length, '\0');

		std::use_facet<std::ctype<wchar_t>>(std::locale()).narrow(Data, Data + length, '?', &str[0]);

		return str;
	}
};

template<class TEnum>
class TEnumAsByte
{
public:
	inline TEnumAsByte()
	{
	}

	inline TEnumAsByte(TEnum _value)
		: value(static_cast<uint8_t>(_value))
	{
	}

	explicit inline TEnumAsByte(int32_t _value)
		: value(static_cast<uint8_t>(_value))
	{
	}

	explicit inline TEnumAsByte(uint8_t _value)
		: value(_value)
	{
	}

	inline operator TEnum() const
	{
		return (TEnum)value;
	}

	inline TEnum GetValue() const
	{
		return (TEnum)value;
	}

private:
	uint8_t value;
};

class FNameEntry
{
	static const auto NAME_WIDE_MASK = 0x1;
	static const auto NAME_INDEX_SHIFT = 1;

public:
	uint64_t Flags;
	uint32_t Index;
	char UnknownData00[0x08];
	char Name[1024];

	int32_t GetIndex() const
	{
		return Index >> NAME_INDEX_SHIFT;
	}

	bool IsWide() const
	{
		return Index & NAME_WIDE_MASK;
	}

	const char* GetAnsiName() const
	{
		return Name;
	}

	std::string GetName() const
	{
		return Name;
	}
};

struct FName
{
	int32_t Index;
	int32_t Number;

	inline FName()
		: Index(0),
		  Number(0)
	{
	};

	inline FName(int32_t i)
		: Index(i),
		  Number(0)
	{
	};

	FName(const char* nameToFind)
		: Index(0),
		  Number(0)
	{
		static std::set<size_t> cache;

		// Compared in place: a string copy of every entry made a lookup cost
		// tens of milliseconds.
		for (auto i : cache)
		{
			if (std::strcmp(GetGlobalNames()[i]->GetAnsiName(), nameToFind) == 0)
			{
				Index = i;

				return;
			}
		}

		for (auto i = 0u; i < GetGlobalNames().Num(); ++i)
		{
			if (GetGlobalNames()[i] != nullptr)
			{
				if (std::strcmp(GetGlobalNames()[i]->GetAnsiName(), nameToFind) == 0)
				{
					cache.insert(i);

					Index = i;

					return;
				}
			}
		}
	};

	static TAntiCheatArray<FNameEntry*>* GNames;
	static inline TAntiCheatArray<FNameEntry*>& GetGlobalNames()
	{
		return *GNames;
	};

	inline std::string GetName() const
	{
		return GetGlobalNames()[Index]->GetName();
	};

	inline bool operator==(const FName& other) const
	{
		return Index == other.Index;
	};
};

template<class ValueType>
inline const ValueType* FindMapValueByName(const TMap<FName, ValueType>& map, const FName& key)
{
	if (key.Index < 0 || key.Number < 0) return nullptr;
	return map.FindByHash(static_cast<uint32_t>(key.Index), [&key](const FName& candidate)
	{
		return candidate.Index == key.Index && candidate.Number == key.Number;
	});
}

class UObject;

class FScriptInterface
{
private:
	UObject* ObjectPointer;
	void* InterfacePointer;

public:
	inline UObject* GetObject() const
	{
		return ObjectPointer;
	}

	inline UObject*& GetObjectRef()
	{
		return ObjectPointer;
	}

	inline void* GetInterface() const
	{
		return ObjectPointer != nullptr ? InterfacePointer : nullptr;
	}
};

template<class InterfaceType>
class TScriptInterface : public FScriptInterface
{
public:
	inline InterfaceType* operator->() const
	{
		return (InterfaceType*)GetInterface();
	}

	inline InterfaceType& operator*() const
	{
		return *((InterfaceType*)GetInterface());
	}

	inline operator bool() const
	{
		return GetInterface() != nullptr;
	}
};

struct FScriptDelegate
{
	unsigned char UnknownData[0x10];
};
}

#ifdef _MSC_VER
#pragma pack(pop)
#endif
