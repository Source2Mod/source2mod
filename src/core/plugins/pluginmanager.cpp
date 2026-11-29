/**
* vim: set ts=4 sw=4 tw=99 noet:
 * =============================================================================
 * Source2Mod
 * Copyright (C) 2025-2026 Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl.
 * All rights reserved.
 * =============================================================================
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License, version 3.0, as published by the
 * Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <http://www.gnu.org/licenses/>.
 *
 * As a special exception, Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
 * gives you permission to link the code of this program
 * (as well as its derivative works) to "Counter-Strike 2," "Source 2,"
 * "Steam," and any Game MODs or server software running on software by
 * Valve Corporation. You must obey the GNU General Public License in all
 * respects for all other code used.
 *
 * Additionally, this exception applies to all derivative works unless
 * otherwise stated in LICENSE.txt.
 *
 * Authors:
 *   - Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
 *
 * Project: Source2Mod
 */
#include "core/plugins/pluginmanager.h"
#include "core/appsystem/appsystem.h"
#include "core/game/gamesystems.h"

#include "core/game/clients.h"
#include "core/game/commands.h"
#include "core/data/configs.h"
#include "core/game/convars.h"
#include "core/data/cookies.h"
#include "core/runtime/crashhandler.h"
#include "core/hooks/hooks.h"
#include "core/hooks/pluginkhook.h"
#include "core/net/http.h"
#include "core/net/websockets.h"
#include "core/ui/menus.h"
#include "core/game/translations.h"
#include "core/game/targeting.h"
#include "core/data/mysql.h"
#include "core/game/networkmessages.h"
#include "core/game/permissions.h"
#include "core/plugin.h"
#include "core/runtime/scheduler.h"
#include "core/data/coreconfig.h"
#include "core/runtime/shared.h"
#include "core/ui/customhud.h"
#include "core/game/entities.h"
#include "core/game/events.h"
#include "core/plugins/pluginapi.h"
#include "core/game/scripts.h"
#include "core/runtime/slowguard.h"
#include "core/game/sounds.h"
#include "core/game/transmit.h"
#include "core/game/functions.h"
#include "sourcepawn/scriptplugin.h"
#include "utils/log.h"
#include "utils/paths.h"

#include <source2mod/ISource2ModApi.h>
#include <source2mod/ISource2ModPlugin.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <vector>

// The file watch: inotify here, ReadDirectoryChangesW (Windows.h, via
// pluginmanager.h) on Windows. networkmessages.h above is not platform
// specific, every unload path below calls into it.
#ifndef _WIN32
#include <sys/inotify.h>
#include <sys/select.h>
#include <unistd.h>
#endif

#include "core/hooks/hookid.h"
#include "utils/format.h"

PluginManager pluginManager;

// The base of the module an address lies in, or nullptr.
static LibHandle OpenLib(const char* pszPath, std::string& strOutError)
{
#ifdef _WIN32
    auto lib = LoadLibraryA(pszPath);
    if (!lib)
    {
        strOutError = "LoadLibrary failed";
    }
    return lib;
#else
    dlerror();

    void* lib = dlopen(pszPath, RTLD_NOW);
    if (!lib)
    {
        const char* err = dlerror();
        strOutError = err ? err : "unknown dlopen error";
    }

    return lib;
#endif
}

static void CloseLib(LibHandle pLib)
{
#ifdef _WIN32
    // Loaded from a private copy (ShadowCopy): it goes with the library.
    char path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameA(pLib, path, sizeof(path));
    FreeLibrary(pLib);

    if (length > 0 && length < sizeof(path))
    {
        std::error_code ec;
        const std::filesystem::path file(path);
        if (std::filesystem::equivalent(file.parent_path(), paths::GetPluginCacheDirectory(), ec))
            std::filesystem::remove(file, ec);
    }
#else
    dlclose(pLib);
#endif
}

