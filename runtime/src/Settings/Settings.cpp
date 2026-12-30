#include "Settings.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "ext/json.hpp"
#include "src/State/OverlayState.h"
#include "src/Input/InputBinding.h"
#include "src/Overlay/UiScale.h"
#include "src/Platform/DebugLog.h"
#include "src/Runtime/BuildConfig.h"

namespace {
    namespace fs = std::filesystem;
    using json = nlohmann::json;

    constexpr int kSettingsSchemaVersion = 6;
    constexpr std::uint32_t kSettingsLockTimeoutMs = 5000;
    constexpr int kFileRetryCount = 5;
    constexpr std::uint32_t kFileRetryDelayMs = 20;
    constexpr const wchar_t* kInterfaceSettingsFileName = L"shared.json";
    constexpr const wchar_t* kLegacyInterfaceSettingsFileName = L"common.json";
    std::mutex g_productProviderMutex;
    std::vector<Settings::ProductProvider> g_productProviders;

    fs::path g_activeSettingsPath;
    bool g_ownsOverlayRuntime = false;
#ifdef _WIN32
    class SettingsStorageLock {
    public:
        SettingsStorageLock() {
            if (t_depth > 0) {
                ++t_depth;
                owns_ = true;
                return;
            }

            handle_ = CreateMutexW(nullptr, FALSE, L"Local\\WolperSettingsStorage");
            if (!handle_) return;
            const DWORD result = WaitForSingleObject(handle_, kSettingsLockTimeoutMs);
            owns_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
            if (owns_) {
                ++t_depth;
                return;
            }
            CloseHandle(handle_);
            handle_ = nullptr;
        }

        SettingsStorageLock(const SettingsStorageLock&) = delete;
        SettingsStorageLock& operator=(const SettingsStorageLock&) = delete;

        ~SettingsStorageLock() {
            if (!owns_) return;
            --t_depth;
            if (!handle_) return;
            ReleaseMutex(handle_);
            CloseHandle(handle_);
        }

        bool OwnsLock() const {
            return owns_;
        }

    private:
        static inline thread_local unsigned int t_depth = 0;
        HANDLE handle_ = nullptr;
        bool owns_ = false;
    };

    fs::path SettingsPathFor(const wchar_t* fileName) {
        wchar_t appData[32768]{};
        size_t length = 0;
        if (_wgetenv_s(&length, appData, _countof(appData), L"APPDATA") != 0 || length == 0) {
            return fs::path(fileName);
        }
        return fs::path(appData) / L"Wolper" / fileName;
    }

    void PauseBeforeRetry() {
        Sleep(kFileRetryDelayMs);
    }
#else
    // One module owns the browser's page, and its writer thread writes one file at a time: nothing to share.
    class SettingsStorageLock {
    public:
        bool OwnsLock() const {
            return true;
        }
    };

    // The page's own storage (Web::MountPageStorage).
    fs::path SettingsPathFor(const wchar_t* fileName) {
        return fs::path("/cache/settings") / fileName;
    }

    void PauseBeforeRetry() {
        std::this_thread::sleep_for(std::chrono::milliseconds(kFileRetryDelayMs));
    }
#endif

    fs::path CurrentSettingsPath() {
        return SettingsPathFor(BuildConfig::SettingsFileName);
    }

    fs::path InterfaceSettingsPath() {
        return SettingsPathFor(kInterfaceSettingsFileName);
    }

    fs::path LegacyInterfaceSettingsPath() {
        return SettingsPathFor(kLegacyInterfaceSettingsFileName);
    }

    // Earlier versions kept some product fields in <product>.internal.json.
    fs::path LegacyProductSettingsPath() {
        const fs::path configured(BuildConfig::SettingsFileName);
        std::wstring fileName = configured.stem().wstring();
        fileName += L".internal";
        fileName += configured.extension().wstring();
        return SettingsPathFor(fileName.c_str());
    }

