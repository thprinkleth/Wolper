#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <functional>
#include <vector>
#include <windows.h>

namespace ModuleScanner {
    inline int HexDigit(char character) {
        if (character >= '0' && character <= '9') return character - '0';
        if (character >= 'A' && character <= 'F') {
            return character - 'A' + 10;
        }
        if (character >= 'a' && character <= 'f') {
            return character - 'a' + 10;
        }
        return -1;
    }

    inline std::vector<int> ParsePattern(const char* text) {
        std::vector<int> bytes;
        if (!text) return bytes;

        while (*text) {
            while (*text && std::isspace(static_cast<unsigned char>(*text))) {
                ++text;
            }
            if (!*text) break;

            if (*text == '?') {
                bytes.push_back(-1);
                ++text;
                if (*text == '?') ++text;
                continue;
            }

            const int high = HexDigit(text[0]);
            const int low = text[1] ? HexDigit(text[1]) : -1;
            if (high < 0 || low < 0) return {};
            bytes.push_back((high << 4) | low);
            text += 2;
        }
        return bytes;
    }

    inline PBYTE GetModuleBase(const wchar_t* moduleName = nullptr) {
        return reinterpret_cast<PBYTE>(GetModuleHandleW(moduleName));
    }

    inline PBYTE FindPattern(const char* pattern, const wchar_t* moduleName = nullptr) {
        PBYTE moduleBase = GetModuleBase(moduleName);
        if (!moduleBase) return nullptr;

        const auto* dosHeader = reinterpret_cast<const IMAGE_DOS_HEADER*>(moduleBase);
        if (dosHeader->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;

        const auto* ntHeaders = reinterpret_cast<const IMAGE_NT_HEADERS*>(moduleBase + dosHeader->e_lfanew);
        if (ntHeaders->Signature != IMAGE_NT_SIGNATURE) return nullptr;

        const std::vector<int> bytes = ParsePattern(pattern);
        constexpr std::size_t kIgnoredImageEdge = 0x1000;
        const std::size_t imageSize = ntHeaders->OptionalHeader.SizeOfImage;
        if (bytes.empty() || imageSize <= 2 * kIgnoredImageEdge) {
            return nullptr;
        }

        PBYTE scanStart = moduleBase + kIgnoredImageEdge;
        const std::size_t scanSize = imageSize - 2 * kIgnoredImageEdge;
        if (bytes.size() > scanSize) return nullptr;

        const auto matchesAt = [&](std::size_t offset) {
            for (std::size_t index = 0; index < bytes.size(); ++index) {
                if (bytes[index] >= 0 && scanStart[offset + index] != bytes[index]) return false;
            }
            return true;
        };

        // Signatures mostly open with bytes as common as 48, so the scan looks for the
        // longest run without wildcards instead; scans run on the game thread at startup.
        std::size_t anchorOffset = 0;
        std::size_t anchorLength = 0;
        for (std::size_t index = 0, runStart = 0; index < bytes.size(); ++index) {
            if (bytes[index] < 0) {
                runStart = index + 1;
            } else if (index + 1 - runStart > anchorLength) {
                anchorOffset = runStart;
                anchorLength = index + 1 - runStart;
            }
        }
        if (anchorLength == 0) return scanStart;

        std::vector<BYTE> anchor;
        for (std::size_t index = anchorOffset; index < anchorOffset + anchorLength; ++index) {
            anchor.push_back(static_cast<BYTE>(bytes[index]));
        }
        const std::boyer_moore_horspool_searcher searcher(anchor.begin(), anchor.end());
        const PBYTE windowBegin = scanStart + anchorOffset;
        const PBYTE windowEnd = scanStart + (scanSize - bytes.size()) + anchorOffset + anchorLength;
        for (PBYTE from = windowBegin;;) {
            const PBYTE hit = std::search(from, windowEnd, searcher);
            if (hit == windowEnd) return nullptr;
            const std::size_t offset = static_cast<std::size_t>(hit - windowBegin);
            if (matchesAt(offset)) return scanStart + offset;
            from = hit + 1;
        }
    }
} // namespace ModuleScanner
