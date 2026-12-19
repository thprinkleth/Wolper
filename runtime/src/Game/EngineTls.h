#pragma once

#include <cstddef>
#include <cstdint>

extern std::uintptr_t engineTlsIndexMask;
std::uintptr_t GetXorKey(std::size_t index);