// A native plugin is loaded from a private copy of its file, never from the
// file in plugins/ itself. Copying a new build over a loaded library (cp keeps
// the inode) changed the code of the plugin still running until its hot reload
// came round: a hook called in between ran the new build's bytes at the old
// addresses and crashed. On Windows the copy is also what lets plugins/ be
// written to while the plugin is loaded. Linux unlinks the copy right after
// dlopen (the mapping stays); Windows deletes it when the library is freed.
static std::string ShadowCopy(const char* pszFullPath, std::string& strOutError)
{
    namespace fs = std::filesystem;
    std::error_code ec;

    const fs::path dir = paths::GetPluginCacheDirectory();

    // Whatever an earlier run left behind (a crash before FreeLibrary); a copy
    // another server still has loaded cannot be deleted and stays.
    static const bool s_cleaned = [&dir] {
        std::error_code e;
        for (const auto& entry : fs::directory_iterator(dir, e))
            fs::remove(entry.path(), e);
        return true;
    }();
    (void)s_cleaned;

    fs::create_directories(dir, ec);

#ifdef _WIN32
    const unsigned long pid = GetCurrentProcessId();
#else
    const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
    static unsigned s_counter = 0;

    const fs::path source(pszFullPath);
    const fs::path copy = dir / (source.stem().string() + "." + std::to_string(pid) + "." + std::to_string(++s_counter) + source.extension().string());

    if (!fs::copy_file(source, copy, fs::copy_options::overwrite_existing, ec))
    {
        strOutError = ec.message();
        return {};
    }

    return copy.string();
}

static void* GetSymbol(LibHandle pLib, const char* pszName)
{
#ifdef _WIN32
    return (void*)GetProcAddress(pLib, pszName);
#else
    return dlsym(pLib, pszName);
#endif
}

// The .smx files in a plugins directory, in alphabetical order ignoring case:
// "anti_dlc" < "AntiCheat" < "Core" < "customhud_manager". The directory's own
// order (readdir: a hash of the name on ext4) is no order at all, and plain
// std::string ordering would put every capitalised name before the lowercase
// ones. Names equal but for case fall back to that so the order stays fixed.
static std::vector<std::filesystem::path> ListPluginFiles(const std::filesystem::path& dir)
{
    namespace fs = std::filesystem;
    std::vector<fs::path> files;

    for (const auto& entry : fs::directory_iterator(dir))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".smx")
            continue;

        files.push_back(entry.path());
    }

    std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
        const std::string x = a.filename().string(), y = b.filename().string();
        const bool less = std::lexicographical_compare(x.begin(), x.end(), y.begin(), y.end(), [](unsigned char uC1, unsigned char uC2) {
            return std::tolower(uC1) < std::tolower(uC2);
        });
        const bool greater = std::lexicographical_compare(y.begin(), y.end(), x.begin(), x.end(), [](unsigned char uC1, unsigned char uC2) {
            return std::tolower(uC1) < std::tolower(uC2);
        });
        return less || (!greater && x < y);
    });

    return files;
}

// The plugin "s2m load <name>" means: the file named exactly that (with or
// without ".smx"), else the one file whose name contains it. Several partial
// matches are ambiguous rather than whichever the directory lists first --
// "s2mt_cpp" must not load s2mt_cpp_scriptapi.smx.
static std::string FindPluginBinary(std::string strName, std::string& strAmbiguous)
{
    namespace fs = std::filesystem;

    strAmbiguous.clear();

    auto dir = paths::GetPluginsDirectory();

    if (!fs::exists(dir) || !fs::is_directory(dir))
        return "";

    if (strName.size() > 4 && strName.compare(strName.size() - 4, 4, ".smx") == 0)
        strName.resize(strName.size() - 4);

    std::vector<fs::path> partial;

    for (const auto& entry : fs::directory_iterator(dir))
    {
        if (!entry.is_regular_file())
            continue;

        auto path = entry.path();

        if (path.extension() != ".smx")
            continue;

        const std::string stem = path.stem().string();
        if (stem == strName)
            return path.string();

        if (stem.find(strName) != std::string::npos)
            partial.push_back(path);
    }

    if (partial.size() == 1)
        return partial.front().string();

    for (const auto& path : partial)
        strAmbiguous += (strAmbiguous.empty() ? "" : ", ") + path.filename().string();

    return "";
}

#define FAIL(msg) \
    do { \
        if (error && maxlen) utils::Format(error, maxlen, "%s", msg); \
        if (lib) CloseLib(lib); \
        return false; \
    } while(0)

#define FAILF(fmt, ...) \
    do { \
        if (error && maxlen) utils::Format(error, maxlen, fmt, __VA_ARGS__); \
        if (lib) CloseLib(lib); \
        return false; \
    } while(0)

bool PluginManager::IsPluginLoaded(const std::string& strFullPath)
{
    auto normalized = std::filesystem::weakly_canonical(strFullPath).string();

    for (auto& p : m_plugins)
    {
        auto existing = std::filesystem::weakly_canonical(p->path).string();

        if (existing == normalized)
            return true;
    }

    return false;
}

