#pragma once

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "UpkTool.h"

namespace UpkTool {
    // A few readers that answer calls side by side, each reached through a `Transport` of its own.
    //
    // A reader answers one call at a time, so the calls are spread over a few, each with memory of its own. Calls that
    // only convert what a package holds, most of a first visit's reading, go to whichever reader is free, the first
    // last: the lookups in the tables and the search index, thousands of short calls the picture and the next
    // conversions wait on, waited behind conversions there for seconds at a time. Lookups go to the first reader while
    // it is free, else to any open one (every reader loads the tables and the index as it opens). Every other call
    // goes to the first reader, so what those leave in a reader (an open package, a movie) is in one place.
    template<typename Transport, std::size_t Most>
    class ReaderPool {
    public:
        struct Reader {
            Transport transport{};
            bool taken = false;
            bool open = false;
            bool tables = false; // The tables were opened in it (`mcts.open`).
            // Packages to close before its next call: closing is asked of every reader, and never waits for one.
            std::vector<std::string> closes;
        };

        // Before any call.
        void SetCount(std::size_t count) {
            count_ = std::clamp<std::size_t>(count, 1, Most);
        }

        [[nodiscard]] std::size_t Count() const {
            return count_;
        }

        std::span<Reader> Readers() {
            return std::span(readers_).first(count_);
        }

        // One call, by the reader its route gives it. `exchange(reader, method, request, asked)` carries a call to a
        // reader and brings its answer back; `asked` is false for the calls made here on the way to the caller's: a
        // reader is opened with `openRequest()` as its `workspace.open` params before its first other call.
        template<typename Exchange, typename OpenRequest>
        UnparsedReply Call(std::string_view method, const nlohmann::json& params, const Exchange& exchange, const OpenRequest& openRequest) {
            const std::string request = params.dump();
            // A sound's file is no package: nothing of it stays open in a reader.
            const auto path = method == "wolper.wem" ? params.end() : params.find("path");
            const std::string package = path != params.end() && path->is_string() ? path->get<std::string>() : std::string();
            if (method == "package.close") {
                std::scoped_lock lock(mutex_);
                homes_.erase(package);
                for (Reader& reader : Readers())
                    if (reader.open) reader.closes.push_back(request);
                return {};
            }

            const Held held(*this, RouteOf(method), package);
            Reader& reader = held.reader();
            // Only its holder opens a reader, so it reads this outside the lock.
            if (!reader.open) {
                const bool asked = method == "workspace.open";
                auto opened = exchange(reader, "workspace.open", asked ? request : openRequest(), asked);
                if (opened.error.empty()) {
                    std::scoped_lock lock(mutex_);
                    reader.open = true;
                }
                if (asked || !opened.error.empty()) return opened;
            }
            for (const auto& close : held.closes())
                exchange(reader, "package.close", close, false);
            // Only its holder reads or sets this too.
            if (IsTableLookup(method) && !reader.tables) reader.tables = exchange(reader, "mcts.open", "{}", false).error.empty();
            auto reply = exchange(reader, method, request, true);
            if (method == "mcts.open" && reply.error.empty()) reader.tables = true;
            return reply;
        }

        // With no call under way: `end(reader)` ends each reader, and all are as before their first call.
        template<typename End>
        void EndAll(const End& end) {
            std::scoped_lock lock(mutex_);
            for (Reader& reader : Readers()) {
                end(reader);
                reader.open = false;
                reader.tables = false;
                reader.closes.clear();
            }
            homes_.clear();
        }

    private:
        enum class Route {
            First,
            Lookup,
            Convert
        };

        // A reader held for one caller's calls, with the packages it was asked to close meanwhile.
        class Held {
        public:
            // `package` is the package a conversion reads, empty for none.
            Held(ReaderPool& pool, Route route, const std::string& package) : pool_(pool) {
                std::unique_lock lock(pool_.mutex_);
                pool_.freed_.wait(lock, [&] { return (reader_ = pool_.FreeReader(route, package)) != nullptr; });
                reader_->taken = true;
                closes_.swap(reader_->closes);
                if (route == Route::Convert && !package.empty()) pool_.homes_[package] = reader_;
            }

            ~Held() {
                {
                    std::scoped_lock lock(pool_.mutex_);
                    reader_->taken = false;
                }
                pool_.freed_.notify_all();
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
            ReaderPool& pool_;
            Reader* reader_ = nullptr;
            std::vector<std::string> closes_;
        };

        static bool IsTableLookup(std::string_view method) {
            return method.starts_with("mcts.") && method != "mcts.open";
        }

        static Route RouteOf(std::string_view method) {
            constexpr std::string_view Converting[] = {"mesh.preview", "anim.preview", "particle.system", "object.get", "object.extract", "texture.preview", "material.preview", "wolper.wem"};
            if (std::ranges::find(Converting, method) != std::end(Converting)) return Route::Convert;
            if (IsTableLookup(method) || method == "workspace.search") return Route::Lookup;
            return Route::First;
        }

        // Under mutex_. For a conversion: the reader that has the call's package open, however busy, as another would
        // read and unpack the whole package again; else another one already open and free; else one more started;
        // else the first.
        Reader* FreeReader(Route route, const std::string& package) {
            Reader& first = readers_[0];
            const auto free = [](const Reader& reader) { return !reader.taken; };
            if (route == Route::First) return free(first) ? &first : nullptr;
            const auto all = Readers();
            if (route == Route::Lookup) {
                const auto openAndFree = std::ranges::find_if(all, [](const Reader& reader) { return reader.open && !reader.taken; });
                return free(first) ? &first : openAndFree != all.end() ? &*openAndFree : nullptr;
            }
            if (const auto home = homes_.find(package); home != homes_.end()) return free(*home->second) ? home->second : nullptr;
            const auto others = all.subspan(1);
            const auto openAndFree = std::ranges::find_if(others, [](const Reader& reader) { return reader.open && !reader.taken; });
            if (openAndFree != others.end()) return &*openAndFree;
            const auto unopened = std::ranges::find_if(others, [](const Reader& reader) { return !reader.open && !reader.taken; });
            if (unopened != others.end()) return &*unopened;
            return free(first) ? &first : nullptr;
        }

        std::array<Reader, Most> readers_;
        std::size_t count_ = 1;
        std::mutex mutex_;
        std::condition_variable freed_;
        // The reader each package was last opened in by a call any reader answers, until it is closed.
        std::unordered_map<std::string, Reader*> homes_;
    };
} // namespace UpkTool
