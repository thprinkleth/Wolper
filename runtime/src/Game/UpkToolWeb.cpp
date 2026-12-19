#include "UpkTool.h"

#include <emscripten/emscripten.h>
#include <emscripten/threading.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <span>
#include <string_view>
#include <unordered_map>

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

        struct Mailbox {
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

        // A reader answers one call at a time, so the calls are spread over two, each a module with a heap of its own.
        // Calls that only convert what a package holds, most of a first visit's reading, go to whichever reader is
        // free, the first last: the lookups in the tables and the search index, thousands of short calls the picture
        // and the next conversions wait on, waited behind conversions there for seconds at a time. Lookups go to the
        // first reader while it is free, else to any open one (every reader loads the tables and the index as it
        // opens). Every other call goes to the first reader, so what those leave in a reader (an open package, a
        // movie) is in one place.
        enum class Route {
            First,
            Lookup,
            Convert
        };

        struct Reader {
            alignas(16) Mailbox box;
            bool taken = false;
            bool open = false;
            bool tables = false; // The tables were opened in it (`mcts.open`).
            // Packages to close before its next call: closing is asked of every reader, and never waits for one.
            std::vector<std::string> closes;
        };

        // A second reader took a first visit from 30 s to 25. A third, which only converts, took it from 28.5 s to
        // about 20 on a machine with memory to spare, but holds 1 to 1.5 GB more of a first visit's 7.5 to 9 GB; each
        // reader holds about 2 GB while it reads a match.
        constexpr std::size_t MostReaders = 2;
        std::array<Reader, MostReaders> readers;
        std::size_t readerCount = 1;
        std::mutex pool;
        std::condition_variable freed;
        // The reader each package was last opened in by a call any reader answers, until it is closed.
        std::unordered_map<std::string, Reader*> homes;
        // The readers serve every open session; the last to close frees them.
        int openSessions = 0;

        bool IsTableLookup(std::string_view method) {
            return method.starts_with("mcts.") && method != "mcts.open";
        }

        Route RouteOf(std::string_view method) {
            constexpr std::string_view Converting[] = {"mesh.preview", "anim.preview", "particle.system", "object.get", "object.extract", "texture.preview", "material.preview", "wolper.wem"};
            if (std::ranges::find(Converting, method) != std::end(Converting)) return Route::Convert;
            if (IsTableLookup(method) || method == "workspace.search") return Route::Lookup;
            return Route::First;
        }

        // Under pool. For a conversion: the reader that has the call's package open, however busy, as another would
        // read and unpack the whole package again; else another one already open and free; else one more started;
        // else the first.
        Reader* FreeReader(Route route, const std::string& package) {
            Reader& first = readers[0];
            const auto free = [](const Reader& reader) { return !reader.taken; };
            if (route == Route::First) return free(first) ? &first : nullptr;
            const auto all = std::span(readers).first(readerCount);
            if (route == Route::Lookup) {
                const auto openAndFree = std::ranges::find_if(all, [](const Reader& reader) { return reader.open && !reader.taken; });
                return free(first) ? &first : openAndFree != all.end() ? &*openAndFree : nullptr;
            }
            if (const auto home = homes.find(package); home != homes.end()) return free(*home->second) ? home->second : nullptr;
            const auto others = all.subspan(1);
            const auto openAndFree = std::ranges::find_if(others, [](const Reader& reader) { return reader.open && !reader.taken; });
            if (openAndFree != others.end()) return &*openAndFree;
            const auto unopened = std::ranges::find_if(others, [](const Reader& reader) { return !reader.open && !reader.taken; });
            if (unopened != others.end()) return &*unopened;
            return free(first) ? &first : nullptr;
        }

        // A reader held for one caller's calls, with the packages it was asked to close meanwhile.
        class Held {
        public:
            // `package` is the package a conversion reads, empty for none.
            Held(Route route, const std::string& package) {
                std::unique_lock lock(pool);
                freed.wait(lock, [&] { return (reader_ = FreeReader(route, package)) != nullptr; });
                reader_->taken = true;
                closes_.swap(reader_->closes);
                if (route == Route::Convert && !package.empty()) homes[package] = reader_;
            }

            ~Held() {
                {
                    std::scoped_lock lock(pool);
                    reader_->taken = false;
                }
                freed.notify_all();
            }

            Held(const Held&) = delete;
            Held& operator=(const Held&) = delete;

            Reader& reader() const {
                return *reader_;
            }

            const std::vector<std::string>& closes() const {
                return closes_;
            }

        private:
            Reader* reader_ = nullptr;
            std::vector<std::string> closes_;
        };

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
        readerCount = static_cast<std::size_t>(ReadersFor(static_cast<int>(MostReaders)));
        for (std::size_t reader = 0; reader < readerCount; ++reader)
            StartReaderHost(Address(&readers[reader].box), reader == 0);
    }

    std::filesystem::path CookedFolder() {
        return "/game/ChaosGame/CookedPCConsole";
    }

    // The first reader's host reports it once that reader has started.
    std::uint64_t ReaderStamp() {
        Mailbox& box = readers[0].box;
        while (!box.ready.load())
            emscripten_futex_wait(&box.ready, 0, 1000);
        return static_cast<std::uint64_t>(box.stampHigh) << 32 | box.stampLow;
    }

    Session::Session(Events events) : events_(std::move(events)) {}

    Session::~Session() {
        if (!opened_) return;
        std::unique_lock lock(pool);
        if (--openSessions > 0) return;
        // No call of this session is under way, and no other session is left to make one.
        for (std::size_t index = 0; index < readerCount; ++index) {
            Reader& reader = readers[index];
            Set(reader.box, Close);
            WaitWhile(reader.box, Close);
            reader.open = false;
            reader.tables = false;
            reader.closes.clear();
        }
        homes.clear();
    }

    void Session::Open() {
        {
            std::scoped_lock lock(pool);
            ++openSessions;
        }
        if (auto reply = Send("workspace.open", {{"dir", Utf8(CookedFolder())}}); !reply.error.empty()) error_ = std::move(reply.error);
    }

    UnparsedReply Session::Send(const char* method, const nlohmann::json& params) {
        if (!error_.empty()) return {error_, {}, {}};
        const std::string_view name = method;
        const std::string request = params.dump();
        // A sound's file is no package: nothing of it stays open in a reader.
        const auto path = name == "wolper.wem" ? params.end() : params.find("path");
        const std::string package = path != params.end() && path->is_string() ? path->get<std::string>() : std::string();
        if (name == "package.close") {
            std::scoped_lock lock(pool);
            homes.erase(package);
            for (std::size_t index = 0; index < readerCount; ++index)
                if (readers[index].open) readers[index].closes.push_back(request);
            return {};
        }

        const Held held(RouteOf(name), package);
        Reader& reader = held.reader();
        // Only its holder opens a reader, so it reads this outside the lock.
        if (!reader.open) {
            auto opened = name == "workspace.open" ? Exchange(reader.box, name, request, events_) : Exchange(reader.box, "workspace.open", OpenRequest(), {});
            if (opened.error.empty()) {
                std::scoped_lock lock(pool);
                reader.open = true;
            }
            if (name == "workspace.open" || !opened.error.empty()) return opened;
        }
        for (const auto& close : held.closes())
            Exchange(reader.box, "package.close", close, {});
        // Only its holder reads or sets this too.
        if (IsTableLookup(name) && !reader.tables) reader.tables = Exchange(reader.box, "mcts.open", "{}", {}).error.empty();
        auto reply = WithOut(Exchange(reader.box, name, request, events_), params);
        if (name == "mcts.open" && reply.error.empty()) reader.tables = true;
        return reply;
    }
} // namespace UpkTool