bool PluginManager::LoadPluginFromPath(const char* pszFullPath, char* error, size_t maxlen, bool bHotReload)
{
    // One extension for both kinds: a SourcePawn binary starts with the SMX
    // magic, anything else is a native plugin and goes to the loader.
    if (sourcepawn::IsScriptFile(pszFullPath))
        return LoadScriptFromPath(pszFullPath, error, maxlen, bHotReload);

    std::string dlErr;
    std::string copyErr;
    const std::string loadPath = ShadowCopy(pszFullPath, copyErr);
    if (loadPath.empty())
        FP_WARN("No private copy of {} ({}); loading it in place, so it must not be overwritten while loaded", pszFullPath, copyErr);

    auto lib = OpenLib(loadPath.empty() ? pszFullPath : loadPath.c_str(), dlErr);

    if (!loadPath.empty())
    {
#ifdef _WIN32
        if (!lib)
#endif
        {
            std::error_code ec;
            std::filesystem::remove(loadPath, ec);
        }
    }

    if (!lib)
    {
        if (error && maxlen)
            utils::Format(error, maxlen, "%s", dlErr.c_str());

        FP_ERROR("Failed to load {}: {}", pszFullPath, dlErr);
        return false;
    }

    auto fn = (CreateInterfaceFn)GetSymbol(lib, "CreateInterface");
    if (!fn)
    {
        FP_ERROR("Failed to load {}: no CreateInterface export", pszFullPath);
        FAILF("CreateInterface not found in %s", pszFullPath);
    }

    int ret = 0;
    auto plugin = (ISource2ModPlugin*)fn(SOURCE2MOD_PLAPI_NAME, &ret);

    if (!plugin || ret != SOURCE2MOD_IFACE_OK)
    {
        FP_ERROR("Failed to load {}: it does not expose " SOURCE2MOD_PLAPI_NAME, pszFullPath);
        FAIL("Invalid plugin interface");
    }

    return AddPlugin(pszFullPath, lib, plugin, nullptr, error, maxlen, bHotReload);
}

bool PluginManager::LoadScriptFromPath(const char* pszFullPath, char* pszError, size_t uMaxlen, bool bHotReload)
{
    std::string err;
    auto script = sourcepawn::Open(pszFullPath, err);
    if (!script)
    {
        FP_ERROR("Failed to load {}: {}", pszFullPath, err);
        if (pszError && uMaxlen)
            utils::Format(pszError, uMaxlen, "%s", err.c_str());
        return false;
    }

    ISource2ModPlugin* plugin = script.get();
    return AddPlugin(pszFullPath, nullptr, plugin, std::move(script), pszError, uMaxlen, bHotReload);
}

