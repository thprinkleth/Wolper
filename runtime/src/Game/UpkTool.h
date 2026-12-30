#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "ext/json.hpp"

// Tempest's game-file reader (the methods of its "upk serve"), built into the DLLs that link WolperUpkTool. It
// reads the player's own game files.
namespace UpkTool {
    struct Reply {
        std::string error; // Empty on success.
        nlohmann::json result;
        std::vector<std::vector<std::uint8_t>> payloads; // Binary results, which the result names as {"$bin": index}.
    };

    // A reply with its result still JSON text, for a caller that parses it outside its own locks.
    struct UnparsedReply {
        std::string error;
        std::string result;
        std::vector<std::vector<std::uint8_t>> payloads;

        Reply Parse() &&;
    };

    // <game>\ChaosGame\CookedPCConsole, beside the running game.
    std::filesystem::path CookedFolder();
    std::string Utf8(const std::filesystem::path& path);
    // Changes with the reader's code, so answers kept from another reader are left behind.
    std::uint64_t ReaderStamp();

#ifdef __EMSCRIPTEN__
    // The browser's readers run in workers of their own: this starts their hosts, once, on the page's main thread.
    void StartWebReader();
#else
    // One Wwise medium of a sound package as samples, with no session and on any thread: "channels", one or two, and
    // "sampleRate", with 32-bit floats as the payload, each channel's after the one before.
    Reply ReadSound(const std::string& path, std::uint64_t offset, std::size_t size);

    // What this module's readers take from their next call on: each at most this many threads for one call, the
    // caller's among them, and this many bytes in each of its caches of packages.
    void LimitReaders(std::size_t threads, std::size_t keptBytes);
    inline constexpr std::size_t NoLimit = SIZE_MAX;
#endif

    // The game's folder open in a reader, opened at its first call, as a caller whose answers are all kept elsewhere
    // never needs it. One thread at a time unless CallsSideBySide; calls run on the caller's thread. Destroying it
    // frees everything it read.
    class Session {
    public:
        // Lines that answer no call: the readers' progress reports, on whichever thread is calling.
        using Events = std::function<void(const nlohmann::json& line)>;
        // `readers` side by side, three at most, each started by the first call that finds the others busy, and each
        // with memory of its own: over a gigabyte more while a match's files are read. The browser's are the page's,
        // however many a session asks for.
        explicit Session(Events events = {}, std::size_t readers = 1);
        ~Session();
        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;

        Reply Call(const char* method, const nlohmann::json& params);
        UnparsedReply CallUnparsed(const char* method, const nlohmann::json& params);
        // After the first call has returned, calls may come from several threads at once: there are several readers,
        // each with its own memory, where one reader's threads would wait on its heap's one lock.
        [[nodiscard]] bool CallsSideBySide() const;
        [[nodiscard]] bool Opened() const {
            return opened_;
        }
        // The game's folder could not be opened; every call answers that.
        [[nodiscard]] bool HasStopped() const {
            return !error_.empty();
        }

    private:
        void Open();
        UnparsedReply Send(const char* method, const nlohmann::json& params);

        Events events_;
#ifndef __EMSCRIPTEN__
        struct Pool;
        std::unique_ptr<Pool> readers_;
#endif
        std::string error_;
        bool opened_ = false;
    };

    // The game's data tables alone (mcts.find, mcts.rows, mcts.rowFull, mcts.usages), for a caller that reads no
    // packages: a DLL that uses only this links none of the package reader. Opened at its first call; one thread
    // at a time.
    class Tables {
    public:
        Tables() = default;
        ~Tables();
        Tables(const Tables&) = delete;
        Tables& operator=(const Tables&) = delete;

        Reply Call(const char* method, const nlohmann::json& params);

    private:
        void* tables_ = nullptr;
        std::string error_;
        bool opened_ = false;
    };
} // namespace UpkTool
