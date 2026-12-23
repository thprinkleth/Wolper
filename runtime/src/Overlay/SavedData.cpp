#include "src/Overlay/SavedData.h"

#include <cstdio>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "ext/imgui/imgui.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Settings/Settings.h"

namespace SavedData {
    namespace {
        struct State {
            // By kind; empty until first measured.
            std::vector<Amount> amounts;
            bool working = false;
            int deleting = -1;
            // The kind that was not deleted whole.
            int incomplete = -1;
        };

        std::mutex g_mutex;
        State g_state;
        std::jthread g_worker; // Last: joins before the state above is destroyed.

        // Measures every kind, after deleting one of them if asked to.
        void Work(const std::span<const Kind> kinds, const int deleting) {
            State done;
            try {
                if (deleting >= 0 && kinds[deleting].remove() != 0) done.incomplete = deleting;
                for (const Kind& kind : kinds)
                    done.amounts.push_back(kind.inSettings ? Amount{} : kind.measure());
            } catch (...) {
                done = {};
                done.incomplete = deleting;
            }
            std::scoped_lock lock(g_mutex);
            g_state = std::move(done);
        }

        void Start(const std::span<const Kind> kinds, const int deleting) {
            {
                std::scoped_lock lock(g_mutex);
                if (g_state.working) return;
                g_state.working = true;
                g_state.deleting = deleting;
                g_state.incomplete = -1;
            }
            g_worker = std::jthread(Work, kinds, deleting);
        }

        std::string SizeText(const std::uint64_t bytes) {
            const double mebibytes = static_cast<double>(bytes) / (1024.0 * 1024.0);
            char text[32];
            if (mebibytes >= 1000.0)
                std::snprintf(text, sizeof(text), "%.1f GiB", mebibytes / 1024.0);
            else if (mebibytes >= 1.0)
                std::snprintf(text, sizeof(text), mebibytes < 10.0 ? "%.1f MiB" : "%.0f MiB", mebibytes);
            else
                std::snprintf(text, sizeof(text), "%.0f KiB", static_cast<double>(bytes) / 1024.0);
            return text;
        }

        // "220 recordings, 380 MiB", or what of it there is to say.
        std::string AmountText(const Kind& kind, const Amount& amount) {
            std::string text;
            if (kind.one) text = std::to_string(amount.count) + " " + (amount.count == 1 ? kind.one : kind.many);
            if (amount.bytes) text += (text.empty() ? "" : ", ") + SizeText(amount.bytes);
            return text;
        }

        // "Hold to delete all 5 presets. Your crosshair stays as it is."
        std::string HoldText(const Kind& kind, const Amount& amount) {
            std::string text = "Hold to delete ";
            if (!kind.one || amount.count > 1) text += "all ";
            text += AmountText(kind, amount) + ".";
            if (kind.consequence) text += std::string(" ") + kind.consequence;
            return text;
        }

        // True once its Delete was held to the end. `amount` is null until measured.
        bool Row(const Kind& kind, const Amount* amount, const bool deleting, const bool working) {
            // Twice as long as for a single thing, since all of a kind goes.
            constexpr float holdSeconds = 1.0f;
            const bool some = amount && (amount->count || amount->bytes);
            const std::string detail = deleting ? "Deleting" : !amount ? "Counting" : some ? AmountText(kind, *amount) : "None";
            UiWidgets::BeginRow(kind.label, kind.help, UiWidgets::ButtonWidth("Delete"), 0.0f, 0, detail.c_str());
            ImGui::BeginDisabled(!some || working);
            const bool agreed = UiWidgets::HoldButton("Delete", holdSeconds, some ? HoldText(kind, *amount).c_str() : nullptr);
            ImGui::EndDisabled();
            UiWidgets::EndRow();
            return agreed;
        }

        bool AnyFiles(const std::span<const Kind> kinds) {
            for (const Kind& kind : kinds)
                if (!kind.inSettings) return true;
            return false;
        }
    } // namespace

    int Section(const std::span<const Kind> kinds) {
        static int drawnFrame = -1;
        UiWidgets::BeginSection("Saved data");
        // A found row leads here and offers no Delete of its own.
        if (UiWidgets::ReadingForSearch()) {
            for (const Kind& kind : kinds)
                UiWidgets::ValueRow(kind.label, nullptr, kind.help);
            UiWidgets::EndSection();
            return -1;
        }

        const int frame = ImGui::GetFrameCount();
        if (frame - std::exchange(drawnFrame, frame) > 1 && AnyFiles(kinds)) Start(kinds, -1);
        State state;
        {
            std::scoped_lock lock(g_mutex);
            state = g_state;
        }

        int agreed = -1;
        for (int index = 0; index < static_cast<int>(kinds.size()); ++index) {
            const Kind& kind = kinds[index];
            Amount amount;
            const bool known = kind.inSettings || index < static_cast<int>(state.amounts.size());
            if (known) amount = kind.inSettings ? kind.measure() : state.amounts[index];

            ImGui::PushID(index);
            if (Row(kind, known ? &amount : nullptr, state.deleting == index, state.working && !kind.inSettings)) agreed = index;
            ImGui::PopID();
            if (state.incomplete == index) UiWidgets::StatusLine(UiWidgets::Tone::Warning, "Not everything was deleted", "Some of it is in use. Try again later.");
        }
        UiWidgets::EndSection();

        if (agreed < 0) return -1;
        if (kinds[agreed].inSettings) {
            kinds[agreed].remove();
            SaveSettings();
        } else {
            Start(kinds, agreed);
        }
        return agreed;
    }

    std::uint64_t SizeOf(const std::span<const std::filesystem::path> files) {
        std::uint64_t total = 0;
        for (const auto& file : files) {
            std::error_code error;
            const std::uintmax_t size = std::filesystem::file_size(file, error);
            if (!error) total += size;
        }
        return total;
    }

    std::size_t Delete(const std::span<const std::filesystem::path> files) {
        std::size_t left = 0;
        for (const auto& file : files) {
            std::error_code error;
            std::filesystem::remove(file, error);
            if (error) ++left;
        }
        return left;
    }
} // namespace SavedData