    void LogSettingsError(const wchar_t* operation, const fs::path& path, const wchar_t* detail = nullptr) {
        std::wstring message = L"[Wolper settings] ";
        message += operation;
        message += L": ";
        message += path.wstring();
        if (detail && *detail) {
            message += L" (";
            message += detail;
            message += L")";
        }
        message += L"\n";
        if constexpr (DebugLog::Enabled) {
#ifdef _WIN32
            OutputDebugStringW(message.c_str());
#else
            DebugLog::Print(L"%ls", message.c_str());
#endif
        }
    }

    void RemoveTemporary(const fs::path& path) {
#ifdef _WIN32
        DeleteFileW(path.c_str());
#else
        std::error_code ignored;
        fs::remove(path, ignored);
#endif
    }

    std::wstring WriterSuffix() {
#ifdef _WIN32
        return std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId());
#else
        return std::to_wstring(std::hash<std::thread::id>{}(std::this_thread::get_id()));
#endif
    }

    template<typename T>
    bool ReadValue(const json& object, const char* key, T& value) {
        try {
            if (!object.contains(key)) return false;
            value = object.at(key).get<T>();
            return true;
        } catch (...) {
            return false;
        }
    }

    bool SettingsFileExists(const fs::path& path) {
        std::error_code error;
        const bool exists = fs::exists(path, error);
        if (error) {
            LogSettingsError(L"could not inspect", path);
            return false;
        }
        return exists;
    }

    void ClampSettings() {
        overlayState.uiAccent = std::clamp(overlayState.uiAccent, 0, 5);
        overlayState.uiScale = UiScale::Clamp(overlayState.uiScale);
        overlayState.uiSoundVolume = std::clamp(overlayState.uiSoundVolume, 0.0f, 100.0f);
        overlayState.uiSoundPitch = std::clamp(overlayState.uiSoundPitch, 60.0f, 140.0f);
        std::vector<int> dockOrder;
        for (const int tab : overlayState.dockOrder) {
            if (std::find(dockOrder.begin(), dockOrder.end(), tab) == dockOrder.end()) dockOrder.push_back(tab);
        }
        overlayState.dockOrder = std::move(dockOrder);
        if (!InputBinding::IsValidMenuCode(overlayKeybinds.menuToggle)) {
            overlayKeybinds.menuToggle = BuildConfig::DefaultMenuKey;
        }
        if (!InputBinding::IsValidCode(overlayKeybinds.menuSearch)) overlayKeybinds.menuSearch = BuildConfig::DefaultSearchKey;
    }

    std::vector<Settings::ProductProvider> ProductProviders() {
        std::scoped_lock lock(g_productProviderMutex);
        return g_productProviders;
    }

    bool ApplyInterfaceSettings(const json& root) {
        bool applied = false;
        if (root.contains("features") && root.at("features").is_object()) {
            applied |= ReadValue(root.at("features"), "uiAccent", overlayState.uiAccent);
            applied |= ReadValue(root.at("features"), "uiScale", overlayState.uiScale);
            applied |= ReadValue(root.at("features"), "uiSounds", overlayState.uiSounds);
            applied |= ReadValue(root.at("features"), "uiSoundVolume", overlayState.uiSoundVolume);
            applied |= ReadValue(root.at("features"), "uiSoundPitch", overlayState.uiSoundPitch);
            applied |= ReadValue(root.at("features"), "streamerMode", overlayState.streamerMode);
            applied |= ReadValue(root.at("features"), "streamerHideLocal", overlayState.streamerHideLocal);
            applied |= ReadValue(root.at("features"), "streamerHideOthers", overlayState.streamerHideOthers);
            applied |= ReadValue(root.at("features"), "streamerHideFriends", overlayState.streamerHideFriends);
            applied |= ReadValue(root.at("features"), "streamerGameOnly", overlayState.streamerGameOnly);
            applied |= ReadValue(root.at("features"), "firstLoadNoticeShown", overlayState.firstLoadNoticeShown);
            applied |= ReadValue(root.at("features"), "dockOrder", overlayState.dockOrder);
        }
        if (root.contains("keybinds") && root.at("keybinds").is_object()) {
            applied |= ReadValue(root.at("keybinds"), "menuToggle", overlayKeybinds.menuToggle);
            applied |= ReadValue(root.at("keybinds"), "menuSearch", overlayKeybinds.menuSearch);
        }
        return applied;
    }

    void ApplyProductSettings(const json& root) {
        ApplyInterfaceSettings(root);
        for (const Settings::ProductProvider& provider : ProductProviders()) {
            if (provider.load) provider.load(root);
        }
    }

    // Retries transient file-open failures during atomic replacement.
    bool ReadSettingsJson(const fs::path& path, json& root) {
        for (int attempt = 0; attempt < kFileRetryCount; ++attempt) {
            std::ifstream input(path, std::ios::binary);
            if (input.is_open()) {
                try {
                    input >> root;
                } catch (...) {
                    LogSettingsError(L"could not parse", path);
                    return false;
                }
                if (root.is_object()) return true;
                LogSettingsError(L"ignored invalid root", path);
                return false;
            }
            PauseBeforeRetry();
        }
        LogSettingsError(L"could not open", path);
        return false;
    }

    bool ReadSettingsFile(const fs::path& path, const bool interfaceOnly) {
        const SettingsStorageLock lock;
        json root;
        if (!ReadSettingsJson(path, root)) return false;
        if (interfaceOnly) {
            return ApplyInterfaceSettings(root);
        } else {
            ApplyProductSettings(root);
        }
        return true;
    }

    template<typename T>
    struct MigratedValue {
        T value{};
        fs::file_time_type writeTime{};
        bool present = false;
        bool customized = false;
        bool hasWriteTime = false;
    };

    struct MigratedInterfaceSettings {
        MigratedValue<int> accent;
        MigratedValue<float> scale;
        MigratedValue<bool> sounds;
        MigratedValue<float> soundVolume;
        MigratedValue<float> soundPitch;
        MigratedValue<int> menuToggle;
    };

    template<typename T>
    void ConsiderMigratedValue(MigratedValue<T>& selected, const T value, const T defaultValue, const fs::file_time_type writeTime, const bool hasWriteTime) {
        const bool customized = value != defaultValue;
        const bool preferred = !selected.present || (customized != selected.customized ? customized : (hasWriteTime != selected.hasWriteTime ? hasWriteTime : hasWriteTime && writeTime > selected.writeTime));
        if (!preferred) return;

        selected.value = value;
        selected.writeTime = writeTime;
        selected.present = true;
        selected.customized = customized;
        selected.hasWriteTime = hasWriteTime;
    }

    void CollectMigratedInterfaceSettings(const fs::path& path, MigratedInterfaceSettings& migrated) {
        json root;
        if (!ReadSettingsJson(path, root)) return;

        std::error_code timeError;
        const fs::file_time_type writeTime = fs::last_write_time(path, timeError);
        const bool hasWriteTime = !timeError;

        if (root.contains("features") && root.at("features").is_object()) {
            const json& features = root.at("features");

            int accent = 0;
            if (ReadValue(features, "uiAccent", accent) && accent >= 0 && accent <= 5) {
                ConsiderMigratedValue(migrated.accent, accent, 0, writeTime, hasWriteTime);
            }

            float scale = UiScale::kDefault;
            if (ReadValue(features, "uiScale", scale) && scale == UiScale::Clamp(scale)) {
                ConsiderMigratedValue(migrated.scale, scale, UiScale::kDefault, writeTime, hasWriteTime);
            }

            bool sounds = true;
            if (ReadValue(features, "uiSounds", sounds)) {
                ConsiderMigratedValue(migrated.sounds, sounds, true, writeTime, hasWriteTime);
            }

            float soundVolume = 35.0f;
            if (ReadValue(features, "uiSoundVolume", soundVolume) && soundVolume >= 0.0f && soundVolume <= 100.0f) {
                ConsiderMigratedValue(migrated.soundVolume, soundVolume, 35.0f, writeTime, hasWriteTime);
            }

            float soundPitch = 100.0f;
            if (ReadValue(features, "uiSoundPitch", soundPitch) && soundPitch >= 60.0f && soundPitch <= 140.0f) {
                ConsiderMigratedValue(migrated.soundPitch, soundPitch, 100.0f, writeTime, hasWriteTime);
            }
        }

        if (root.contains("keybinds") && root.at("keybinds").is_object()) {
            int menuToggle = BuildConfig::DefaultMenuKey;
            if (ReadValue(root.at("keybinds"), "menuToggle", menuToggle) && InputBinding::IsValidMenuCode(menuToggle)) {
                ConsiderMigratedValue(migrated.menuToggle, menuToggle, BuildConfig::DefaultMenuKey, writeTime, hasWriteTime);
            }
        }
    }

    bool MigrateInterfaceSettings() {
        const fs::path interfacePath = InterfaceSettingsPath();
        fs::path directory = interfacePath.parent_path();
        if (directory.empty()) directory = L".";

        MigratedInterfaceSettings migrated;
        std::error_code iteratorError;
        fs::directory_iterator iterator(directory, iteratorError);
        const fs::directory_iterator end;
        while (!iteratorError && iterator != end) {
            std::error_code entryError;
            const fs::directory_entry& entry = *iterator;
            const fs::path path = entry.path();
            if (entry.is_regular_file(entryError) && !entryError && path.extension() == L".json" && path.filename() != interfacePath.filename() && path.stem().extension() != L".internal") {
                CollectMigratedInterfaceSettings(path, migrated);
            }
            iterator.increment(iteratorError);
        }

        bool applied = false;
        if (migrated.accent.present) {
            overlayState.uiAccent = migrated.accent.value;
            applied = true;
        }
        if (migrated.scale.present) {
            overlayState.uiScale = migrated.scale.value;
            applied = true;
        }
        if (migrated.sounds.present) {
            overlayState.uiSounds = migrated.sounds.value;
            applied = true;
        }
        if (migrated.soundVolume.present) {
            overlayState.uiSoundVolume = migrated.soundVolume.value;
            applied = true;
        }
        if (migrated.soundPitch.present) {
            overlayState.uiSoundPitch = migrated.soundPitch.value;
            applied = true;
        }
        if (migrated.menuToggle.present) {
            overlayKeybinds.menuToggle = migrated.menuToggle.value;
            applied = true;
        }
        return applied;
    }

    json BuildSettingsRoot(json root) {
        if (!root.is_object()) root = json::object();
        json features = root.contains("features") && root.at("features").is_object() ? root.at("features") : json::object();
        json binds = root.contains("keybinds") && root.at("keybinds").is_object() ? root.at("keybinds") : json::object();
        root.erase("schemaVersion");
        features["uiAccent"] = overlayState.uiAccent;
        features["uiScale"] = overlayState.uiScale;
        features["uiSounds"] = overlayState.uiSounds;
        features["uiSoundVolume"] = overlayState.uiSoundVolume;
        features["uiSoundPitch"] = overlayState.uiSoundPitch;
        features.erase("uiFewerRedraws");
        binds["menuToggle"] = overlayKeybinds.menuToggle;

        for (const Settings::ProductProvider& provider : ProductProviders()) {
            if (provider.save) provider.save(root, features, binds);
        }
        root["features"] = std::move(features);
        root["keybinds"] = std::move(binds);
        return root;
    }

    json BuildInterfaceSettingsRoot() {
        json root = json::object();
        root["schemaVersion"] = kSettingsSchemaVersion;
        root["features"] = {
            {"uiAccent", overlayState.uiAccent},
            {"uiScale", overlayState.uiScale},
            {"uiSounds", overlayState.uiSounds},
            {"uiSoundVolume", overlayState.uiSoundVolume},
            {"uiSoundPitch", overlayState.uiSoundPitch},
            {"streamerMode", overlayState.streamerMode},
            {"streamerHideLocal", overlayState.streamerHideLocal},
            {"streamerHideOthers", overlayState.streamerHideOthers},
            {"streamerHideFriends", overlayState.streamerHideFriends},
            {"streamerGameOnly", overlayState.streamerGameOnly},
            {"firstLoadNoticeShown", overlayState.firstLoadNoticeShown},
            {"dockOrder", overlayState.dockOrder},
        };
        root["keybinds"] = {{"menuToggle", overlayKeybinds.menuToggle}, {"menuSearch", overlayKeybinds.menuSearch}};
        return root;
    }

    bool ReplaceSettingsFile(const fs::path& temporaryPath, const fs::path& path) {
#ifdef _WIN32
        for (int attempt = 0; attempt < kFileRetryCount; ++attempt) {
            if (MoveFileExW(temporaryPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                return true;
            }
            const DWORD error = GetLastError();
            if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED && error != ERROR_LOCK_VIOLATION) {
                break;
            }
            PauseBeforeRetry();
        }
        return false;
#else
        std::error_code error;
        fs::rename(temporaryPath, path, error);
        return !error;
#endif
    }

    bool WriteSettingsAtomically(const fs::path& path, const json& root) {
        const SettingsStorageLock lock;
        if (!lock.OwnsLock()) {
            LogSettingsError(L"write lock timed out", path);
            return false;
        }

        std::error_code error;
        if (path.has_parent_path()) {
            fs::create_directories(path.parent_path(), error);
            if (error) {
                LogSettingsError(L"could not create directory", path);
                return false;
            }
        }

        std::wstring temporaryName = path.wstring();
        temporaryName += L".tmp.";
        temporaryName += WriterSuffix();
        const fs::path temporaryPath(temporaryName);

        try {
            const std::string payload = root.dump(2) + "\n";
            std::ofstream output(temporaryPath, std::ios::binary | std::ios::trunc);
            if (!output.is_open()) {
                LogSettingsError(L"could not create temporary file", path);
                return false;
            }
            output.write(payload.data(), static_cast<std::streamsize>(payload.size()));
            output.flush();
            if (!output.good()) {
                output.close();
                RemoveTemporary(temporaryPath);
                LogSettingsError(L"could not write temporary file", path);
                return false;
            }
            output.close();
        } catch (...) {
            RemoveTemporary(temporaryPath);
            LogSettingsError(L"could not serialize", path);
            return false;
        }

        if (!ReplaceSettingsFile(temporaryPath, path)) {
            RemoveTemporary(temporaryPath);
            LogSettingsError(L"could not replace", path);
            return false;
        }
        return true;
    }

    // Writes settings files away from the thread that saves: every module saves when the menu closes, from the frame,
    // and the flushed writes cost that frame tens of milliseconds. The newest content for a file wins.
    class BackgroundWriter {
    public:
        void Queue(const fs::path& path, json root) {
            {
                const std::scoped_lock lock(mutex_);
                pending_.insert_or_assign(path.wstring(), std::move(root));
                if (running_) return;
                running_ = true;
            }
#ifdef _WIN32
            // The thread holds the module until its last write, so the module can't unload under it.
            HMODULE module = nullptr;
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&Thread), &module)) {
                if (HANDLE thread = CreateThread(nullptr, 0, &Thread, module, 0, nullptr)) {
                    CloseHandle(thread);
                    return;
                }
                FreeLibrary(module);
            }
            Run();
