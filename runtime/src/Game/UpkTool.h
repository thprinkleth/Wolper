#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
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
    // After a session's first call has returned, its calls may come from several threads at once: the browser has
    // several readers, each with its own memory, where one reader's threads would wait on its heap's one lock.
    inline constexpr bool CallsSideBySide = true;
#else
    inline constexpr bool CallsSideBySide = false;
#endif

    // One reader with the game's folder open, opened at its first call, as a caller whose answers are all kept
    // elsewhere never needs it. One thread at a time unless CallsSideBySide; calls run on the caller's thread.
    // Destroying it frees everything it read.
    class Session {
    public:
        // Lines that answer no call: the reader's progress reports.
        using Events = std::function<void(const nlohmann::json& line)>;
        explicit Session(Events events = {});
        ~Session();
        Session(const Session&) = delete;
        Session& operator=(const Session&) = delete;

        Reply Call(const char* method, const nlohmann::json& params);
        UnparsedReply CallUnparsed(const char* method, const nlohmann::json& params);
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
        void* reader_ = nullptr;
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
