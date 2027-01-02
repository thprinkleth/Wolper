#include "StreamerModeHook.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <windows.h>

#include "DetourTransaction.h"
#include "SDK.hpp"
#include "src/Game/GameContext.h"
#include "src/Game/MatchMessages.h"
#include "src/Platform/DebugLog.h"
#include "src/Platform/ModuleScanner.h"
#include "src/State/StreamerMode.h"

namespace {
    // Scaleform's TextField::SetTextValue(text, html, notifyVariable). Every whole text a field gets, from the
    // game's code or from a movie's script, passes through it.
    constexpr const char* kSetTextValuePattern = "40 55 53 56 57 41 55 41 56 41 57 48 8D AC 24 20 F6 FF FF 48 81 EC E0 0A 00 00 48 8B 05 ? ? ? ? 48 33 C4 48 89 85 D0 09 00 00 45 33 FF 41 0F B6 F8 44 88 44 24 40 44 89 7D 90 48 8B 81 00 01 00 00";
    // Scaleform's DocView::AppendText(text, length) and DocView::AppendHtml(text, length, condenseWhite,
    // images): a script's appendText and appendHtml, which add to a field's text.
    constexpr const char* kAppendTextPattern = "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 30 48 8B D9 48 8B 49 10 49 8B F8 48 8B F2 E8 ? ? ? ? 48 85 C0 74 ? 48 8B 4B 10 4C 8D 48 FF 4C 8D 44 24 40 48 8D 54 24 58 E8";
    constexpr const char* kAppendHtmlPattern = "40 53 48 83 EC 50 48 8B D9 49 83 F8 FF 75 ? 4D 0B C0 49 FF C0 42 80 3C 02 00 75 F6 0F B6 81 49 01 00 00 33 C9 48 89 4C 24 40 48 89 4C 24 38 48 89 4C 24 30 48 8B 4B 10 44 88 4C 24 28 4C 8B 8C 24 80 00 00 00 C0 E8 02 24 01 88 44 24 20 E8";
    // The natives behind TgPawn.DrawNameText and TgPawn.DrawScaledString, which draw the names over players'
    // heads on the canvas rather than in a movie.
    constexpr const char* kDrawNameTextPattern = "48 8B C4 57 48 83 EC 70 48 C7 40 B8 FE FF FF FF 48 89 58 08 48 89 68 10 48 89 70 18 0F 29 70 E8 0F 29 78 D8 49 8B F9 0F 28 F2 0F 28 F9 48 8B F1 48 8B 0D ? ? ? ? E8 ? ? ? ? 48 89 46 60 0F B6 84 24 AB 00 00 00";
    constexpr const char* kDrawScaledStringPattern = "40 53 41 54 41 57 48 81 EC 30 01 00 00 41 8B 41 08 44 0F 29 B4 24 90 00 00 00 44 0F 29 BC 24 80 00 00 00 49 8B D9 4C 8B E1 44 0F 28 F2 44 0F 28 F9 85 C0";
    // The length Scaleform takes for a null-terminated text.
    constexpr std::size_t kWholeText = ~std::size_t{0};
    // Names that change in place are found by this look, or by the sweep.
    constexpr ULONGLONG kRescanIntervalMs = 1000;
    // Objects the sweep looks at per frame; it goes round every object in a second or two. The first round finds
    // the texts that still show names, so it hurries.
    constexpr std::size_t kSweepObjectsPerFrame = 2048;
    constexpr std::size_t kFirstSweepObjectsPerFrame = 8192;
    constexpr std::size_t kEarlierTextsPerFrame = 512;
    constexpr std::size_t kShortestName = 2;
    constexpr std::size_t kLongestName = 64;
    constexpr std::string_view kMatchIdStandIn = "<matchid>";
    // Scaleform's DisplayObject keeps its CharacterHandle here; the handle points back to the object at +0x8 and
    // holds its instance name at +0x10 and its full path at +0x18, each an ASStringNode that starts with the text.
    constexpr std::size_t kNameHandleOffset = 0x70;
    constexpr std::size_t kLongestPath = 512;

    // Text fields whose text is replaced whole, or only its numbers, wherever a path holding parent shows them.
    struct HiddenField {
        std::string_view name;
        std::string_view parent;
        std::string_view standIn;
        // Replaces only numbers with at least this many digits, so the match length beside a match ID stays;
        // 0 replaces the whole text.
        std::size_t shortestNumber = 0;
    };
    constexpr std::array kHiddenFields = {
        HiddenField{"Date", ".History.Row", "<date>"},
        HiddenField{"Match", ".History.Row", kMatchIdStandIn},
        HiddenField{"CustomerServiceID", ".Overview.", "<playerid>", 1},
        HiddenField{"RankTF", ".RankedProgressComponent.", "-"},
        HiddenField{"WinsTF", ".RankedProgressComponent.", "-"},
        HiddenField{"LossesTF", ".RankedProgressComponent.", "-"},
        HiddenField{"TPTF", ".RankedProgressComponent.", "-"},
        HiddenField{"TierTF", ".RankedProgressComponent.", "-"},
        HiddenField{"RankTF", ".RankProgress.", "-"},
        HiddenField{"ProgressTF", ".RankProgress.", "-"},
        HiddenField{"Subtitle", ".UIEndOfMatchLobby.Header.", kMatchIdStandIn, 6},
    };