bool PluginManager::AddPlugin(const char* pszFullPath, LibHandle lib, ISource2ModPlugin* pPlugin,
                              std::shared_ptr<sourcepawn::ScriptPlugin> script, char* error, size_t maxlen, bool bHotReload)
{

    // Newer would ask this core for things it does not have.
    if (pPlugin->GetApiVersion() > SOURCE2MOD_PLAPI_VERSION)
    {
        FP_ERROR("Failed to load {}: plugin API version {} but this core speaks {}", pszFullPath, pPlugin->GetApiVersion(), SOURCE2MOD_PLAPI_VERSION);
        FAIL("Plugin built against a newer SDK than this core");
    }

    // Older is refused too since API 3: ISource2ModListener's client callbacks
    // were reordered and ISource2ModCommands went to 003, so an older plugin
    // would be called through the wrong vtable slots and handed no commands
    // interface. Its GetApiVersion() is the first slot and safe to ask.
    if (pPlugin->GetApiVersion() < SOURCE2MOD_PLAPI_MIN)
    {
        FP_ERROR("Failed to load {}: plugin API version {} but this core needs {} -- update the plugin or rebuild it against the current SDK",
                 pszFullPath, pPlugin->GetApiVersion(), SOURCE2MOD_PLAPI_MIN);
        FAIL("Plugin built against an older SDK than this core");
    }

    auto pl = std::make_unique<Source2ModPlugin>();
    pl->id = m_nextId++;
    pl->lib = lib;
    pl->api = pPlugin;
    pl->apiVersion = pPlugin->GetApiVersion();
    pl->path = pszFullPath;
    pl->script = std::move(script);

    m_plugins.push_back(std::move(pl));
    ++m_listGeneration;

    auto& stored = m_plugins.back();

    // Anything after the startup pass is late: "s2m load", "refresh" and
    // the file watcher's hot reload all land in a server that is already up.
    const bool late = bHotReload || m_bStartupLoadDone;

    char err[256]{};
    PluginApi::SetLoadingPlugin(stored.get());
    if (stored->script)
        stored->script->SetId(stored->id);
    stored->coreApi = std::make_unique<PluginApi>(stored->id);
    const bool loaded = pPlugin->Load(stored->coreApi.get(), err, sizeof(err), late);
    PluginApi::SetLoadingPlugin(nullptr);

    if (!loaded)
    {
        // The plugin is already in the list -- Load() registers things under
        // its id -- so it has to come out again before the library is closed.
        // Left in, "s2m list" and every listener loop called into a
        // library that was no longer mapped. Whatever Load() managed to
        // register before it gave up goes the same way as on an unload.
        const PluginId failedId = stored->id;
        stored->listeners.clear();

        appsystem::RemoveAllForPlugin(failedId);
        pluginkhook::WaitForRemovals(failedId);

        m_plugins.pop_back();
        ++m_listGeneration;

        // Said out loud: a plugin that refuses to load is otherwise invisible,
        // LoadAll() has nobody to hand the error to.
        FP_ERROR("Plugin {} refused to load: {}", std::filesystem::path(pszFullPath).stem().string(), err[0] ? err : "(no reason given)");

        FAILF("Plugin load failed: %s", err);
    }

    auto newId = m_plugins.back()->id;

    for (auto& p : m_plugins)
    {
        for (auto* l : p->listeners)
            l->OnPluginLoad(newId, m_plugins.back()->api->GetName());
    }

    // A late plugin missed the startup "all loaded" calls, and plugins fetch
    // other plugins' interfaces there (FUNPLAY's g_pCoreApi): without them a
    // reloaded plugin ran with those still null. SourceMod does the same for
    // a late-loaded plugin's OnAllPluginsLoaded. Only this one is told; the
    // others have heard it already. A copy of the list, since a listener may
    // add more. A script plugin does this itself in its Load().
    if (late && lib)
    {
        const auto listeners = m_plugins.back()->listeners;

        for (auto* l : listeners)
            l->OnAllSource2ModPluginsLoaded();

        if (m_bMetamodAllLoaded)
        {
            for (auto* l : listeners)
                l->OnAllMetamodPluginsLoaded();
        }
    }

    if (bHotReload)
        FP_INFO("Hot reloaded plugin {}", std::filesystem::path(pszFullPath).stem().string());
    else
        FP_DEBUG("Loaded plugin {}", std::filesystem::path(pszFullPath).stem().string());
    return true;
}

bool PluginManager::LoadPlugin(const char* pszPath, char* pszError, size_t uMaxlen)
{
    std::string ambiguous;
    std::string fullPath = FindPluginBinary(pszPath, ambiguous);

    if (fullPath.empty())
    {
        if (pszError && uMaxlen)
        {
            if (ambiguous.empty())
                utils::Format(pszError, uMaxlen, "Plugin '%s' not found", pszPath);
            else
                utils::Format(pszError, uMaxlen, "'%s' matches several plugins (%s); give the full name", pszPath, ambiguous.c_str());
        }

        return false;
    }

    auto normalized = std::filesystem::weakly_canonical(fullPath).string();

    for (auto& p : m_plugins)
    {
        auto existing = std::filesystem::weakly_canonical(p->path).string();

        if (existing == normalized)
        {
            if (pszError && uMaxlen)
                utils::Format(pszError, uMaxlen, "Plugin already loaded (same file)");
            return false;
        }
    }

    return LoadPluginFromPath(fullPath.c_str(), pszError, uMaxlen, false);
}

namespace
{
    // A plugin's hooks are KHook objects living in its own library, and its
    // Unload() deletes them, which takes the detours down synchronously; the
    // ones it forgot go in RemoveAllForPlugin (core/hooks/pluginkhook) -- so
    // by the time the library is closed nothing in the engine points into it
    // any more. What can still point into it is the stack: "s2m unload" is
    // typed at a console, which Source2Mod reaches from inside a hook of its
    // own, and the plugin may well have been on that path too. The close
    // therefore waits for the next frame, when everything has unwound, and
    // for the async removals still calling back into the library. A
    // SourcePawn plugin has no library; its runtime is what waits instead.
    void CloseLibNextFrame(PluginId iId, LibHandle pLib, std::shared_ptr<sourcepawn::ScriptPlugin> script, std::string strReloadPath)
    {
        scheduler::schedulerManager.NextFrame(0, [iId, pLib, script = std::move(script), reloadPath = std::move(strReloadPath)]() mutable
        {
            if (pluginkhook::HasPendingRemovals(iId))
            {
                CloseLibNextFrame(iId, pLib, std::move(script), std::move(reloadPath));
                return;
            }

            if (pLib)
                CloseLib(pLib);
            script.reset();

            // A reload has to wait for the same moment: dlopen() on a library
            // that is still mapped hands back the same handle without running
            // its static initialisers again, so loading before this point
            // would "reload" the old code.
            if (!reloadPath.empty())
            {
                char err[256]{};
                pluginManager.LoadPluginFromPath(reloadPath.c_str(), err, sizeof(err), true);
            }
        });
    }

