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

// The browser's readers each run in a worker of their own (upk/web/ReaderMain.cpp), with their own memory. A host
// worker for each (upk/web/reader-host.js) carries a call there and the answer back through that reader's mailbox,
// which lives in this module's memory: the calling thread hands over by `state` and waits, never the browser's main
// thread.
namespace UpkTool {
    namespace {
        enum State : std::int32_t {
            Idle = 0,
            Request = 1, // Viewer: method and params are set.
            Size = 2,    // Host: an answer of `size` bytes is ready, `kind` 0 the reply, 1 an event.
            Buffer = 3,  // Viewer: data points at room for it.
            Copied = 4,  // Host: the answer is in place.
            Waiting = 5, // Viewer: an event was taken; the reply is still to come.
            Close = 6    // Viewer: end the reader and free its memory.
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
            std::uint32_t stampLow = 0;
            std::uint32_t stampHigh = 0;
            std::atomic<std::int32_t> ready{0};
        };

        // Each reader is a module with a heap of its own. A second took a first visit from 30 s to 25. A third, which
        // only converts, took it from 28.5 s to about 20 on a machine with memory to spare, but holds 1 to 1.5 GB more
        // of a first visit's 7.5 to 9 GB; each reader holds about 2 GB while it reads a match.
        constexpr std::size_t MostReaders = 2;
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

    // A host worker for one reader. The first starts its reader at once, for the stamp; the others at their first call.
    EM_JS(void, StartReaderHost, (std::uint32_t box, int startNow), {
        const host = new Worker(locateFile('reader-host.js'));
        host.postMessage({memory: wasmMemory, mailbox: box, reader: locateFile('wolper-reader.js'), startNow: startNow != 0});
        (Module['readerHosts'] = Module['readerHosts'] || []).push(host);
    });

    // A reader apiece for every four cores, the first included, as the viewer's own threads load beside them. One
    // where the browser says the device has under 8 GB, and in a page that loads beside the one being watched
    // (`?warm`).
    EM_JS(int, ReadersFor, (int most), {
        const cores = navigator.hardwareConcurrency || 4;
        const modest = navigator.deviceMemory && navigator.deviceMemory < 8;
        const beside = new URLSearchParams(location.search).has('warm');
        return Math.max(1, Math.min(modest || beside ? 1 : most, Math.floor(cores / 4)));
    });

    void StartWebReader() {
        readers.SetCount(static_cast<std::size_t>(ReadersFor(static_cast<int>(MostReaders))));
        const auto all = readers.Readers();
        for (auto& reader : all)
            StartReaderHost(Address(&reader.transport), &reader == &all.front());
    }

    std::filesystem::path CookedFolder() {
        return "/game/ChaosGame/CookedPCConsole";
    }

    // The first reader's host reports it once that reader has started.
    std::uint64_t ReaderStamp() {
        Mailbox& box = readers.Readers().front().transport;
        while (!box.ready.load())
            emscripten_futex_wait(&box.ready, 0, 1000);
        return static_cast<std::uint64_t>(box.stampHigh) << 32 | box.stampLow;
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
