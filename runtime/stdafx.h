#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <intrin.h>
#include <locale>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <variant>
#include <vector>
#include <xmmintrin.h>

#include <d3d11.h>
#include <detours.h>

#define IMGUI_DEFINE_MATH_OPERATORS
#include "ext/imgui/imgui.h"
#include "ext/json.hpp"