    void CloseLibNextFrame(const Source2ModPlugin& plugin, std::string strReloadPath = {})
    {
        CloseLibNextFrame(plugin.id, plugin.lib, plugin.script, std::move(strReloadPath));
    }
}

bool PluginManager::ReloadPlugin(int iId)
{
    std::string path;

    for (auto it = m_plugins.begin(); it != m_plugins.end(); ++it)
    {
        if ((*it)->id != iId)
            continue;

        path = (*it)->path;

        for (auto& other : m_plugins)
            for (auto* l : other->listeners)
                l->OnPluginUnload(iId, (*it)->api->GetName());

        char err[128]{};
        (*it)->api->Unload(err, sizeof(err));
        (*it)->listeners.clear();
        appsystem::RemoveAllForPlugin(iId);

        CloseLibNextFrame(**it, path);

        m_plugins.erase(it);
        ++m_listGeneration;
        break;
    }

    // The load happens next frame, right after the close; see CloseLibNextFrame().
    return !path.empty();
}

bool PluginManager::ReloadPluginByPath(const std::string& strFullPath)
{
    auto normalized = std::filesystem::weakly_canonical(strFullPath).string();

    for (auto& p : m_plugins)
    {
        if (std::filesystem::weakly_canonical(p->path).string() == normalized)
            return ReloadPlugin(p->id);
    }

    return false;
}

bool PluginManager::UnloadPlugin(PluginId iId)
{
    for (auto it = m_plugins.begin(); it != m_plugins.end(); ++it)
    {
        auto& p = *it;

        if (p->id != iId)
            continue;

        // notify listeners FIRST
        for (auto& other : m_plugins)
        {
            for (auto* l : other->listeners)
                l->OnPluginUnload(iId, p->api->GetName());
        }

        char err[128]{};
        p->api->Unload(err, sizeof(err));

        p->listeners.clear();
        appsystem::RemoveAllForPlugin(iId);

        CloseLibNextFrame(*p);

        m_plugins.erase(it);
        ++m_listGeneration;
        return true;
    }

    return false;
}

bool PluginManager::LoadMissing()
{
    namespace fs = std::filesystem;

    auto dir = paths::GetPluginsDirectory();

    // Nothing to load is not a failure. This used to return false and take the
    // whole source2mod down with it on a fresh install.
    if (!fs::exists(dir) || !fs::is_directory(dir))
        return true;

    char error[256];

    for (const auto& path : ListPluginFiles(dir))
    {
        auto fullPath = path.string();

        if (IsPluginLoaded(fullPath))
            continue;

        // Late loads: each new plugin hears the "all loaded" calls from
        // AddPlugin(); the ones already running heard them at startup.
        LoadPlugin(path.stem().string().c_str(), error, sizeof(error));
    }

    return true;
}

bool PluginManager::LoadAll()
{
    namespace fs = std::filesystem;

    if (!coreconfig::coreConfig.PluginAutoLoadEnabled)
    {
        m_bStartupLoadDone = true;
        return true;
    }

    auto dir = paths::GetPluginsDirectory();

    if (!fs::exists(dir) || !fs::is_directory(dir))
    {
        m_bStartupLoadDone = true;
        SetAllLoaded();
        return true;
    }

    char error[256];
    int failed = 0;

    // Alphabetical, so every server loads the same set in the same order.
    for (const auto& path : ListPluginFiles(dir))
    {
        if (!LoadPlugin(path.stem().string().c_str(), error, sizeof(error)))
            failed++;
    }

    // Each one has said why on its own line; this is the line that gets noticed.
    if (failed)
        FP_WARN("{} plugin(s) did not load, {} running. See the errors above.", failed, m_plugins.size());
    else
        FP_INFO("{} plugin(s) loaded.", m_plugins.size());

    m_bStartupLoadDone = true;
    SetAllLoaded();
    return true;
}

