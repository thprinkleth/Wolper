#include "UpkTool.h"

#include <emscripten/emscripten.h>
#include <emscripten/threading.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string_view>
#include "UpkReaderPool.h"

// The browser's readers are the threads of a module of their own (upk/web/ReaderMain.cpp), with its own memory. A host
// worker (upk/web/reader-host.js) carries a call there and the answer back through that reader's mailbox, which lives
// in this module's memory: the calling thread hands over by `state` and waits, never the browser's main thread.
namespace UpkTool {
    namespace {
        enum State : std::int32_t {
            Idle = 0,
            Request = 1, // Viewer: method and params are set.
            Size = 2,    // Host: an answer of `size` bytes is ready, `kind` 0 the reply, 1 an event.
            Buffer = 3,  // Viewer: data points at room for it.
            Copied = 4,  // Host: the answer is in place.
            Waiting = 5, // Viewer: an event was taken; the reply is still to come.
            Close = 6    // Viewer: end the module, with every reader, and free its memory.
        };

        struct alignas(16) Mailbox {
            std::atomic<std::int32_t> state{Idle};
            std::uint32_t kind = 0;
            std::uint32_t method = 0;
            std::uint32_t methodSize = 0;
            std::uint32_t params = 0;
            std::uint32_t paramsSize = 0;
            std::uint32_t data = 0;
            std::uint32_t size = 0;
        };

        // As many as the module has (ReaderMain.cpp). A first visit took 14 s with one and 8.6 with four, which hold
        // 0.2 GB more each: 1.5 GB in all, and 2.1.
        constexpr std::size_t MostReaders = 4;
        using Pool = ReaderPool<Mailbox, MostReaders>;
        Pool readers;
        // The readers serve every open session; the last to close frees them.
        std::mutex sessions;
        int openSessions = 0;

        void Set(Mailbox& box, State state) {
            box.state.store(state);
            emscripten_futex_wake(&box.state, 1);
        }

        void WaitWhile(Mailbox& box, State state) {
            while (box.state.load() == state)
                emscripten_futex_wait(&box.state, state, 1000);
        }

        std::uint32_t Address(const void* data) {
            return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(data));
        }

        // The host's answer, copied into memory of its own.
        std::vector<std::uint8_t> TakeAnswer(Mailbox& box) {
            std::vector<std::uint8_t> answer(box.size);
            box.data = Address(answer.data());
            Set(box, Buffer);
            WaitWhile(box, Buffer);
            return answer;
        }

        UnparsedReply FromBlob(const std::vector<std::uint8_t>& blob) {
            UnparsedReply reply;
            std::uint32_t counts[3] = {};
            if (blob.size() < sizeof(counts)) {
                reply.error = "The game files reader failed.";
                return reply;
            }
            std::memcpy(counts, blob.data(), sizeof(counts));
            std::size_t at = sizeof(counts);
            std::vector<std::uint64_t> sizes(counts[2]);
            std::memcpy(sizes.data(), blob.data() + at, sizes.size() * sizeof(std::uint64_t));
            at += sizes.size() * sizeof(std::uint64_t);
            reply.error.assign(reinterpret_cast<const char*>(blob.data() + at), counts[0]);
            at += counts[0];
            reply.result.assign(reinterpret_cast<const char*>(blob.data() + at), counts[1]);
            at += counts[1];
            for (const auto size : sizes) {
                reply.payloads.emplace_back(blob.data() + at, blob.data() + at + size);
                at += size;
            }
            return reply;
        }

        // One call of a held reader, with the events it sends before its reply.
        UnparsedReply Exchange(Mailbox& box, std::string_view method, const std::string& request, const Session::Events& events) {
            box.method = Address(method.data());
            box.methodSize = static_cast<std::uint32_t>(method.size());
            box.params = Address(request.data());
            box.paramsSize = static_cast<std::uint32_t>(request.size());
            Set(box, Request);
            for (;;) {
                WaitWhile(box, Request);
                WaitWhile(box, Waiting);
                const bool event = box.kind == 1;
                const auto answer = TakeAnswer(box);
                if (!event) {
                    Set(box, Idle);
                    return FromBlob(answer);
                }
                if (events) {
                    const auto line = nlohmann::json::parse(answer.begin(), answer.end(), nullptr, false);
                    if (line.is_object()) events(line);
                }
                Set(box, Waiting);
            }
        }

        std::string OpenRequest() {
            return nlohmann::json{{"dir", Utf8(CookedFolder())}}.dump();
        }

        // The reader sends what a call writes to `out` as its last payload, and it goes to that file here.
        UnparsedReply WithOut(UnparsedReply reply, const nlohmann::json& params) {
            const auto out = params.find("out");
            if (out == params.end() || !out->is_string() || !reply.error.empty() || reply.payloads.empty()) return reply;
            const std::filesystem::path file = out->get<std::string>();
            std::error_code ignored;
            std::filesystem::create_directories(file.parent_path(), ignored);
            std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(reply.payloads.back().data()), static_cast<std::streamsize>(reply.payloads.back().size()));
            reply.payloads.pop_back();
            return reply;
        }
    } // namespace

    // The host worker, which starts the reader. The first mailbox is at `box`, each other one `apart` bytes on.
    EM_JS(void, StartReaderHost, (std::uint32_t box, int apart, int count), {
        const host = new Worker(locateFile('reader-host.js'));
        const mailboxes = [];
        for (let place = 0; place < count; ++place)
            mailboxes.push(box + place * apart);
        host.postMessage({memory: wasmMemory, mailboxes, reader: locateFile('wolper-reader.js')});
        Module['readerHost'] = host;
    });

    // One for every four cores, as the viewer's own threads load beside them, but one alone in a page that loads beside
    // the one being watched (`?warm`).
    EM_JS(int, ReadersFor, (int most), {
        if (new URLSearchParams(location.search).has('warm')) return 1;
        return Math.max(2, Math.min(most, Math.floor((navigator.hardwareConcurrency || 4) / 4)));
    });

    void StartWebReader() {
        readers.SetCount(static_cast<std::size_t>(ReadersFor(static_cast<int>(MostReaders))));
        StartReaderHost(Address(&readers.Readers().front().transport), sizeof(Pool::Reader), static_cast<int>(readers.Count()));
    }

    std::filesystem::path CookedFolder() {
        return "/game/ChaosGame/CookedPCConsole";
    }

    Session::Session(Events events, std::size_t) : events_(std::move(events)) {}

    Session::~Session() {
        if (!opened_) return;
        std::scoped_lock lock(sessions);
        if (--openSessions > 0) return;
        // No call of this session is under way, and no other session is left to make one.
        readers.EndAll([](Pool::Reader& reader) {
            Set(reader.transport, Close);
            WaitWhile(reader.transport, Close);
        });
    }

    bool Session::CallsSideBySide() const {
        return true;
    }

    void Session::Open() {
        {
            std::scoped_lock lock(sessions);
            ++openSessions;
        }
        if (auto reply = Send("workspace.open", {{"dir", Utf8(CookedFolder())}}); !reply.error.empty()) error_ = std::move(reply.error);
    }

    UnparsedReply Session::Send(const char* method, const nlohmann::json& params) {
        if (!error_.empty()) return {error_, {}, {}};
        const auto exchange = [&](Pool::Reader& reader, std::string_view name, const std::string& request, bool asked) {
            if (!asked) return Exchange(reader.transport, name, request, {});
            return WithOut(Exchange(reader.transport, name, request, events_), params);
        };
        return readers.Call(method, params, exchange, &OpenRequest);
    }
} // namespace UpkTool
