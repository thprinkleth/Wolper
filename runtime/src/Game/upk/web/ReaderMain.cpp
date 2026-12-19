// The browser's game-file reader: Tempest's reader (wolper_upk_*) on a thread of its own, in a worker of its own
// with its own memory, answering one call at a time. The host worker (reader-host.js) carries the viewer's calls
// in and the answers out through `mailbox`, as this thread can only reach its own memory.

#include <emscripten/emscripten.h>
#include <emscripten/threading.h>
#include <emscripten/wasmfs.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "ext/json.hpp"
#include "src/Game/upk/web/GameFolder.h"

extern "C" {
using Receive = void (*)(void* context, std::uint32_t part, const std::uint8_t* data, std::size_t size);
void* wolper_upk_open(Receive events, void* context);
void wolper_upk_call(void* reader, const char* method, std::size_t methodSize, const char* params, std::size_t paramsSize, Receive receive, void* context);
std::uint64_t wolper_upk_stamp();
}

namespace {
    // Written by one side, then handed over by `state`.
    enum State : std::int32_t {
        Starting = 0,
        Idle = 1,    // Reader: ready for a call.
        Sizes = 2,   // Host: methodSize and paramsSize are set.
        Buffers = 3, // Reader: method and params point at room for them.
        Filled = 4,  // Host: the call is in place.
        Answer = 5,  // Reader: data and size hold an event (kind 1) or the reply (kind 0).
        Taken = 6    // Host: copied out.
    };

    struct Mailbox {
        std::atomic<std::int32_t> state{Starting};
        std::uint32_t kind = 0;
        std::uint32_t methodSize = 0;
        std::uint32_t paramsSize = 0;
        std::uint32_t method = 0;
        std::uint32_t params = 0;
        std::uint32_t data = 0;
        std::uint32_t size = 0;
        std::uint32_t stampLow = 0;
        std::uint32_t stampHigh = 0;
        std::int32_t files = 0;
    };

    alignas(16) Mailbox mailbox;

    constexpr std::uint32_t Result = 0, Error = 1, Payload = 2, Event = 3;

    void Set(State state) {
        mailbox.state.store(state);
        emscripten_futex_wake(&mailbox.state, 1);
    }

    void WaitWhile(State state) {
        while (mailbox.state.load() == state)
            emscripten_futex_wait(&mailbox.state, state, 1000);
    }

    // error size, result size, payload count, the payloads' sizes, then the bytes in that order.
    struct Reply {
        std::vector<std::uint8_t> error;
        std::vector<std::uint8_t> result;
        std::vector<std::vector<std::uint8_t>> payloads;

        std::vector<std::uint8_t> Blob() const {
            std::vector<std::uint8_t> blob;
            const auto put = [&blob](const void* data, std::size_t size) {
                const auto* bytes = static_cast<const std::uint8_t*>(data);
                blob.insert(blob.end(), bytes, bytes + size);
            };
            const std::uint32_t counts[3] = {static_cast<std::uint32_t>(error.size()), static_cast<std::uint32_t>(result.size()), static_cast<std::uint32_t>(payloads.size())};
            put(counts, sizeof(counts));
            for (const auto& payload : payloads) {
                const std::uint64_t size = payload.size();
                put(&size, sizeof(size));
            }
            put(error.data(), error.size());
            put(result.data(), result.size());
            for (const auto& payload : payloads)
                put(payload.data(), payload.size());
            return blob;
        }
    };

    void Hand(std::uint32_t kind, const std::uint8_t* data, std::size_t size) {
        mailbox.kind = kind;
        mailbox.data = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(data));
        mailbox.size = static_cast<std::uint32_t>(size);
        Set(Answer);
        WaitWhile(Answer);
    }

    void OnEvent(void*, std::uint32_t, const std::uint8_t* data, std::size_t size) {
        Hand(1, data, size);
    }

    void OnReply(void* context, std::uint32_t part, const std::uint8_t* data, std::size_t size) {
        auto& reply = *static_cast<Reply*>(context);
        if (part == Result) reply.result.assign(data, data + size);
        if (part == Error) reply.error.assign(data, data + size);
        if (part == Payload) reply.payloads.emplace_back(data, data + size);
    }
} // namespace

extern "C" EMSCRIPTEN_KEEPALIVE Mailbox* reader_mailbox() {
    return &mailbox;
}

int main() {
    // The reader's own caches, its package index first, stay in the page's storage across visits, beside the
    // viewer's answers there.
    if (backend_t storage = wasmfs_create_opfs_backend()) wasmfs_create_directory("/cache", 0777, storage);
    setenv("XDG_CACHE_HOME", "/cache", 1);
    std::filesystem::create_directories("/tmp");
    mailbox.files = game_folder_mount("/game");

    // The reader's code and the game folder's names, sizes and times: the viewer keeps answers under this, and
    // can't list the folder itself.
    std::uint64_t stamp = wolper_upk_stamp();
    std::ifstream list("/game/.list", std::ios::binary);
    for (std::istreambuf_iterator<char> at(list), end; at != end; ++at)
        stamp = (stamp ^ static_cast<std::uint8_t>(*at)) * 0x100000001B3ull;
    mailbox.stampLow = static_cast<std::uint32_t>(stamp);
    mailbox.stampHigh = static_cast<std::uint32_t>(stamp >> 32);
    void* reader = wolper_upk_open(&OnEvent, nullptr);

    for (;;) {
        Set(Idle);
        WaitWhile(Idle);
        if (mailbox.state.load() != Sizes) continue;

        std::vector<char> method(mailbox.methodSize + 1);
        std::vector<char> params(mailbox.paramsSize + 1);
        mailbox.method = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(method.data()));
        mailbox.params = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(params.data()));
        Set(Buffers);
        WaitWhile(Buffers);

        Reply reply;
        wolper_upk_call(reader, method.data(), mailbox.methodSize, params.data(), mailbox.paramsSize, &OnReply, &reply);
        // A call that writes its answer to the file `out` names gets it back as one more payload: the viewer's
        // files are not this module's (UpkToolWeb.cpp writes it there).
        const auto request = nlohmann::json::parse(params.begin(), params.begin() + mailbox.paramsSize, nullptr, false);
        if (const auto out = request.is_object() ? request.find("out") : request.end(); out != request.end() && out->is_string() && reply.error.empty()) {
            const std::filesystem::path file = out->get<std::string>();
            std::ifstream in(file, std::ios::binary);
            reply.payloads.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            in.close();
            std::error_code ignored;
            std::filesystem::remove(file, ignored);
        }
        const auto blob = reply.Blob();
        Hand(0, blob.data(), blob.size());
    }
}