void PluginManager::UnloadAll()
{
    // A plugin answering another's OnPluginUnload (SetFailState on a lost
    // dependency) must not reach the engine now: no unload requests, no
    // "s2m _pending" into a command buffer that is going away.
    m_bUnloadingAll = true;
    m_unloadRequests.clear();
    m_reloadRequests.clear();

    for (auto& p : m_plugins)
    {
        for (auto& other : m_plugins)
        {
            for (auto* l : other->listeners)
                l->OnPluginUnload(p->id, p->api->GetName());
        }

        char err[128]{};
        p->api->Unload(err, sizeof(err));

        p->listeners.clear();
        appsystem::RemoveAllForPlugin(p->id);
    }

    // Only once every plugin's registrations are gone. What one plugin owns can
    // hold code from another: a plugin registering a command on behalf of its
    // caller wraps the caller's handler in a lambda of its own, so destroying
    // that entry needs both libraries mapped. Closing each library right after
    // its own cleanup made the outcome depend on directory order -- whichever
    // came first was already unmapped when the other's entries were destroyed.
    //
    // Shutting down: there is no next frame to wait for, and Source2Mod
    // itself is on its way out of every hook, so close right here.
    for (auto& p : m_plugins)
    {
        pluginkhook::WaitForRemovals(p->id);
        if (p->lib)
            CloseLib(p->lib);
    }

    m_plugins.clear();
    ++m_listGeneration;
}

// ---- hot reload file watch ----------------------------------------------------

namespace
{
    // How long an .smx has to stay untouched before it is reloaded. A copy or
    // a compile writes in several chunks (and a deploy may rename on top), so
    // every event only pushes the file's deadline back; one reload per file.
    constexpr auto kHotReloadSettle = std::chrono::milliseconds(250);

    bool IsSmxName(const std::string& strName)
    {
        return strName.size() > 4 && strName.compare(strName.size() - 4, 4, ".smx") == 0;
    }

    // True once nobody is writing the file any more. On Windows a share mode
    // without FILE_SHARE_WRITE fails while a writer still holds it open; on
    // Linux the open only proves the file is (still) there.
    bool CanOpenForReading(const std::filesystem::path& path)
    {
#ifdef _WIN32
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        CloseHandle(h);
        return true;
#else
        FILE* file = fopen(path.c_str(), "rb");
        if (!file)
            return false;
        fclose(file);
        return true;
#endif
    }

    // Changed .smx files waiting to settle, keyed by file name. Only touched
    // from the watcher thread.
    class HotReloadDebounce
    {
    public:
        void Touch(const std::string& strName)
        {
            m_pending[strName] = std::chrono::steady_clock::now();
        }

        // Hands every file that has settled to `queue` and forgets it. One
        // that is gone is dropped (deleted or renamed away again), one that
        // cannot be opened yet stays and is tried again next round.
        template <typename F>
        void Flush(const std::filesystem::path& dir, F&& queue)
        {
            const auto now = std::chrono::steady_clock::now();
            for (auto it = m_pending.begin(); it != m_pending.end();)
            {
                if (now - it->second < kHotReloadSettle)
                {
                    ++it;
                    continue;
                }

                const auto path = dir / it->first;
                std::error_code ec;
                if (!std::filesystem::exists(path, ec))
                {
                    it = m_pending.erase(it);
                    continue;
                }

                if (!CanOpenForReading(path))
                {
                    ++it;
                    continue;
                }

                queue(it->first, path);
                it = m_pending.erase(it);
            }
        }

    private:
        std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_pending;
    };
}

// The watcher's change goes through when hot reload is on for the plugin's
// type (core.json SourcePawnHotReloadEnabled / NativeHotReloadEnabled).
bool PluginManager::HotReloadAllowed(const std::string& strFullPath) const
{
    const auto normalized = std::filesystem::weakly_canonical(strFullPath).string();
    for (const auto& p : m_plugins)
    {
        if (std::filesystem::weakly_canonical(p->path).string() != normalized)
            continue;
        const bool allowed = p->script ? coreconfig::coreConfig.SourcePawnHotReloadEnabled : coreconfig::coreConfig.NativeHotReloadEnabled;
        if (!allowed)
            FP_INFO("{} changed; hot reload of {} plugins is off in core.json", p->path, p->script ? "SourcePawn" : "native");
        return allowed;
    }
    return false;
}