#else
            std::thread([this] { Run(); }).detach();
#endif
        }

    private:
#ifdef _WIN32
        static DWORD WINAPI Thread(void* module);
#endif
        // Ends once nothing waits, so the next save starts a new thread.
        void Run() {
            for (;;) {
                std::wstring path;
                json root;
                {
                    const std::scoped_lock lock(mutex_);
                    if (pending_.empty()) {
                        running_ = false;
                        return;
                    }
                    auto next = pending_.extract(pending_.begin());
                    path = std::move(next.key());
                    root = std::move(next.mapped());
                }
                WriteSettingsAtomically(path, root);
            }
        }

        std::mutex mutex_;
        std::map<std::wstring, json> pending_;
        bool running_ = false;
    };
    // Never destroyed: a write can still be running as the process exits.
    BackgroundWriter& Writer() {
        static auto* writer = new BackgroundWriter;
        return *writer;
    }
#ifdef _WIN32
    DWORD WINAPI BackgroundWriter::Thread(void* module) {
        Writer().Run();
        FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
    }
#endif

    bool RemoveProductSchemaVersion(const fs::path& path) {
        json root;
        if (!ReadSettingsJson(path, root) || root.erase("schemaVersion") == 0) return false;
        return WriteSettingsAtomically(path, root);
    }

    // Applies a legacy product file over the current values, folds it into the
    // product file, and removes it once that write succeeds.
    bool ImportLegacyProductSettings(const fs::path& productPath) {
        const fs::path legacyPath = LegacyProductSettingsPath();
        json legacy;
        if (!SettingsFileExists(legacyPath) || !ReadSettingsJson(legacyPath, legacy)) return false;
        for (const Settings::ProductProvider& provider : ProductProviders()) {
            if (provider.load) provider.load(legacy);
        }

        json root = json::object();
        if (SettingsFileExists(productPath)) ReadSettingsJson(productPath, root);
        if (!WriteSettingsAtomically(productPath, BuildSettingsRoot(std::move(root)))) return true;
        std::error_code error;
        fs::remove(legacyPath, error);
        if (error) LogSettingsError(L"could not remove legacy product settings", legacyPath);
        return true;
    }

    void RemoveLegacyInterfaceSettingsFile() {
        const fs::path path = LegacyInterfaceSettingsPath();
        std::error_code error;
        fs::remove(path, error);
        if (error) LogSettingsError(L"could not remove legacy interface settings", path);
    }
} // namespace