    using SetTextValue_t = bool (*)(void* textField, const char* text, bool html, bool notifyVariable);
    using AppendText_t = void (*)(void* document, const char* text, std::size_t length);
    using AppendHtml_t = void (*)(void* document, const char* text, std::size_t length, bool condenseWhite, void* images);
    using DrawCanvasText_t = int (*)(void* canvas, float x, float y, const FString* text, void* font, std::uint32_t color, float scale);

    SetTextValue_t g_setTextValue = nullptr;
    AppendText_t g_appendText = nullptr;
    AppendHtml_t g_appendHtml = nullptr;
    DrawCanvasText_t g_drawNameText = nullptr;
    DrawCanvasText_t g_drawScaledString = nullptr;

    // Every name seen since streamer mode went on, with ASCII letters in lower case. A name stays hidden once
    // seen, so a menu still showing someone who left keeps their stand-in. Written on the game thread, read by
    // the text hooks.
    struct NameTable {
        // Names made only of word bytes, found by looking up whole words.
        std::unordered_set<std::string> words;
        // Names with spaces or punctuation, longest first, compared at each position.
        std::vector<std::string> phrases;
        std::array<bool, 256> phraseFirstBytes{};
        std::string localName;
        // The current match's ID, which the scoreboard shows, hidden whatever the options say.
        std::unordered_set<std::string> matchIds;
    };
    std::shared_mutex g_tableMutex;
    NameTable g_table;

    // Game thread only. A failed lookup, attach or detach is not tried again every frame.
    DWORD g_gameThread = 0;
    bool g_lookedUp = false;
    bool g_installed = false;
    bool g_attachFailed = false;
    bool g_detachFailed = false;
    std::uint64_t g_listSignature = 0;
    ULONGLONG g_nextRescan = 0;
    std::size_t g_sweepIndex = 0;
    StreamerMode::Options g_options;

    // An object kept with its index in the object array, so it is known dead without reading it.
    struct Tracked {
        UObject* object = nullptr;
        int index = -1;
    };
    // Game thread only. Screens and components that show your rank emblem or ranked progress bar, found by the
    // sweep, and the clips Streamer mode hid in them, which it shows again when it goes off.
    std::vector<Tracked> g_rankHolders;
    std::vector<Tracked> g_hiddenClips;
    // Game thread only. Texts from before the hooks keep their names until they are written again. The sweep's
    // first round collects them along with the names, and HideEarlierTexts follows it.
    bool g_firstSweep = true;
    std::vector<Tracked> g_earlierTexts;
    // Game thread only. The text fields that show a stand-in, with what the game put into each, which it shows again
    // once Streamer mode goes off.
    struct MaskedText {
        std::string meant;
        std::string shown;
        bool html = false;
    };
    std::unordered_map<const void*, MaskedText> g_maskedTexts;
    std::size_t g_unmaskIndex = 0;

    unsigned char Fold(const unsigned char byte) {
        return byte >= 'A' && byte <= 'Z' ? static_cast<unsigned char>(byte + ('a' - 'A')) : byte;
    }

    // UTF-8 continuation and lead bytes count as letters, so a name never matches inside a longer word.
    bool IsWordByte(const unsigned char byte) {
        const unsigned char folded = Fold(byte);
        return byte >= 0x80 || byte == '_' || (byte >= '0' && byte <= '9') || (folded >= 'a' && folded <= 'z');
    }

    bool IsWordByte(const char character) {
        return IsWordByte(static_cast<unsigned char>(character));
    }

    // The length of the HTML tag or character reference at text[index], or 0 when there is none.
    std::size_t MarkupLength(const std::string_view text, const std::size_t index) {
        if (text[index] == '<') {
            const std::size_t end = text.find('>', index);
            return end == std::string_view::npos ? text.size() - index : end + 1 - index;
        }
        if (text[index] != '&') return 0;
        constexpr std::size_t kLongestReference = 10;
        for (std::size_t end = index + 1; end < text.size() && end <= index + kLongestReference; ++end) {
            if (text[end] == ';') return end + 1 - index;
            if (!IsWordByte(text[end]) && text[end] != '#') return 0;
        }
        return 0;
    }

    bool SameFolded(const std::string_view folded, const std::string_view text) {
        return folded.size() == text.size() && std::equal(folded.begin(), folded.end(), text.begin(), [](const char wanted, const char actual) { return static_cast<unsigned char>(wanted) == Fold(static_cast<unsigned char>(actual)); });
    }

    // The phrase that starts at text[index] and stands apart from the words around it.
    const std::string* PhraseAt(const std::string_view text, const std::size_t index) {
        if (!g_table.phraseFirstBytes[Fold(static_cast<unsigned char>(text[index]))]) return nullptr;
        for (const std::string& phrase : g_table.phrases) {
            const std::size_t end = index + phrase.size();
            if (end > text.size() || !SameFolded(phrase, text.substr(index, phrase.size()))) continue;
            const bool apartBefore = index == 0 || !IsWordByte(text[index - 1]) || !IsWordByte(phrase.front());
            const bool apartAfter = end == text.size() || !IsWordByte(text[end]) || !IsWordByte(phrase.back());
            if (apartBefore && apartAfter) return &phrase;
        }
        return nullptr;
    }