void PluginManager::StartFileWatcher()
{
    if (!coreconfig::coreConfig.SourcePawnHotReloadEnabled && !coreconfig::coreConfig.NativeHotReloadEnabled)
        return;

    m_stopWatcher = false;
    auto dir = paths::GetPluginsDirectory();

    m_watcherThread = std::thread([this, dir]()
    {
        const std::filesystem::path dirPath(dir);
        HotReloadDebounce debounce;

        auto queueReload = [this](const std::string& strName, const std::filesystem::path& path)
        {
            std::string fullPath = path.string();
            FP_INFO("Detected change in {}, queuing hot reload...", strName);
            // Owner 0: Source2Mod's own, so the reload it is
            // about to do does not throw the task away.
            // Off the watcher thread first, then to the command
            // buffer: the reload must not run inside GameFrame.
            scheduler::schedulerManager.NextFrame(0, [this, fullPath]()
            {
                if (HotReloadAllowed(fullPath))
                    RequestReload(fullPath);
            });
        };

#ifdef _WIN32
        // Overlapped, so the wait below can time out and see m_stopWatcher.
        HANDLE dirHandle = CreateFileW(dirPath.c_str(), FILE_LIST_DIRECTORY,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                       OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (dirHandle == INVALID_HANDLE_VALUE)
        {
            FP_ERROR("Opening {} for change notifications failed ({}), hot reload unavailable", dir, GetLastError());
            return;
        }

        OVERLAPPED overlapped{};
        overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

        // LAST_WRITE: overwritten in place (copy, compiler output).
        // FILE_NAME: created, or renamed into the folder (move, rsync).
        constexpr DWORD filter = FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME;
        alignas(DWORD) char buf[16384];
        bool armed = false;

        while (!m_stopWatcher)
        {
            if (!armed)
            {
                ResetEvent(overlapped.hEvent);
                if (!ReadDirectoryChangesW(dirHandle, buf, sizeof(buf), FALSE, filter, nullptr, &overlapped, nullptr))
                {
                    FP_ERROR("ReadDirectoryChangesW failed ({}), hot reload stopped", GetLastError());
                    break;
                }
                armed = true;
            }

            if (WaitForSingleObject(overlapped.hEvent, 100) == WAIT_OBJECT_0)
            {
                armed = false;

                DWORD len = 0;
                // 0 bytes: the buffer overflowed and the batch is lost; the
                // next write to the file brings it back.
                if (GetOverlappedResult(dirHandle, &overlapped, &len, FALSE) && len > 0)
                {
                    for (DWORD i = 0;;)
                    {
                        auto* info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buf + i);

                        if (info->Action == FILE_ACTION_ADDED || info->Action == FILE_ACTION_MODIFIED ||
                            info->Action == FILE_ACTION_RENAMED_NEW_NAME)
                        {
                            std::wstring wname(info->FileName, info->FileNameLength / sizeof(WCHAR));
                            std::string name = std::filesystem::path(wname).string();
                            if (IsSmxName(name))
                                debounce.Touch(name);
                        }

                        if (!info->NextEntryOffset)
                            break;
                        i += info->NextEntryOffset;
                    }
                }
            }

            debounce.Flush(dirPath, queueReload);
        }

        if (armed)
        {
            CancelIoEx(dirHandle, &overlapped);
            DWORD len = 0;
            GetOverlappedResult(dirHandle, &overlapped, &len, TRUE);
        }

        CloseHandle(overlapped.hEvent);
        CloseHandle(dirHandle);
#else
        int fd = inotify_init1(IN_NONBLOCK);
        if (fd < 0)
        {
            FP_ERROR("inotify_init1 failed, hot reload unavailable");
            return;
        }

        // CLOSE_WRITE: overwritten in place (cp, compiler output).
        // MOVED_TO: renamed into the folder (mv, rsync's temp file).
        inotify_add_watch(fd, dir.c_str(), IN_CLOSE_WRITE | IN_MOVED_TO);

        alignas(struct inotify_event) char buf[4096];

        while (!m_stopWatcher)
        {
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(fd, &fds);

            timeval tv{0, 100000};
            if (select(fd + 1, &fds, nullptr, nullptr, &tv) > 0)
            {
                int len = read(fd, buf, sizeof(buf));

                for (int i = 0; i < len;)
                {
                    auto* ev = reinterpret_cast<struct inotify_event*>(buf + i);

                    if (ev->len > 0 && (ev->mask & (IN_CLOSE_WRITE | IN_MOVED_TO)))
                    {
                        std::string name = ev->name;
                        if (IsSmxName(name))
                            debounce.Touch(name);
                    }

                    i += static_cast<int>(sizeof(struct inotify_event)) + ev->len;
                }
            }

            debounce.Flush(dirPath, queueReload);
        }

        close(fd);
#endif
    });
}

