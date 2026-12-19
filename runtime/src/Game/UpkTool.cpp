#include "UpkTool.h"

#include <windows.h>

#include <cstring>
#include <exception>

using Receive = void (*)(void* context, std::uint32_t part, const std::uint8_t* data, std::size_t size) noexcept;

// runtime/src/Game/upk/src/lib.rs
extern "C" {
void* wolper_upk_open(Receive events, void* context);
void wolper_upk_call(void* reader, const char* method, std::size_t methodSize, const char* params, std::size_t paramsSize, Receive receive, void* context);
void wolper_upk_close(void* reader);
void* wolper_upk_tables_open(const char* folder, std::size_t folderSize, Receive receive, void* context);
void wolper_upk_tables_call(void* tables, const char* method, std::size_t methodSize, const char* params, std::size_t paramsSize, Receive receive, void* context);
void wolper_upk_tables_close(void* tables);
std::uint64_t wolper_upk_stamp();
}

namespace UpkTool {
    namespace {
        namespace fs = std::filesystem;
        using Json = nlohmann::json;

        enum Part : std::uint32_t {
            Result,
            Error,
            Payload,
            Event,
        };

        // The reader calls these on the calling thread; nothing may throw back into it.
        void ReceiveReply(void* context, std::uint32_t part, const std::uint8_t* data, std::size_t size) noexcept {
            auto& reply = *static_cast<UnparsedReply*>(context);
            try {
                if (part == Result) reply.result.assign(reinterpret_cast<const char*>(data), size);
                if (part == Error) reply.error.assign(reinterpret_cast<const char*>(data), size);
                if (part == Payload) reply.payloads.emplace_back(data, data + size);
            } catch (const std::exception&) {
                reply.error = "Out of memory.";
            }
        }

        void ReceiveEvent(void* context, std::uint32_t part, const std::uint8_t* data, std::size_t size) noexcept {
            const auto& events = *static_cast<const Session::Events*>(context);
            if (part != Event || !events) return;
            try {
                const Json line = Json::parse(data, data + size, nullptr, false);
                if (line.is_object()) events(line);
            } catch (const std::exception&) {
            }
        }
    } // namespace

    fs::path CookedFolder() {
        wchar_t executable[MAX_PATH];
        const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
        if (!length || length >= MAX_PATH) return {};
        // <game>\Binaries\Win64\Paladins.exe
        return fs::path(executable).parent_path().parent_path().parent_path() / L"ChaosGame" / L"CookedPCConsole";
    }

    std::uint64_t ReaderStamp() {
        return wolper_upk_stamp();
    }

    Session::Session(Events events) : events_(std::move(events)) {}

    Session::~Session() {
        wolper_upk_close(reader_);
    }

    void Session::Open() {
        // The reader finishes some work on threads of its own after a call or a close, so this module stays loaded.
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&wolper_upk_open), &module);
        reader_ = wolper_upk_open(&ReceiveEvent, &events_);
        if (!reader_) {
            error_ = "The game files reader could not start.";
            return;
        }
        if (auto reply = Send("workspace.open", {{"dir", Utf8(CookedFolder())}}); !reply.error.empty()) error_ = std::move(reply.error);
    }

    UnparsedReply Session::Send(const char* method, const Json& params) {
        UnparsedReply reply;
        if (!error_.empty()) {
            reply.error = error_;
            return reply;
        }
        try {
            const std::string request = params.dump();
            wolper_upk_call(reader_, method, std::strlen(method), request.data(), request.size(), &ReceiveReply, &reply);
        } catch (const std::exception& error) {
            reply.error = error.what();
        }
        return reply;
    }

    Tables::~Tables() {
        wolper_upk_tables_close(tables_);
    }

    Reply Tables::Call(const char* method, const Json& params) {
        UnparsedReply reply;
        try {
            if (!opened_) {
                opened_ = true;
                const std::string folder = Utf8(CookedFolder());
                tables_ = wolper_upk_tables_open(folder.data(), folder.size(), &ReceiveReply, &reply);
                if (!tables_) error_ = reply.error.empty() ? "The game's tables could not be read." : reply.error;
            }
            if (!error_.empty()) {
                reply.error = error_;
                return std::move(reply).Parse();
            }
            const std::string request = params.dump();
            wolper_upk_tables_call(tables_, method, std::strlen(method), request.data(), request.size(), &ReceiveReply, &reply);
        } catch (const std::exception& error) {
            reply.error = error.what();
        }
        return std::move(reply).Parse();
    }
} // namespace UpkTool