    void AppendStandIn(std::string& text, const std::string_view standIn, const bool html) {
        if (!html) {
            text.append(standIn);
            return;
        }
        for (const char character : standIn) {
            if (character == '<')
                text.append("&lt;");
            else if (character == '>')
                text.append("&gt;");
            else
                text.push_back(character);
        }
    }

    // Whether text holds a name the options hide or a match ID, outside any markup when it is HTML. If so, masked
    // receives the text with each replaced by its stand-in.
    bool Mask(const std::string_view text, const bool html, std::string& masked) {
        const std::shared_lock lock(g_tableMutex);
        if (g_table.words.empty() && g_table.phrases.empty() && g_table.matchIds.empty()) return false;

        std::string word;
        std::size_t copied = 0;
        bool replaced = false;
        const auto put = [&](const std::size_t start, const std::size_t length, const std::string_view standIn) {
            masked.append(text.substr(copied, start - copied));
            AppendStandIn(masked, standIn, html);
            copied = start + length;
            replaced = true;
        };
        const auto replace = [&](const std::size_t start, const std::string_view folded) {
            const bool local = folded == g_table.localName;
            if (StreamerMode::HidesName(folded, local)) put(start, folded.size(), StreamerMode::StandIn(folded, local));
        };
        for (std::size_t index = 0; index < text.size();) {
            if (html) {
                if (const std::size_t markup = MarkupLength(text, index)) {
                    index += markup;
                    continue;
                }
            }
            if (const std::string* phrase = PhraseAt(text, index)) {
                replace(index, *phrase);
                index += phrase->size();
                continue;
            }
            if (!IsWordByte(text[index])) {
                ++index;
                continue;
            }
            std::size_t end = index;
            word.clear();
            for (; end < text.size() && IsWordByte(text[end]); ++end)
                word.push_back(static_cast<char>(Fold(static_cast<unsigned char>(text[end]))));
            if (g_table.matchIds.contains(word))
                put(index, word.size(), kMatchIdStandIn);
            else if (g_table.words.contains(word))
                replace(index, word);
            index = end;
        }
        if (!replaced) return false;
        masked.append(text.substr(copied));
        return true;
    }