void PluginManager::StopFileWatcher()
{
    m_stopWatcher = true;
    if (m_watcherThread.joinable())
        m_watcherThread.join();
}

void PluginManager::SetAllLoaded()
{
    for (auto& p : m_plugins)
    {
        for (auto* l : p->listeners)
            l->OnAllSource2ModPluginsLoaded();
    }
}

void PluginManager::FireMetamodLoaded()
{
    m_bMetamodAllLoaded = true;

    for (auto& p : m_plugins)
    {
        for (auto* l : p->listeners)
            l->OnAllMetamodPluginsLoaded();
    }
}

void PluginManager::AddListener(ISource2ModPlugin* pPlugin, ISource2ModListener* pListener)
{
    for (auto& p : m_plugins)
    {
        if (p->api == pPlugin)
        {
            p->listeners.push_back(pListener);
            return;
        }
    }
}

void PluginManager::FireMetamodPluginLoaded(SourceMM::PluginId iId)
{
    for (auto& p : pluginManager.m_plugins)
    {
        for (auto* l : p->listeners)
            l->OnMetamodPluginLoad(iId);
    }
}

void PluginManager::FireMetamodPluginUnloaded(SourceMM::PluginId iId)
{
    for (auto& p : pluginManager.m_plugins)
    {
        for (auto* l : p->listeners)
            l->OnMetamodPluginUnload(iId);
    }
}

void PluginManager::OnLevelInit(char const* pszMapName, char const* pszMapEntities, char const* pszOldLevel,
                                char const* pszLandmarkName, bool bLoadGame, bool bBackground)
{
    for (auto& p : pluginManager.m_plugins)
    {
        for (auto* l : p->listeners)
            l->OnLevelInit(pszMapName, pszMapEntities, pszOldLevel, pszLandmarkName, bLoadGame, bBackground);
    }
}

void PluginManager::OnLevelShutdown()
{
    for (auto& p : pluginManager.m_plugins)
    {
        for (auto* l : p->listeners)
            l->OnLevelShutdown();
    }
}

// ---- deferred unload / reload -------------------------------------------------

void PluginManager::QueuePending()
{
    if (m_bPendingQueued || m_bUnloadingAll)
        return;

    m_bPendingQueued = true;
    g_pEngineServer->ServerCommand("s2m _pending\n");
}

bool PluginManager::RequestUnload(int iId)
{
    if (m_bUnloadingAll)
        return true;

    const bool known = std::any_of(m_plugins.begin(), m_plugins.end(), [iId](const auto& p) { return p->id == iId; });
    if (known)
    {
        m_unloadRequests.push_back(iId);
        QueuePending();
    }
    return known;
}

void PluginManager::RequestReload(const std::string& strFullPath)
{
    if (m_bUnloadingAll)
        return;

    m_reloadRequests.push_back(strFullPath);
    QueuePending();
}

void PluginManager::RunPending()
{
    m_bPendingQueued = false;

    // Taken out first: an unload may unload something else in turn.
    const std::vector<int> unloads = std::move(m_unloadRequests);
    m_unloadRequests.clear();
    const std::vector<std::string> reloads = std::move(m_reloadRequests);
    m_reloadRequests.clear();

    for (const int id : unloads)
        UnloadPlugin(id);

    for (const auto& path : reloads)
        ReloadPluginByPath(path);
}

// ---- engine callbacks (plugin API 2) ----------------------------------------

#define PLUGINS_FANOUT(minVersion, call) \
    for (auto& p : pluginManager.m_plugins) \
    { \
        if (p->apiVersion < (minVersion)) \
            continue; \
        for (auto* l : p->listeners) \
        { \
            ::slow::Guard slowGuard("listener callback", #call, p->id); \
            l->call; \
        } \
    }

const char* PluginManager::NameOf(int iId) const
{
    for (const auto& p : m_plugins)
    {
        if (p->id == iId && p->api)
            return p->api->GetName();
    }

    return "an unloaded plugin";
}

void PluginManager::OnClientAuthorized(CPlayerSlot slot, uint64 uSteamId)
{
    PLUGINS_FANOUT(3, OnClientAuthorized(slot, uSteamId))
}

void PluginManager::OnClientAuthorizeFailed(CPlayerSlot slot, uint64 uSteamId)
{
    PLUGINS_FANOUT(3, OnClientAuthorizeFailed(slot, uSteamId))
}

void PluginManager::OnPermissionsChanged(uint64 uSteamId)
{
    PLUGINS_FANOUT(3, OnPermissionsChanged(uSteamId))
}

#undef PLUGINS_FANOUT
