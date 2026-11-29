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
#pragma once

#include "core/plugins/pluginapi.h"
#include <engine2/inetworkserverservice.h>
#include <engine2/isource2server.h>
#include <engine2/ivengineserver2.h>
#include <engine2/networkgameserverbase.h>
#include <ISmmPluginExt.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
// WinSock2.h first: Windows.h otherwise pulls in the older winsock.h, and a
// translation unit that includes this header and then core/mysql.h (which
// needs WinSock2.h) gets every socket type and function defined twice.
#include <WinSock2.h>
#include <Windows.h>
using LibHandle = HMODULE;
#else
#include <dlfcn.h>
using LibHandle = void*;
#endif

class ISource2ModPlugin;
class ISource2ModListener;

namespace sourcepawn
{
    class ScriptPlugin;
}

struct Source2ModPlugin
{
    int id;
    std::string path;
    LibHandle lib;
    ISource2ModPlugin* api;
    // What its Load() got: the API that knows it is this plugin's.
    std::unique_ptr<PluginApi> coreApi;
    // What the plugin was built against (SOURCE2MOD_PLAPI_VERSION then): the
    // engine callbacks came with 2, so a listener from an older plugin is
    // not asked for them.
    int apiVersion;
    // Source2Mod interfaces the plugin asked Source2ModFactory for while it
    // loaded, revision and all -- what "s2m info" shows.
    std::vector<std::string> ifaces;
    std::vector<ISource2ModListener*> listeners;
    // A SourcePawn plugin: no library (lib is null), the core's own object is
    // `api`. Shared so its destruction can wait for the next frame like a
    // library's close.
    std::shared_ptr<sourcepawn::ScriptPlugin> script;
};

class PluginManager
{
public:
    bool IsPluginLoaded(const std::string& strFullPath);

    bool LoadPlugin(const char* pszPath, char* pszError, size_t uMaxlen);

    // Public because the deferred reload in pluginmanager.cpp runs from a
    // next-frame task rather than from inside the manager.
    bool LoadPluginFromPath(const char* pszFullPath, char* error, size_t maxlen, bool bHotReload);
    bool LoadScriptFromPath(const char* pszFullPath, char* pszError, size_t uMaxlen, bool bHotReload);

    bool UnloadPlugin(int iId);
    bool ReloadPlugin(int iId);

    bool LoadMissing();

    bool LoadAll();
    void UnloadAll();
    /// Inside UnloadAll(): the server is shutting down.
    bool IsUnloadingAll() const { return m_bUnloadingAll; }

    void StartFileWatcher();
    void StopFileWatcher();

    void SetAllLoaded();
    void FireMetamodLoaded();

    void AddListener(ISource2ModPlugin* pPlugin, ISource2ModListener* pListener);
public:
    // Metamod's own plugin events, not Source2Mod's. Named apart because they
    // carry a Metamod plugin id, which is a different numbering from the one
    // OnPluginLoad/OnPluginUnload report for .smx plugins.
    void FireMetamodPluginLoaded(SourceMM::PluginId iId);
    void FireMetamodPluginUnloaded(SourceMM::PluginId iId);
    void OnLevelInit(char const* pszMapName, char const* pszMapEntities, char const* pszOldLevel, char const* pszLandmarkName, bool bLoadGame, bool bBackground);
    void OnLevelShutdown();

    // Engine callbacks (plugin API 2), fanned out from virtualhooks.
    // False: a plugin refused the connection (and wrote rejectReason).
    void OnClientAuthorized(CPlayerSlot slot, uint64 uSteamId);
    void OnClientAuthorizeFailed(CPlayerSlot slot, uint64 uSteamId);
    void OnPermissionsChanged(uint64 uSteamId);

    /// Deferred unload / reload. A plugin cannot take its own KHook hooks
    /// down from inside a dispatch of the hooked function (the capsule's
    /// shared lock is held for the whole pre -> original -> post run and
    /// RemoveHook wants it exclusively), and GameFrame is the function most
    /// plugins hook. So nothing here unloads from a game callback: the
    /// request is queued and "s2m _pending" is pushed into the server
    /// command buffer, which the engine runs between frames, outside every
    /// hooked function. RequestUnload is false when no plugin has that id.
    bool RequestUnload(int iId);
    void RequestReload(const std::string& strFullPath);

    /// Runs the queued requests; only from the "s2m _pending" command.
    void RunPending();

    /// The plugin's GetName(), or a placeholder for an id that is not loaded.
    const char* NameOf(int iId) const;

    /// Whose code an address is: the plugin whose library it lies in, or 0
    /// (the core, or no plugin) -- how every source2mod call that takes a handler
    /// finds its owner (Source2ModCallback::Origin()).
public:
    std::vector<std::unique_ptr<Source2ModPlugin>> m_plugins;
    int m_nextId = 1;
public:
    bool ReloadPluginByPath(const std::string& strFullPath);
    bool HotReloadAllowed(const std::string& strFullPath) const;
private:

    std::thread m_watcherThread;
    std::atomic<bool> m_stopWatcher{false};

    // Set once LoadAll() has run; every plugin loaded after that point is a
    // late load and is told so through ISource2ModPlugin::Load's `late`.
    bool m_bStartupLoadDone = false;

    // Set once Metamod's AllPluginsLoaded has been passed on: a plugin loaded
    // after it still hears OnAllMetamodPluginsLoaded, from AddPlugin().
    bool m_bMetamodAllLoaded = false;

    size_t m_listGeneration = 0;        // bumped on every add / remove

    // Either kind once it is open: lists it, runs its Load(), tells the others.
    bool AddPlugin(const char* pszFullPath, LibHandle lib, ISource2ModPlugin* pPlugin,
                   std::shared_ptr<sourcepawn::ScriptPlugin> script, char* error, size_t maxlen, bool bHotReload);

    std::vector<int> m_unloadRequests;
    std::vector<std::string> m_reloadRequests;
    bool m_bPendingQueued = false;
    bool m_bUnloadingAll = false;

    void QueuePending();
};

extern PluginManager pluginManager;