namespace Settings {
    void RegisterProduct(const ProductProvider provider) {
        if (!provider.reset && !provider.load && !provider.save) return;
        std::scoped_lock lock(g_productProviderMutex);
        const auto duplicate = std::find_if(g_productProviders.begin(), g_productProviders.end(), [&](const ProductProvider& existing) { return existing.reset == provider.reset && existing.load == provider.load && existing.save == provider.save; });
        if (duplicate == g_productProviders.end()) {
            g_productProviders.push_back(provider);
        }
    }
} // namespace Settings

void InitializeSettings(const bool ownsOverlayRuntime) {
    g_activeSettingsPath.clear();
    g_ownsOverlayRuntime = ownsOverlayRuntime;
    overlayState.menuOpen.store(false, std::memory_order_release);
    overlayState.menuRebinding.store(false, std::memory_order_release);
    overlayState.uiAccent = 0;
    overlayState.uiScale = UiScale::kDefault;
    overlayState.uiSounds = true;
    overlayState.uiSoundVolume = 35.0f;
    overlayState.uiSoundPitch = 100.0f;
    overlayState.streamerMode = false;
    overlayState.streamerHideLocal = true;
    overlayState.streamerHideOthers = true;
    overlayState.streamerHideFriends = true;
    overlayState.streamerGameOnly = false;
    overlayState.firstLoadNoticeShown = false;
    overlayState.dockOrder.clear();

    overlayKeybinds.menuToggle = BuildConfig::DefaultMenuKey;
    overlayKeybinds.menuSearch = BuildConfig::DefaultSearchKey;
    for (const Settings::ProductProvider& provider : ProductProviders()) {
        if (provider.reset) provider.reset();
    }
    DebugLog::Print("settings defaults initialized: ownsOverlayRuntime=%d menuToggle=%d (0x%02X)", ownsOverlayRuntime ? 1 : 0, overlayKeybinds.menuToggle, overlayKeybinds.menuToggle);
}

