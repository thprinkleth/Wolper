#pragma once

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "ext/imgui/imgui.h"
#include "src/State/StreamerMode.h"

// Who sees what of the overlay while the game is also shown to viewers, as in a live stream. Everything goes to both
// unless it says otherwise.
namespace Audience {
    enum class Who {
        Player,
        Viewers,
    };

    // What is drawn into the list as long as this exists goes only to them.
    class Only {
    public:
        Only(ImDrawList* draw, Who who);
        ~Only();
        Only(const Only&) = delete;
        Only& operator=(const Only&) = delete;

    private:
        ImDrawList* const draw_;
    };

    // For something else that Streamer mode hides, such as an ID: where it hides it only from viewers, what is drawn as
    // long as this exists goes only to the player.
    class Private {
    public:
        explicit Private(ImDrawList* draw) {
            if (StreamerMode::OnlyFromViewers()) only_.emplace(draw, Who::Player);
        }

    private:
        std::optional<Only> only_;
    };

    // Draws a name with `put(text)`, once for each of them where they see different ones. Everything `put` draws has to go
    // into the list.
    template<typename Put>
    void DrawName(ImDrawList* draw, const StreamerMode::Names& names, Put&& put) {
        if (names.player == names.viewers) {
            put(names.player.c_str());
            return;
        }
        {
            const Only viewers(draw, Who::Viewers);
            put(names.viewers.c_str());
        }
        const Only player(draw, Who::Player);
        put(names.player.c_str());
    }

    // The room a name takes, whoever sees it, with `measure(text)`.
    template<typename Measure>
    float NameWidth(const StreamerMode::Names& names, Measure&& measure) {
        const float width = measure(names.player.c_str());
        return names.player == names.viewers ? width : (std::max)(width, measure(names.viewers.c_str()));
    }

    // A name at the cursor, as ImGui's own text.
    void NameText(const StreamerMode::Names& names);

    // For a list that is drawn on the game's own screen, which looks the same to both: what only one of them sees goes
    // into `overlay` instead, `opacity` as strong. Without one it stays, as viewers see it.
    void Share(ImDrawList& list, ImDrawList* overlay, float opacity = 1.0f);

    // Overlay owner only: leaves out of the draw data what they don't see, as long as this exists.
    class Seen {
    public:
        // `hiddenWindow` and all that was opened from it are left out too. Null for none.
        Seen(ImDrawData& data, Who who, const char* hiddenWindow = nullptr);
        ~Seen();
        Seen(const Seen&) = delete;
        Seen& operator=(const Seen&) = delete;

    private:
        ImDrawData& data_;
        ImVector<ImDrawList*> lists_;
        std::vector<std::pair<ImDrawCmd*, unsigned int>> leftOut_;
    };
} // namespace Audience