    std::string Utf8(const wchar_t* wide, const int length) {
        if (!wide || length <= 0) return {};
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide, length, nullptr, 0, nullptr, nullptr);
        if (size <= 0) return {};
        std::string utf8(static_cast<std::size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide, length, utf8.data(), size, nullptr, nullptr);
        return utf8;
    }

    std::wstring Wide(const std::string_view utf8) {
        std::wstring wide(utf8.size(), L'\0');
        wide.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), static_cast<int>(wide.size()))));
        return wide;
    }

    std::string FoldedName(const FString& text) {
        const wchar_t* const wide = text.IsValid() ? text.c_str() : nullptr;
        std::string name = wide ? Utf8(wide, static_cast<int>(wcsnlen(wide, kLongestName))) : std::string();
        std::ranges::transform(name, name.begin(), [](const char character) { return static_cast<char>(Fold(static_cast<unsigned char>(character))); });
        return name;
    }

    void Remember(const FString& text, const bool local = false) {
        std::string name = FoldedName(text);
        if (name.size() < kShortestName) return;
        const bool phrase = !std::ranges::all_of(name, [](const char character) { return IsWordByte(character); });
        {
            const std::shared_lock lock(g_tableMutex);
            const bool known = phrase ? std::ranges::find(g_table.phrases, name) != g_table.phrases.end() : g_table.words.contains(name);
            if (known && (!local || g_table.localName == name)) return;
        }
        if (local) StreamerMode::SetLocalName(name);

        const std::unique_lock lock(g_tableMutex);
        if (local) g_table.localName = name;
        if (!phrase) {
            g_table.words.insert(std::move(name));
            return;
        }
        if (std::ranges::find(g_table.phrases, name) != g_table.phrases.end()) return;
        g_table.phraseFirstBytes[static_cast<unsigned char>(name.front())] = true;
        const auto at = std::ranges::find_if(g_table.phrases, [&name](const std::string& other) { return other.size() < name.size(); });
        g_table.phrases.insert(at, std::move(name));
    }

    void RememberMatchId(const std::int64_t id) {
        if (id <= 0) return;
        std::string text = std::to_string(id);
        {
            const std::shared_lock lock(g_tableMutex);
            if (g_table.matchIds.contains(text)) return;
        }
        const std::unique_lock lock(g_tableMutex);
        g_table.matchIds.insert(std::move(text));
    }

    // The lists the game fills before it shows their names: friends, party, searches and blocks; the lobby; the
    // match's players; chat.
    struct Lists {
        const UUIDataSocial* social = nullptr;
        const UUIData_Match* match = nullptr;
        const UUIDataChatManager* chat = nullptr;
        const AGameReplicationInfo* game = nullptr;
        const ATgRepInfo_Player* local = nullptr;
    };

    Lists CurrentLists() {
        Lists lists;
        lists.game = GameContext::WorldInfo ? GameContext::WorldInfo->GRI : nullptr;
        lists.local = GameContext::ReplicationInfo;
        AHUD* const hud = GameContext::LocalHud;
        if (!hud || !hud->IsA(ATgClientHUD::StaticClass())) return lists;
        const UUIGameMoviePlayer* const movie = static_cast<ATgClientHUD*>(hud)->m_pMovie;
        const UUIDataManager* const data = movie ? movie->m_UIDataManager : nullptr;
        if (!data) return lists;
        lists.social = data->m_Social;
        lists.match = data->m_Match;
        lists.chat = data->m_Chat;
        return lists;
    }

    std::array<const TArray<UUIDataPlayer*>*, 9> SocialLists(const UUIDataSocial& social) {
        return {&social.m_AllFriends, &social.m_CrossPlatformFriends, &social.m_PortalFriends, &social.m_Party, &social.m_Search, &social.m_ReferredPlayers, &social.m_Referrers, &social.m_CheckLeaguePlayers, &social.m_Blocks};
    }

    std::array<const TArray<UUIDataPlayer*>*, 4> FriendLists(const UUIDataSocial& social) {
        return {&social.m_AllFriends, &social.m_CrossPlatformFriends, &social.m_PortalFriends, &social.m_Party};
    }

    void ShareFriendNames(const UUIDataSocial& social) {
        std::vector<std::string> names;
        for (const auto* list : FriendLists(social)) {
            for (std::size_t index = 0; index < list->Num(); ++index) {
                const UUIDataPlayer* const player = (*list)[index];
                if (player && !player->bIsSelf) names.push_back(FoldedName(player->m_sName));
            }
        }
        StreamerMode::SetFriendNames(names);
    }

    const ATgRepInfo_Player* MatchPlayer(const APlayerReplicationInfo* player) {
        return player && player->Class == ATgRepInfo_Player::StaticClass() ? static_cast<const ATgRepInfo_Player*>(player) : nullptr;
    }

    // The number in the "Enemy 3" a lobby shows in place of the member's name, or 0 when it shows the name.
    int ShownNumber(const UUIData_MatchMember& member) {
        const std::string shown = member.m_bNameHidden ? FoldedName(member.m_sName) : std::string();
        return shown.empty() || shown.back() < '0' || shown.back() > '9' ? 0 : shown.back() - '0';
    }

    // Numbers the players of the match, or outside a match those of its lobby.
    void ShareLineup(const Lists& lists) {
        std::vector<StreamerMode::LineupPlayer> players;
        const auto add = [&players](const FString& text, const bool ally, const int number) {
            std::string name = FoldedName(text);
            if (!name.empty()) players.push_back({std::move(name), ally, number});
        };

        const ATgRepInfo_Player* const local = MatchPlayer(lists.local);
        const ATgRepInfo_TaskForce* const ownTeam = local && !local->bOnlySpectator ? local->r_TaskForce : nullptr;
        if (ownTeam && lists.game) {
            for (std::size_t index = 0; index < lists.game->PRIArray.Num(); ++index) {
                const ATgRepInfo_Player* const player = MatchPlayer(lists.game->PRIArray[index]);
                if (!player || player == local || !player->r_TaskForce || player->bOnlySpectator || !GameContext::TakesPart(*player)) continue;
                add(player->PlayerName, player->r_TaskForce == ownTeam, 0);
            }
        } else if (lists.match) {
            bool hasTeams = false;
            for (std::size_t index = 0; index < lists.match->MatchMembers.Num(); ++index) {
                const UUIData_MatchMember* const member = lists.match->MatchMembers[index];
                if (!member) continue;
                const bool ally = MatchMessages::IsAlly(member).value_or(false);
                if (member->pPlayerData && member->pPlayerData->bIsSelf)
                    hasTeams = ally;
                else
                    add(member->pPlayerData ? member->pPlayerData->m_sName : member->m_sName, ally, ShownNumber(*member));
            }
            if (!hasTeams) return;
        }
        StreamerMode::SetLineup(players);
    }

    void Mix(std::uint64_t& signature, const std::uint64_t value) {
        signature = (signature ^ value) * 1099511628211ull;
    }

    template<typename T>
    void MixList(std::uint64_t& signature, const TArray<T*>& list) {
        const std::size_t count = list.Num();
        Mix(signature, count);
        if (count) Mix(signature, reinterpret_cast<std::uintptr_t>(list[count - 1]));
    }

    // Changes when a list gains, loses or replaces someone, or a player in the lobby or match gets a name or team.
    std::uint64_t ListSignature(const Lists& lists) {
        std::uint64_t signature = 14695981039346656037ull;
        Mix(signature, reinterpret_cast<std::uintptr_t>(lists.local ? lists.local->PlayerName.c_str() : nullptr));
        if (lists.social) {
            for (const auto* list : SocialLists(*lists.social))
                MixList(signature, *list);
        }
        if (lists.match) {
            Mix(signature, lists.match->dwMatchId.A);
            for (std::size_t index = 0; index < lists.match->MatchMembers.Num(); ++index) {
                const UUIData_MatchMember* const member = lists.match->MatchMembers[index];
                Mix(signature, reinterpret_cast<std::uintptr_t>(member ? member->m_sName.c_str() : nullptr));
            }
        }
        if (lists.game) {
            for (std::size_t index = 0; index < lists.game->PRIArray.Num(); ++index) {
                const APlayerReplicationInfo* const player = lists.game->PRIArray[index];
                Mix(signature, reinterpret_cast<std::uintptr_t>(player ? player->PlayerName.c_str() : nullptr));
                const ATgRepInfo_Player* const inMatch = MatchPlayer(player);
                Mix(signature, reinterpret_cast<std::uintptr_t>(inMatch ? inMatch->r_TaskForce : nullptr));
            }
        }
        if (lists.chat) {
            for (std::size_t index = 0; index < lists.chat->m_AllChatData.Num(); ++index)
                MixList(signature, lists.chat->m_AllChatData[index].ChatData);
        }
        return signature;
    }

    void RememberPlayer(const UUIDataPlayer* player) {
        if (player) Remember(player->m_sName, player->bIsSelf);
    }

    void RememberMember(const UUIData_MatchMember* member) {
        if (member && member->m_dwBotId.A == 0 && !member->m_bNameHidden) Remember(member->m_sName);
    }

    void RememberReplicated(const APlayerReplicationInfo* player) {
        if (player && !player->bBot) Remember(player->PlayerName);
    }

    void RememberSender(const UTgChatData* message) {
        if (message && message->m_dwSenderId.A != 0) Remember(message->m_sSender);
    }

    // Game thread only. Cheap while nothing changed, so the text hooks call it too: a name the game adds to a
    // list is then hidden in the very text that first shows it.
    void RefreshFromLists() {
        const Lists lists = CurrentLists();
        const std::uint64_t signature = ListSignature(lists);
        const ULONGLONG now = GetTickCount64();
        if (signature == g_listSignature && now < g_nextRescan) return;
        g_listSignature = signature;
        g_nextRescan = now + kRescanIntervalMs;

        if (lists.local) Remember(lists.local->PlayerName, true);
        if (g_options.hideOthers) ShareLineup(lists);
        if (lists.social && g_options.hideOthers && !g_options.hideFriends) ShareFriendNames(*lists.social);
        if (lists.social) {
            for (const auto* list : SocialLists(*lists.social)) {
                for (std::size_t index = 0; index < list->Num(); ++index)
                    RememberPlayer((*list)[index]);
            }
        }
        if (lists.match) {
            RememberMatchId(lists.match->dwMatchId.A);
            for (std::size_t index = 0; index < lists.match->MatchMembers.Num(); ++index)
                RememberMember(lists.match->MatchMembers[index]);
        }
        if (lists.game) {
            for (std::size_t index = 0; index < lists.game->PRIArray.Num(); ++index)
                RememberReplicated(lists.game->PRIArray[index]);
        }
        if (lists.chat) {
            for (std::size_t index = 0; index < lists.chat->m_AllChatData.Num(); ++index) {
                const auto& messages = lists.chat->m_AllChatData[index].ChatData;
                for (std::size_t message = 0; message < messages.Num(); ++message)
                    RememberSender(messages[message]);
            }
        }
    }

    const std::array<UClass*, 6>& RankHolderClasses() {
        static const std::array<UClass*, 6> classes = {UUIComponent_RankedProgress::StaticClass(), UUIScene_UICompetitive::StaticClass(), UUIScene_UILeaderboard::StaticClass(), UUIComponent_ProfileInfosRanked::StaticClass(), UUIScene_UIProfileLegacy::StaticClass(), UUIComponent_PlayPanel::StaticClass()};
        return classes;
    }

    void RememberRankHolder(UObject* object, const std::size_t index) {
        if (std::ranges::any_of(g_rankHolders, [object](const Tracked& holder) { return holder.object == object; })) return;
        g_rankHolders.push_back({object, static_cast<int>(index)});
    }

    // Names the lists do not hold, such as leaderboards, other matches' players and custom game owners, are
    // found by walking every object a slice at a time, and so are the screens that show your rank.
    void SweepObjects(const bool names) {
        static const std::array<UClass*, 9> classes = {UUIDataPlayer::StaticClass(), UUIData_MatchMember::StaticClass(), ATgRepInfo_Player::StaticClass(), UTgChatData::StaticClass(), UUIData_PlayerMatchRecord::StaticClass(), UUIData_LeaderboardPlayer::StaticClass(), UUIData_SearchListEntry::StaticClass(), UUIData_LastDamageDone::StaticClass(), UUIData_CustomMatch::StaticClass()};
        auto& objects = UObject::GetGlobalObjects();
        const std::size_t count = objects.Num();
        if (g_sweepIndex >= count) {
            g_sweepIndex = 0;
            g_firstSweep = false;
        }
        const std::size_t end = (std::min)(count, g_sweepIndex + (g_firstSweep ? kFirstSweepObjectsPerFrame : kSweepObjectsPerFrame));
        for (; g_sweepIndex < end; ++g_sweepIndex) {
            UObject* const object = objects.GetByIndex(g_sweepIndex);
            if (!object) continue;
            const UClass* const type = object->Class;
            if (!type) continue;
            if (type == UGFxObject::StaticClass()) {
                if (g_firstSweep) g_earlierTexts.push_back({object, static_cast<int>(g_sweepIndex)});
                continue;
            }
            if (std::ranges::find(RankHolderClasses(), type) != RankHolderClasses().end()) {
                RememberRankHolder(object, g_sweepIndex);
                continue;
            }
            if (!names || std::ranges::find(classes, type) == classes.end()) continue;
            if (type == classes[0])
                RememberPlayer(static_cast<const UUIDataPlayer*>(object));
            else if (type == classes[1])
                RememberMember(static_cast<const UUIData_MatchMember*>(object));
            else if (type == classes[2])
                RememberReplicated(static_cast<const APlayerReplicationInfo*>(object));
            else if (type == classes[3])
                RememberSender(static_cast<const UTgChatData*>(object));
            else if (type == classes[4]) {
                const auto* const record = static_cast<const UUIData_PlayerMatchRecord*>(object);
                if (record->nPlayerId != 0) Remember(record->sPlayer);
            } else if (type == classes[5])
                Remember(static_cast<const UUIData_LeaderboardPlayer*>(object)->sName);
            else if (type == classes[6])
                Remember(static_cast<const UUIData_SearchListEntry*>(object)->m_sPlayerName);
            else if (type == classes[7]) {
                const auto* const damage = static_cast<const UUIData_LastDamageDone*>(object);
                if (damage->m_dwSourcePlayerId.A != 0) Remember(damage->m_sSourcePlayerName);
            } else
                Remember(static_cast<const UUIData_CustomMatch*>(object)->m_sOwner);
        }
    }

    bool IsLive(const Tracked& tracked) {
        auto& objects = UObject::GetGlobalObjects();
        return tracked.index >= 0 && static_cast<std::size_t>(tracked.index) < objects.Num() && objects.GetByIndex(tracked.index) == tracked.object;
    }

    // UGFxObject::SetVisible keeps the clip hidden while m_bForceHidden is set, and remembers in m_bWantsVisible
    // whether the game wants it shown.
    void ForceHide(UGFxObject* clip) {
        if (!clip || clip->m_bForceHidden) return;
        clip->m_bForceHidden = true;
        clip->SetVisible(clip->m_bWantsVisible);
        g_hiddenClips.push_back({clip, clip->ObjectInternalInteger});
    }

    void ShowHiddenClips() {
        for (const Tracked& tracked : g_hiddenClips) {
            if (!IsLive(tracked)) continue;
            auto* const clip = static_cast<UGFxObject*>(tracked.object);
            clip->m_bForceHidden = false;
            clip->SetVisible(clip->m_bWantsVisible);
        }
        g_hiddenClips.clear();
    }

    // Your rank emblem disappears and your ranked progress bars stay empty.
    void HideRankClips() {
        std::erase_if(g_rankHolders, [](const Tracked& holder) { return !IsLive(holder); });
        const auto& classes = RankHolderClasses();
        for (const Tracked& holder : g_rankHolders) {
            UObject* const object = holder.object;
            const UClass* const type = object->Class;
            if (type == classes[0]) {
                if (UUIComponent_ProgressBarHorizontal* const bar = static_cast<UUIComponent_RankedProgress*>(object)->m_pProgress) {
                    ForceHide(bar->m_mcFill);
                    ForceHide(bar->m_mcTip);
                }
            } else if (type == classes[1])
                ForceHide(static_cast<UUIScene_UICompetitive*>(object)->m_mcOverviewRankIcon);
            else if (type == classes[2])
                ForceHide(static_cast<UUIScene_UILeaderboard*>(object)->m_mcRankIcon);
            else if (type == classes[3])
                ForceHide(static_cast<UUIComponent_ProfileInfosRanked*>(object)->m_mcOverviewRankedIcon);
            else if (type == classes[4])
                ForceHide(static_cast<UUIScene_UIProfileLegacy*>(object)->m_mcOverviewRankedIcon);
            else
                ForceHide(static_cast<UUIComponent_PlayPanel*>(object)->m_mcRankedProgressRankIcon);
        }
    }

    void RefreshOnGameThread() {
        if (GetCurrentThreadId() == g_gameThread) RefreshFromLists();
    }

    std::string_view TextView(const char* text, const std::size_t length) {
        return length == kWholeText ? std::string_view(text) : std::string_view(text, length);
    }

    std::string_view NodeText(const void* handle, const std::size_t offset) {
        const auto* const node = *reinterpret_cast<const char* const* const*>(static_cast<const char*>(handle) + offset);
        const char* const text = node ? *node : nullptr;
        return text ? std::string_view(text, strnlen(text, kLongestPath)) : std::string_view();
    }

    const HiddenField* HiddenFieldOf(const void* textField) {
        const void* const handle = *reinterpret_cast<const void* const*>(static_cast<const char*>(textField) + kNameHandleOffset);
        if (!handle || *reinterpret_cast<const void* const*>(static_cast<const char*>(handle) + 0x8) != textField) return nullptr;
        const std::string_view name = NodeText(handle, 0x10);
        std::string_view path;
        for (const HiddenField& field : kHiddenFields) {
            if (field.name != name) continue;
            if (path.empty()) path = NodeText(handle, 0x18);
            if (path.find(field.parent) != std::string_view::npos) return &field;
        }
        return nullptr;
    }

    // Scaleform's DisplayObject behind a GFxObject, or null without one. Its Value keeps the type at +0x18 and, for
    // a display object, the CharacterHandle at +0x20.
    const void* DisplayObjectOf(const UGFxObject& object) {
        constexpr int typeMask = 0x8F;
        constexpr int displayObject = 0xA;
        const char* const value = reinterpret_cast<const char*>(object.Value);
        if ((*reinterpret_cast<const int*>(value + 0x18) & typeMask) != displayObject) return nullptr;
        return *reinterpret_cast<const void* const*>(*reinterpret_cast<const char* const*>(value + 0x20) + 0x8);
    }

    // Writes each text that shows what the hooks hide once more, which takes it through them.
    void HideEarlierTexts() {
        if (g_firstSweep) return;
        for (std::size_t looked = 0; looked < kEarlierTextsPerFrame && !g_earlierTexts.empty(); ++looked) {
            const Tracked tracked = g_earlierTexts.back();
            g_earlierTexts.pop_back();
            // Another object can have taken its place by now.
            if (!IsLive(tracked) || tracked.object->Class != UGFxObject::StaticClass()) continue;
            auto* const object = static_cast<UGFxObject*>(tracked.object);
            const void* const shown = DisplayObjectOf(*object);
            if (!shown) continue;
            const FString text = object->GetText();
            if (!text.IsValid()) continue;
            std::string masked;
            if (!HiddenFieldOf(shown) && !Mask(Utf8(text.c_str(), static_cast<int>(wcslen(text.c_str()))), false, masked)) continue;
            // With its colours and sizes, where it is a field that has them.
            const FString html = object->GetString(L"htmlText");
            object->SetText(html.IsValid() ? html : text, nullptr);
        }
    }

    bool IsDigit(const char character) {
        return character >= '0' && character <= '9';
    }

    // The field's text with its numbers, or all of its text, replaced by one stand-in, keeping any HTML tags.
    std::string HideFieldText(const HiddenField& field, const std::string_view text, const bool html) {
        std::string hidden;
        bool standInPut = false;
        for (std::size_t index = 0; index < text.size();) {
            if (html && text[index] == '<') {
                const std::size_t markup = MarkupLength(text, index);
                hidden.append(text.substr(index, markup));
                index += markup;
            } else if (field.shortestNumber == 0) {
                if (!standInPut) AppendStandIn(hidden, field.standIn, html);
                standInPut = true;
                ++index;
            } else if (IsDigit(text[index])) {
                const std::size_t start = index;
                while (index < text.size() && IsDigit(text[index]))
                    ++index;
                if (index - start >= field.shortestNumber)
                    AppendStandIn(hidden, field.standIn, html);
                else
                    hidden.append(text.substr(start, index - start));
            } else
                hidden.push_back(text[index++]);
        }
        return hidden;
    }

    bool HookedSetTextValue(void* textField, const char* text, const bool html, const bool notifyVariable) {
        std::string masked;
        bool hidden = false;
        if (text) {
            if (const HiddenField* field = HiddenFieldOf(textField)) {
                masked = HideFieldText(*field, text, html);
                hidden = true;
            } else {
                RefreshOnGameThread();
                hidden = Mask(text, html, masked);
            }
        }
        if (GetCurrentThreadId() == g_gameThread) {
            if (hidden)
                g_maskedTexts.insert_or_assign(textField, MaskedText{text, masked, html});
            else
                g_maskedTexts.erase(textField);
        }
        return g_setTextValue(textField, hidden ? masked.c_str() : text, html, notifyVariable);
    }

    // What a field reads as, without line breaks, which markup and GetText tell in different ways.
    std::string Readable(const std::string_view text, const bool html) {
        constexpr std::array<std::pair<std::string_view, char>, 3> references{{{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}}};
        std::string readable;
        for (std::size_t index = 0; index < text.size();) {
            const std::size_t markup = html ? MarkupLength(text, index) : 0;
            if (markup) {
                const auto reference = std::ranges::find(references, text.substr(index, markup), &std::pair<std::string_view, char>::first);
                if (reference != references.end()) readable.push_back(reference->second);
            } else if (text[index] != '\r' && text[index] != '\n') {
                readable.push_back(text[index]);
            }
            index += (std::max)(markup, std::size_t{1});
        }
        return readable;
    }

    // While Streamer mode is off: gives the fields that still show a stand-in their own texts back, looking at some of the
    // objects each frame.
    void ShowMaskedTexts() {
        if (g_maskedTexts.empty()) return;
        auto& objects = UObject::GetGlobalObjects();
        const std::size_t count = objects.Num();
        const std::size_t end = (std::min)(count, g_unmaskIndex + kFirstSweepObjectsPerFrame);
        for (; g_unmaskIndex < end; ++g_unmaskIndex) {
            UObject* const object = objects.GetByIndex(g_unmaskIndex);
            if (!object || object->Class != UGFxObject::StaticClass()) continue;
            auto* const field = static_cast<UGFxObject*>(object);
            const auto masked = g_maskedTexts.extract(DisplayObjectOf(*field));
            if (!masked) continue;
            const MaskedText& text = masked.mapped();
            const FString now = field->GetText();
            if (!now.IsValid() || Readable(Utf8(now.c_str(), static_cast<int>(wcslen(now.c_str()))), false) != Readable(text.shown, text.html)) continue;
            field->SetText(FString(Wide(text.meant).c_str()), nullptr);
        }
        if (g_unmaskIndex < count) return;
        g_maskedTexts.clear();
        g_unmaskIndex = 0;
    }

    void HookedAppendText(void* document, const char* text, const std::size_t length) {
        std::string masked;
        if (text) {
            RefreshOnGameThread();
            if (Mask(TextView(text, length), false, masked)) return g_appendText(document, masked.c_str(), masked.size());
        }
        g_appendText(document, text, length);
    }

    void HookedAppendHtml(void* document, const char* text, const std::size_t length, const bool condenseWhite, void* images) {
        std::string masked;
        if (text) {
            RefreshOnGameThread();
            if (Mask(TextView(text, length), true, masked)) return g_appendHtml(document, masked.c_str(), masked.size(), condenseWhite, images);
        }
        g_appendHtml(document, text, length, condenseWhite, images);
    }

    int DrawMaskedCanvasText(const DrawCanvasText_t draw, void* canvas, const float x, const float y, const FString* text, void* font, const std::uint32_t color, const float scale) {
        const wchar_t* const wide = text && text->IsValid() ? text->c_str() : nullptr;
        if (!wide || !*wide) return draw(canvas, x, y, text, font, color, scale);
        RefreshOnGameThread();
        std::string masked;
        if (!Mask(Utf8(wide, static_cast<int>(wcslen(wide))), false, masked)) return draw(canvas, x, y, text, font, color, scale);
        const std::wstring maskedWide = Wide(masked);
        const FString shown(maskedWide.c_str());
        return draw(canvas, x, y, &shown, font, color, scale);
    }

    int HookedDrawNameText(void* canvas, const float x, const float y, const FString* text, void* font, const std::uint32_t color, const float scale) {
        return DrawMaskedCanvasText(g_drawNameText, canvas, x, y, text, font, color, scale);
    }

    int HookedDrawScaledString(void* canvas, const float x, const float y, const FString* text, void* font, const std::uint32_t color, const float scale) {
        return DrawMaskedCanvasText(g_drawScaledString, canvas, x, y, text, font, color, scale);
    }

    template<typename Function>
    void LookUp(Function& function, const char* pattern) {
        function = reinterpret_cast<Function>(ModuleScanner::FindPattern(pattern, L"Paladins.exe"));
    }

    bool Install() {
        if (!g_lookedUp) {
            g_lookedUp = true;
            LookUp(g_setTextValue, kSetTextValuePattern);
            LookUp(g_appendText, kAppendTextPattern);
            LookUp(g_appendHtml, kAppendHtmlPattern);
            LookUp(g_drawNameText, kDrawNameTextPattern);
            LookUp(g_drawScaledString, kDrawScaledStringPattern);
            g_attachFailed = !g_setTextValue || !g_appendText || !g_appendHtml || !g_drawNameText || !g_drawScaledString;
            if (g_attachFailed) DebugLog::Print("streamer mode: signatures not found: setTextValue=%p appendText=%p appendHtml=%p drawNameText=%p drawScaledString=%p", reinterpret_cast<void*>(g_setTextValue), reinterpret_cast<void*>(g_appendText), reinterpret_cast<void*>(g_appendHtml), reinterpret_cast<void*>(g_drawNameText), reinterpret_cast<void*>(g_drawScaledString));
        }
        if (g_attachFailed) return false;

        DetourTransaction transaction("Streamer mode", DetourTransaction::Threads::All);
        transaction.Attach(&g_setTextValue, HookedSetTextValue, "SetTextValue");
        transaction.Attach(&g_appendText, HookedAppendText, "AppendText");
        transaction.Attach(&g_appendHtml, HookedAppendHtml, "AppendHtml");
        transaction.Attach(&g_drawNameText, HookedDrawNameText, "DrawNameText");
        transaction.Attach(&g_drawScaledString, HookedDrawScaledString, "DrawScaledString");
        g_installed = transaction.Commit();
        g_attachFailed = !g_installed;
        return g_installed;
    }

    void Remove() {
        // With an empty table the hooks pass every text through, even if they cannot be removed.
        {
            const std::unique_lock lock(g_tableMutex);
            g_table = {};
        }
        g_listSignature = 0;
        g_nextRescan = 0;
        g_sweepIndex = 0;
        g_firstSweep = true;
        g_earlierTexts.clear();
        StreamerMode::SetFriendNames({});
        ShowHiddenClips();
        g_rankHolders.clear();
        if (g_detachFailed) return;

        DetourTransaction transaction("Streamer mode", DetourTransaction::Threads::All);
        transaction.Detach(&g_setTextValue, HookedSetTextValue, "SetTextValue");
        transaction.Detach(&g_appendText, HookedAppendText, "AppendText");
        transaction.Detach(&g_appendHtml, HookedAppendHtml, "AppendHtml");
        transaction.Detach(&g_drawNameText, HookedDrawNameText, "DrawNameText");
        transaction.Detach(&g_drawScaledString, HookedDrawScaledString, "DrawScaledString");
        g_installed = !transaction.Commit();
        g_detachFailed = g_installed;
    }
} // namespace

namespace StreamerModeHook {
    void Update(const bool enabled, const StreamerMode::Options& options) {
        if (!enabled) {
            if (g_installed) Remove();
            ShowMaskedTexts();
            return;
        }
        g_unmaskIndex = 0;
        g_gameThread = GetCurrentThreadId();
        if (!g_installed && !Install()) return;
        if (options.hideOthers != g_options.hideOthers || options.hideFriends != g_options.hideFriends) g_nextRescan = 0;
        g_options = options;
        RefreshFromLists();
        // Only names of others come from the sweep alone.
        SweepObjects(options.hideOthers);
        HideEarlierTexts();
        HideRankClips();
    }
} // namespace StreamerModeHook