void LoadSettings() {
    const SettingsStorageLock lock;

    const fs::path path = CurrentSettingsPath();
    g_activeSettingsPath = path;
    const bool productFileExists = SettingsFileExists(path);
    bool productFileLoaded = false;
    if (productFileExists) {
        productFileLoaded = ReadSettingsFile(path, false);
    }
    const bool productSchemaRemoved = productFileLoaded && RemoveProductSchemaVersion(path);

    const fs::path interfacePath = InterfaceSettingsPath();
    const bool interfaceFileExists = SettingsFileExists(interfacePath);
    const bool interfaceFileLoaded = interfaceFileExists && ReadSettingsFile(interfacePath, true);
    const fs::path legacyInterfacePath = LegacyInterfaceSettingsPath();
    const bool legacyInterfaceFileLoaded = !interfaceFileLoaded && SettingsFileExists(legacyInterfacePath) && ReadSettingsFile(legacyInterfacePath, true);
    const bool interfaceSettingsMigrated = !interfaceFileLoaded && (legacyInterfaceFileLoaded || MigrateInterfaceSettings());
    ClampSettings();
    const bool legacyProductSettingsImported = ImportLegacyProductSettings(path);
    const bool interfaceSettingsSeeded = g_ownsOverlayRuntime && !interfaceFileLoaded && WriteSettingsAtomically(interfacePath, BuildInterfaceSettingsRoot());
    if (g_ownsOverlayRuntime && (interfaceFileLoaded || interfaceSettingsSeeded)) {
        RemoveLegacyInterfaceSettingsFile();
    }
    DebugLog::Print(L"settings load: productPath=%ls exists=%d loaded=%d schemaRemoved=%d legacyImported=%d interfacePath=%ls exists=%d loaded=%d migrated=%d seeded=%d effectiveMenuToggle=%d (0x%02X)", path.c_str(), productFileExists ? 1 : 0, productFileLoaded ? 1 : 0, productSchemaRemoved ? 1 : 0, legacyProductSettingsImported ? 1 : 0, interfacePath.c_str(), interfaceFileExists ? 1 : 0,
                    interfaceFileLoaded ? 1 : 0, interfaceSettingsMigrated ? 1 : 0, interfaceSettingsSeeded ? 1 : 0, overlayKeybinds.menuToggle, overlayKeybinds.menuToggle);
}

void RefreshSettingsStorage() {
    if (g_activeSettingsPath.empty()) LoadSettings();
}

void SaveSettings() {
    const fs::path path = g_activeSettingsPath.empty() ? CurrentSettingsPath() : g_activeSettingsPath;
    const fs::path interfacePath = InterfaceSettingsPath();

    // Read without the storage lock, which a background write may hold: files are only ever replaced whole.
    json shared;
    if (!g_ownsOverlayRuntime && SettingsFileExists(interfacePath) && ReadSettingsJson(interfacePath, shared)) {
        ApplyInterfaceSettings(shared);
        ClampSettings();
    }

    if (g_ownsOverlayRuntime) Writer().Queue(interfacePath, BuildInterfaceSettingsRoot());
    json root = json::object();
    if (SettingsFileExists(path)) ReadSettingsJson(path, root);
    Writer().Queue(path, BuildSettingsRoot(std::move(root)));
    DebugLog::Print(L"settings save queued: productPath=%ls menuToggle=%d (0x%02X)", path.c_str(), overlayKeybinds.menuToggle, overlayKeybinds.menuToggle);
}
