// The browser's game-file reader: Tempest's reader (wolper_upk_*) in a worker of its own with its own memory,
// answering a few calls side by side. The host worker (reader-host.js) carries the viewer's calls in and the answers
// out through `mailboxes`, as the threads here can only reach their own memory.

#include <emscripten/emscripten.h>
#include <emscripten/stack.h>
#include <emscripten/threading.h>
#include <emscripten/wasmfs.h>
#include <pthread.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <vector>

#include "ext/json.hpp"
#include "src/Game/upk/web/GameFolder.h"

extern "C" {
using Receive = void (*)(void* context, std::uint32_t part, const std::uint8_t* data, std::size_t size);
void* wolper_upk_open(Receive events, void* context);
void wolper_upk_call(void* reader, const char* method, std::size_t methodSize, const char* params, std::size_t paramsSize, Receive receive, void* context);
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

    struct alignas(16) Mailbox {
        std::atomic<std::int32_t> state{Starting};
        std::uint32_t kind = 0;
        std::uint32_t methodSize = 0;
        std::uint32_t paramsSize = 0;
        std::uint32_t method = 0;
        std::uint32_t params = 0;
        std::uint32_t data = 0;
        std::uint32_t size = 0;
    };

    // One for each call answered side by side, on a thread of its own. They share the opened folder.
    std::array<Mailbox, 4> mailboxes;

    constexpr std::uint32_t Result = 0, Error = 1, Payload = 2, Event = 3;

    void Set(Mailbox& mailbox, State state) {
        mailbox.state.store(state);
        emscripten_futex_wake(&mailbox.state, 1);
    }

    void WaitWhile(Mailbox& mailbox, State state) {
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

    void Hand(Mailbox& mailbox, std::uint32_t kind, const std::uint8_t* data, std::size_t size) {
        mailbox.kind = kind;
        mailbox.data = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(data));
        mailbox.size = static_cast<std::uint32_t>(size);
        Set(mailbox, Answer);
        WaitWhile(mailbox, Answer);
    }

    void OnEvent(void* context, std::uint32_t, const std::uint8_t* data, std::size_t size) {
        Hand(*static_cast<Mailbox*>(context), 1, data, size);
    }

    void OnReply(void* context, std::uint32_t part, const std::uint8_t* data, std::size_t size) {
        auto& reply = *static_cast<Reply*>(context);
        if (part == Result) reply.result.assign(data, data + size);
        if (part == Error) reply.error.assign(data, data + size);
        if (part == Payload) reply.payloads.emplace_back(data, data + size);
    }

    [[noreturn]] void Serve(Mailbox& mailbox) {
        void* reader = wolper_upk_open(&OnEvent, &mailbox);
        for (;;) {
            Set(mailbox, Idle);
            WaitWhile(mailbox, Idle);
            if (mailbox.state.load() != Sizes) continue;

            std::vector<char> method(mailbox.methodSize + 1);
            std::vector<char> params(mailbox.paramsSize + 1);
            mailbox.method = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(method.data()));
            mailbox.params = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(params.data()));
            Set(mailbox, Buffers);
            WaitWhile(mailbox, Buffers);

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
            Hand(mailbox, 0, blob.data(), blob.size());
        }
    }
} // namespace

// Null past the last.
extern "C" EMSCRIPTEN_KEEPALIVE Mailbox* reader_mailbox(std::size_t place) {
    return place < mailboxes.size() ? &mailboxes[place] : nullptr;
}

int main() {
    // The reader's index of the packages stays in the page's storage across visits.
    if (backend_t storage = wasmfs_create_opfs_backend()) wasmfs_create_directory("/cache", 0777, storage);
    setenv("XDG_CACHE_HOME", "/cache", 1);
    std::filesystem::create_directories("/tmp");
    game_folder_mount("/game");

    // With as much stack as this thread, for what the reader goes through itself in.
    pthread_attr_t asDeep;
    pthread_attr_init(&asDeep);
    pthread_attr_setstacksize(&asDeep, emscripten_stack_get_base() - emscripten_stack_get_end());
    pthread_attr_setdetachstate(&asDeep, PTHREAD_CREATE_DETACHED);
    for (Mailbox& other : std::span(mailboxes).subspan(1)) {
        pthread_t thread{};
        pthread_create(&thread, &asDeep, [](void* mailbox) -> void* { Serve(*static_cast<Mailbox*>(mailbox)); }, &other);
    }
    Serve(mailboxes.front());
}
