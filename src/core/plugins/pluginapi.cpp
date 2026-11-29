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
#include "core/game/translations.h"
#include "core/data/files.h"
#include "core/runtime/utils.h"
#include "core/game/clients.h"
#include "core/game/targeting.h"
#include "core/game/functions.h"
#include "core/plugins/pluginapi.h"
#include "core/data/coreconfig.h"
#include "core/plugins/pluginifaces.h"
#include "core/game/voice.h"

#include "core/game/addresses.h"
#include "core/game/commands.h"
#include "core/data/configs.h"
#include "core/game/convars.h"
#include "core/data/cookies.h"
#include "core/runtime/crashhandler.h"
#include "core/hooks/hookid.h"
#include "core/hooks/pluginkhook.h"
#include "core/data/paths.h"
#include "core/runtime/scheduler.h"
#include "core/ui/customhud.h"
#include "core/game/entities.h"
#include "core/game/events.h"
#include "core/plugins/features.h"
#include "core/data/gameconfig.h"
#include "core/hooks/hooks.h"
#include "core/game/gamesystems.h"
#include "core/game/geoip.h"
#include "core/net/http.h"
#include "core/net/websockets.h"
#include "core/data/json.h"
#include "core/game/maps.h"
#include "core/ui/menus.h"
#include "core/game/module.h"
#include "core/data/mysql.h"
#include "core/game/networkmessages.h"
#include "core/game/permissions.h"
#include "core/plugin.h"
#include "core/plugins/pluginmanager.h"
#include "core/game/raytrace.h"
#include "core/game/scripts.h"
#include "core/game/sounds.h"
#include "core/game/transmit.h"
#include "core/game/spawngroups.h"
#include "core/game/snapshots.h"
#include "compat/compat.h"
#include "sourcepawn/natives.h"
#include "utils/log.h"
#include "utils/format.h"

#include <source2mod/ISource2ModCommands.h>
#include <source2mod/ISource2ModConVars.h>
#include <source2mod/ISource2ModCustomHud.h>
#include <source2mod/ISource2ModEntities.h>
#include <source2mod/ISource2ModEvents.h>
#include <source2mod/ISource2ModGameConfig.h>
#include <source2mod/ISource2ModGameSystems.h>
#include <source2mod/ISource2ModHTTP.h>
#include <source2mod/ISource2ModMenus.h>
#include <source2mod/ISource2ModSQL.h>
#include <source2mod/ISource2ModNatives.h>
#include <source2mod/ISource2ModNetworkMessages.h>
#include <source2mod/ISource2ModPlugin.h>
#include <source2mod/ISource2ModScheduler.h>
#include <source2mod/ISource2ModSounds.h>
#include <source2mod/ISource2ModTrace.h>
#include <source2mod/ISource2ModTransmit.h>
#include <source2mod/ISource2ModSchemaMethods.h>

#include <cstring>
#include <stdarg.h>

PluginApi pluginApi;

// The same globals a plugin gets from SOURCE2MOD_EXPOSE, so the SDK code linked
// into the core (the schema helpers, ADDR_*, ...) reads them exactly as it
// does inside a plugin. Filled by FillSource2ModGlobals().
SOURCE2MOD_DEFINE_GLOBALVARS()

void FillSource2ModGlobals()
{
    g_pSource2ModAPI = &pluginApi;
    SOURCE2MOD_FILLVARS(&pluginApi)
}

void PluginApi::Log(const char* pszMsg, ...)
{
    const PluginId owner = m_owner;
    const char* name = "Source2Mod";
    for (const auto& p : pluginManager.m_plugins)
    {
        if (p && p->id == owner)
            name = p->api->GetName();
    }

    va_list ap;
    char buffer[2048];

    va_start(ap, pszMsg);
    FormatArgs(buffer, sizeof(buffer), pszMsg, ap);
    va_end(ap);

    ConPrintf("[%s] %s", name, buffer);
}

void PluginApi::SetFailState(const char* pszReason)
{
    Log("Failed: %s\n", pszReason ? pszReason : "");

    // RequestUnload ignores it while the server shuts down
    if (m_owner)
        pluginManager.RequestUnload(m_owner);
}

void PluginApi::ConPrint(const char* pszMsg)
{
    g_SMAPI->ConPrint(pszMsg);
}

void PluginApi::ConPrintf(const char* pszFmt, ...)
{
    va_list ap;
    char buffer[2048];

    va_start(ap, pszFmt);
    FormatArgs(buffer, sizeof(buffer), pszFmt, ap);
    va_end(ap);

    g_SMAPI->ConPrint(buffer);
}

void PluginApi::AddListener(ISource2ModListener* pListener)
{
    const PluginId owner = m_owner;
    for (const auto& p : pluginManager.m_plugins)
    {
        if (p && p->id == owner)
            pluginManager.AddListener(p->api, pListener);
    }
}

void* PluginApi::QueryInterface(CreateInterfaceFn pfnFn, const char* pszIface, int iMin)
{
    char buffer[256]; /* assume no interface will go beyond this */
    size_t len = strlen(pszIface);
    int ret; /* just in case something doesn't handle NULL properly */

    if (len > sizeof(buffer) - 4)
    {
        return NULL;
    }

    strcpy(buffer, pszIface);

    if (iMin != -1)
    {
        char* ptr = &buffer[len - 1];
        int digits = 0;
        while (isdigit(*ptr) && digits <= 3)
        {
            *ptr = '\0';
            digits++;
            ptr--;
        }
        if (digits != 3)
        {
            /* for now, assume this is an error */
            strcpy(buffer, pszIface);
        }
        else
        {
            char num[4];
            iMin = (iMin == 0) ? 1 : iMin;
            utils::Format(num, sizeof(num), "%03d", iMin);
            strcat(buffer, num);
        }
    }

    return InterfaceSearch(pfnFn, buffer, IFACE_MAXNUM, &ret);
}

void* PluginApi::InterfaceSearch(CreateInterfaceFn pfnFn, const char* pszIface, int iMax, int* pRet)
{
    char _if[256]; /* assume no interface goes beyond this */
    size_t len = strlen(pszIface);
    int num = 0;
    void* pf = NULL;

    if (iMax > 999)
    {
        iMax = 999;
    }

    if (len + 4 > sizeof(_if))
    {
        if (pRet)
        {
            *pRet = META_IFACE_FAILED;
        }
        return NULL;
    }

    strcpy(_if, pszIface);

    do
    {
        if ((pf = (pfnFn)(_if, pRet)) != NULL)
        {
            break;
        }
        if (num > iMax)
        {
            break;
        }
    }
    while ((num = FormatIface(_if, len + 1)));

    return pf;
}

int PluginApi::FormatIface(char pszIface[], size_t uMaxlength)
{
    size_t length = strlen(pszIface);
    size_t i;
    int num = 0;

    for (i = length - 1; i + 1 > 0; i--)
    {
        if (!isdigit(pszIface[i]))
        {
            if (i != length - 1)
            {
                num = 1;
            }
            break;
        }
    }

    if ((num && (uMaxlength <= length)) || (!num && (uMaxlength <= length + 3)))
    {
        return -1;
    }

    if (i != length - 1)
    {
        num = atoi(&(pszIface[++i]));
    }

    num++;

    utils::Format(&(pszIface[i]), 4, "%03d", num);

    return num;
}

CreateInterfaceFn PluginApi::GetEngineFactory(bool bSyn/* =true */)
{
    return g_SMAPI->GetEngineFactory(bSyn);
}

CreateInterfaceFn PluginApi::GetPhysicsFactory(bool bSyn/* =true */)
{
    return g_SMAPI->GetPhysicsFactory(bSyn);
}

CreateInterfaceFn PluginApi::GetFileSystemFactory(bool bSyn/* =true */)
{
    return g_SMAPI->GetFileSystemFactory(bSyn);
}

CreateInterfaceFn PluginApi::GetServerFactory(bool bSyn/* =true */)
{
    return g_SMAPI->GetServerFactory(bSyn);
}

static Source2ModPlugin* s_pLoadingPlugin = nullptr;

void PluginApi::SetLoadingPlugin(Source2ModPlugin* pPlugin)
{
    s_pLoadingPlugin = pPlugin;
}

// Every Source2Mod interface the core serves at its current revision, with the
// accessor ISource2ModAPI has for it and the object behind it. One list for
// the factory's table and the accessors, so the two cannot drift apart.
#define SOURCE2MOD_CURRENT_INTERFACES(X)                                                                  \
    X(Clients,         ISource2ModClients,         SOURCE2MOD_CLIENTS_INTERFACE,         &clients::clientsManager)                 \
    X(Commands,        ISource2ModCommands,        SOURCE2MOD_COMMANDS_INTERFACE,        &commands::commandsManager)               \
    X(Configs,         ISource2ModConfigs,         SOURCE2MOD_CONFIGS_INTERFACE,         &configs::configsManager)                 \
    X(ConVars,         ISource2ModConVars,         SOURCE2MOD_CONVARS_INTERFACE,         &convars::convarsManager)                 \
    X(Cookies,         ISource2ModCookies,         SOURCE2MOD_COOKIES_INTERFACE,         &cookies::cookiesManager)                 \
    X(Crash,           ISource2ModCrash,           SOURCE2MOD_CRASH_INTERFACE,           &crashhandler::crashListeners)            \
    X(CustomHud,       ISource2ModCustomHud,       SOURCE2MOD_CUSTOMHUD_INTERFACE,       &customhud::customHudManager)             \
    X(Entities,        ISource2ModEntities,        SOURCE2MOD_ENTITIES_INTERFACE,        &entities::entitiesManager)               \
    X(Events,          ISource2ModEvents,          SOURCE2MOD_EVENTS_INTERFACE,          &events::eventManager)                    \
    X(Features,        ISource2ModFeatures,        SOURCE2MOD_FEATURES_INTERFACE,        &features::featuresManager)               \
    X(Files,           ISource2ModFiles,           SOURCE2MOD_FILES_INTERFACE,           &files::filesManager)                     \
    X(Functions,       ISource2ModFunctions,       SOURCE2MOD_FUNCTIONS_INTERFACE,       &functions::functionsManager)             \
    X(GameConfig,      ISource2ModGameConfig,      SOURCE2MOD_GAMECONFIG_INTERFACE,      &gameconfig::gameConfig)                  \
    X(GameSystems,     ISource2ModGameSystems,     SOURCE2MOD_GAMESYSTEMS_INTERFACE,     &gamesystems::gameSystemsManager)         \
    X(GeoIP,           ISource2ModGeoIP,           SOURCE2MOD_GEOIP_INTERFACE,           &geoip::geoIpManager)                     \
    X(Hooks,           ISource2ModHooks,           SOURCE2MOD_HOOKS_INTERFACE,           &hooks::hooksManager)                     \
    X(HTTP,            ISource2ModHTTP,            SOURCE2MOD_HTTP_INTERFACE,            &http::httpManager)                       \
    X(JSON,            ISource2ModJSON,            SOURCE2MOD_JSON_INTERFACE,            &json::jsonManager)                       \
    X(Maps,            ISource2ModMaps,            SOURCE2MOD_MAPS_INTERFACE,            &maps::mapsManager)                       \
    X(Menus,           ISource2ModMenus,           SOURCE2MOD_MENUS_INTERFACE,           &menus::menuManager)                      \
    X(Modules,         ISource2ModModules,         SOURCE2MOD_MODULES_INTERFACE,         &modules::modulesManager)                 \
    X(Natives,         ISource2ModNatives,         SOURCE2MOD_NATIVES_INTERFACE,         sourcepawn::NativesInterface())           \
    X(NetworkMessages, ISource2ModNetworkMessages, SOURCE2MOD_NETWORKMESSAGES_INTERFACE, &networkmessages::networkMessagesManager) \
    X(Paths,           ISource2ModPaths,           SOURCE2MOD_PATHS_INTERFACE,           &paths::pathsManager)                     \
    X(Permissions,     ISource2ModPermissions,     SOURCE2MOD_PERMISSIONS_INTERFACE,     &permissions::permissionsManager)         \
    X(Scheduler,       ISource2ModScheduler,       SOURCE2MOD_SCHEDULER_INTERFACE,       &scheduler::schedulerManager)             \
    X(SchemaMethods,   ISource2ModSchemaMethods,   SOURCE2MOD_SCHEMAMETHODS_INTERFACE,   Source2ModSchemaMethodsImpl())            \
    X(Scripts,         ISource2ModScripts,         SOURCE2MOD_SCRIPTS_INTERFACE,         &scripts::scriptsManager)                 \
    X(Sounds,          ISource2ModSounds,          SOURCE2MOD_SOUNDS_INTERFACE,          &sounds::soundsManager)                   \
    X(SpawnGroups,     ISource2ModSpawnGroups,     SOURCE2MOD_SPAWNGROUPS_INTERFACE,     &spawngroups::spawnGroupsManager)         \
    X(SQL,             ISource2ModSQL,             SOURCE2MOD_SQL_INTERFACE,             &mysql::mysqlManager)                     \
    X(Targeting,       ISource2ModTargeting,       SOURCE2MOD_TARGETING_INTERFACE,       &targeting::targetingManager)             \
    X(Trace,           ISource2ModTrace,           SOURCE2MOD_TRACE_INTERFACE,           &raytrace::rayTrace)                      \
    X(Translations,    ISource2ModTranslations,    SOURCE2MOD_TRANSLATIONS_INTERFACE,    &translations::translationsManager)       \
    X(Transmit,        ISource2ModTransmit,        SOURCE2MOD_TRANSMIT_INTERFACE,        &transmit::transmitManager)               \
    X(Utils,           ISource2ModUtils,           SOURCE2MOD_UTILS_INTERFACE,           &utils::utilsManager)                     \
    X(Voice,           ISource2ModVoice,           SOURCE2MOD_VOICE_INTERFACE,           &voice::voiceManager)                     \
    X(WebSockets,      ISource2ModWebSockets,      SOURCE2MOD_WEBSOCKETS_INTERFACE,      &websockets::webSocketsManager)

namespace
{
    struct CurrentInterface
    {
        const char* iface;
        void* ptr;   // the interface pointer (converted from the object, not the object's address)
    };

    // Every source2mod interface at its current revision. Built on first use,
    // after the core's Load() filled the pointers in.
    const CurrentInterface* CurrentInterfaces(size_t& uCount)
    {
#define SOURCE2MOD_TABLE_ENTRY(name, type, iface, object) { iface, static_cast<type*>(object) },
        static const CurrentInterface s_current[] = {
            SOURCE2MOD_CURRENT_INTERFACES(SOURCE2MOD_TABLE_ENTRY)
            // No accessor on ISource2ModAPI: asked through the factory only.
            { SOURCE2MOD_SNAPSHOTS_INTERFACE, static_cast<ISource2ModSnapshots*>(&snapshots::snapshotsManager) },
        };
#undef SOURCE2MOD_TABLE_ENTRY
        uCount = sizeof(s_current) / sizeof(s_current[0]);
        return s_current;
    }

    // What a plugin asked for while it loaded, for "s2m info"; once each.
    void RecordUse(const char* pszIface)
    {
        if (!s_pLoadingPlugin)
            return;
        auto& used = s_pLoadingPlugin->ifaces;
        if (std::find(used.begin(), used.end(), pszIface) == used.end())
            used.emplace_back(pszIface);
    }

    // The plugin's instance of a current interface: its own object where the
    // interface keeps something per plugin (pluginifaces: timers, commands,
    // hooks, overrides, ... that go when it unloads), the shared one otherwise
    // and for the core itself (owner 0).
    template <typename T>
    T* ForOwner(PluginId iOwner, const char* pszIface, T* pShared)
    {
        if (!pShared)
            return nullptr;
        RecordUse(pszIface);
        return iOwner ? static_cast<T*>(pluginifaces::ForPlugin(pszIface, iOwner, pShared)) : pShared;
    }

    // The current revision by its exact version string; what a frozen
    // revision's adapter forwards to.
    void* CurrentInterfaceByName(const char* pszIface, int iOwner)
    {
        size_t count = 0;
        const CurrentInterface* current = CurrentInterfaces(count);
        for (size_t i = 0; i < count; i++)
        {
            if (!strcmp(pszIface, current[i].iface))
            {
                if (!current[i].ptr)
                    return nullptr;
                return iOwner ? pluginifaces::ForPlugin(pszIface, iOwner, current[i].ptr) : current[i].ptr;
            }
        }
        return nullptr;
    }

    // An older revision still served through its adapter (src/compat/).
    void* FrozenInterfaceByName(const char* pszIface, PluginId iOwner = 0)
    {
        size_t count = 0;
        const compat::FrozenInterface* frozen = compat::FrozenInterfaces(count);
        for (size_t i = 0; i < count; i++)
        {
            if (!strcmp(pszIface, frozen[i].iface))
                return frozen[i].get(&CurrentInterfaceByName, iOwner);
        }
        return nullptr;
    }

    // "ISource2ModMenus002" -> revision 2, and the length of the name before it.
    bool SplitRevision(const char* pszIface, size_t& uNameLen, int& iRevision)
    {
        const size_t len = strlen(pszIface);
        if (len < 4)
            return false;
        for (size_t i = len - 3; i < len; i++)
            if (pszIface[i] < '0' || pszIface[i] > '9')
                return false;
        uNameLen = len - 3;
        iRevision = atoi(pszIface + uNameLen);
        return true;
    }
}

bool PluginApi::IsInterfaceServed(const char* pszIface)
{
    if (!pszIface || !*pszIface)
        return false;

    if (!strcmp(pszIface, SOURCE2MOD_KHOOK_INTERFACE) || !strcmp(pszIface, SOURCE2MOD_KHOOK_HEADER_INTERFACE) || !strcmp(pszIface, SOURCE2MOD_KHOOK_VERSION_INTERFACE))
        return true;

    size_t count = 0;
    const CurrentInterface* current = CurrentInterfaces(count);
    for (size_t i = 0; i < count; i++)
    {
        if (!strcmp(pszIface, current[i].iface))
            return current[i].ptr != nullptr;
    }

    if (FrozenInterfaceByName(pszIface))
        return true;

    // A plugin's: asked the way Source2ModFactory() asks, minus the logging
    // and the record of what the loading plugin uses.
    for (auto& p : pluginManager.m_plugins)
    {
        for (auto* l : p->listeners)
        {
            int ret = SOURCE2MOD_IFACE_FAILED;
            if (l->OnSource2ModQuery(pszIface, &ret))
                return true;
        }
    }
    return false;
}

void* PluginApi::Source2ModFactory(const char* pszIface, int* pRet, PluginId* pId)
{
    void* ptr = nullptr;
    const char* who = s_pLoadingPlugin && s_pLoadingPlugin->api ? s_pLoadingPlugin->api->GetName() : "A plugin";

    // The one detour engine on the server, as metamod handed it to Source2Mod,
    // behind a wrapper that keeps track of what this plugin leaves on it.
    if (!strcmp(pszIface, SOURCE2MOD_KHOOK_INTERFACE)) ptr = pluginkhook::ForPlugin(m_owner);
    // ... and which KHook that is: a hash of the khook.hpp the core was
    // compiled against (metamod's third_party/khook, the engine itself -- see
    // the SDK's CMakeLists.txt). A plugin's KHOOK_INIT() compares it with the
    // SDK's vendor/khook it was built from and refuses to load on a mismatch.
    else if (!strcmp(pszIface, SOURCE2MOD_KHOOK_HEADER_INTERFACE))
    {
        static const char s_khookHeader[] = SOURCE2MOD_KHOOK_HEADER;
        ptr = const_cast<char*>(s_khookHeader);
    }
    // The commit, for plugins built before the header hash.
    else if (!strcmp(pszIface, SOURCE2MOD_KHOOK_VERSION_INTERFACE))
    {
        static const char s_khookCommit[] = SOURCE2MOD_KHOOK_COMMIT;
        ptr = const_cast<char*>(s_khookCommit);
    }
    else
    {
        size_t count = 0;
        const CurrentInterface* current = CurrentInterfaces(count);

        for (size_t i = 0; i < count && !ptr; i++)
        {
            if (!strcmp(pszIface, current[i].iface))
                ptr = m_owner ? pluginifaces::ForPlugin(pszIface, m_owner, current[i].ptr) : current[i].ptr;
        }

        // An older revision the core still serves: its frozen vtable, forwarding
        // to the current one (src/compat/). Silently: it simply works.
        if (!ptr)
            ptr = FrozenInterfaceByName(pszIface, m_owner);

        // Not the current revision: the same interface at another one? The
        // name carries the revision ("ISource2ModMenus002"); the C++ name
        // never changes, so the plugin asks by the string it was built with.
        // The answer says which side has to move.
        size_t nameLen = 0;
        int wanted = 0;
        if (!ptr && SplitRevision(pszIface, nameLen, wanted))
        {
            for (size_t i = 0; i < count; i++)
            {
                size_t curLen = 0;
                int have = 0;
                if (!SplitRevision(current[i].iface, curLen, have) || curLen != nameLen || strncmp(pszIface, current[i].iface, nameLen) != 0)
                    continue;

                if (wanted < have)
                    FP_ERROR("{} was built against {}, this core serves {}: rebuild the plugin against the current SDK", who, pszIface, current[i].iface);
                else
                    FP_ERROR("{} asks for {}, newer than this core's {}: update the core", who, pszIface, current[i].iface);
                break;
            }
        }
    }

    if (ptr)
    {
        RecordUse(pszIface);
        if (pRet) *pRet = SOURCE2MOD_IFACE_OK;
        return ptr;
    }

    for (auto& p : pluginManager.m_plugins)
    {
        for (auto* l : p->listeners)
        {
            if (auto res = l->OnSource2ModQuery(pszIface, pRet))
            {
                if (pId) *pId = p->id;
                return res;
            }
        }
    }

    if (pRet) *pRet = SOURCE2MOD_IFACE_FAILED;
    return nullptr;
}

void* PluginApi::MetaFactory(const char* pszIface, int* pRet, PluginId* pId)
{
    return g_SMAPI->MetaFactory(pszIface, pRet, pId);
}

// ---- Source2Mod interfaces ------------------------------------------------------
// One accessor per interface of SOURCE2MOD_CURRENT_INTERFACES, all alike: the
// plugin's instance (ForOwner), as Source2ModFactory() hands it out.

#define SOURCE2MOD_ACCESSOR(name, type, iface, object) \
    type* PluginApi::name() { return ForOwner<type>(m_owner, iface, object); }
SOURCE2MOD_CURRENT_INTERFACES(SOURCE2MOD_ACCESSOR)
#undef SOURCE2MOD_ACCESSOR

// ---- engine interfaces ------------------------------------------------------------

ISource2Server* PluginApi::GetSource2Server()
{
    return g_pSource2Server;
}

ISource2ServerConfig* PluginApi::GetSource2ServerConfig()
{
    return g_pSource2ServerConfig;
}

ISource2GameClients* PluginApi::GetSource2GameClients()
{
    return g_pSource2GameClients;
}

ISource2GameEntities* PluginApi::GetSource2GameEntities()
{
    return g_pSource2GameEntities;
}

IVEngineServer2* PluginApi::GetEngineServer()
{
    return g_pEngineServer;
}

ICvar* PluginApi::GetCVar()
{
    return g_pCVar;
}

// interfaces.h only knows the interface type; plugins want the concrete class,
// so the downcast happens here rather than in every plugin.
CSchemaSystem* PluginApi::GetSchemaSystem()
{
    return shared::g_pSchemaSystem;
}

IGameResourceService* PluginApi::GetGameResourceService()
{
    return g_pGameResourceServiceServer;
}

INetworkServerService* PluginApi::GetNetworkServerService()
{
    return g_pNetworkServerService;
}

INetworkSystem* PluginApi::GetNetworkSystem()
{
    return g_pNetworkSystem;
}

INetworkMessages* PluginApi::GetNetworkMessages()
{
    return g_pNetworkMessages;
}

INetworkStringTableContainer* PluginApi::GetNetworkStringTableServer()
{
    return g_pNetworkStringTableServer;
}

IEngineServiceMgr* PluginApi::GetEngineServiceMgr()
{
    return g_pEngineServiceMgr;
}

IHostStateMgr* PluginApi::GetHostStateMgr()
{
    return g_pHostStateMgr;
}

ILocalize* PluginApi::GetLocalize()
{
    return g_pLocalize;
}

IFileSystem* PluginApi::GetFileSystem()
{
    return g_pFullFileSystem;
}

IGameEventSystem* PluginApi::GetGameEventSystem()
{
    return shared::g_pGameEventSystem;
}

IGameEventManager2* PluginApi::GetGameEventManager()
{
    return shared::g_pGameEventManager;
}

CGameEntitySystem* PluginApi::GetEntitySystem()
{
    // Like the global vars: read from the game resource service every time
    // (null until the first StartupServer), so a stale pointer is never
    // returned.
    shared::g_pEntitySystem = GameEntitySystem();

    return shared::g_pEntitySystem;
}

CGlobalVars* PluginApi::GetGlobalVars()
{
    // The engine owns it and hands out a new one when the server is
    // created again (map change, server restart): asked every time, so a
    // stale pointer is never returned.
    if (g_pEngineServer)
        shared::g_pGlobalVars = g_pEngineServer->GetServerGlobals();

    return shared::g_pGlobalVars;
}

const char* PluginApi::GetBaseDir()
{
    return g_SMAPI->GetBaseDir();
}

// The core's own utils::Format: plugins and the core format alike.
size_t PluginApi::Format(char* pszBuffer, size_t uMaxlength, const char* pszFormat, ...)
{
    va_list ap;
    va_start(ap, pszFormat);
    const size_t nWritten = utils::FormatArgs(pszBuffer, uMaxlength, pszFormat, ap);
    va_end(ap);
    return nWritten;
}

size_t PluginApi::FormatArgs(char* pszBuffer, size_t uMaxlength, const char* pszFormat, va_list ap)
{
    return utils::FormatArgs(pszBuffer, uMaxlength, pszFormat, ap);
}

bool PluginApi::FollowsServerGuidelines()
{
    return coreconfig::coreConfig.FollowCS2ServerGuidelines;
}

// Plugin API 11: s2sdk's globals, connected in Load (null when the server has no such system).
IResourceSystem* PluginApi::GetResourceSystem() { return g_pResourceSystem; }
IResourceManifestRegistry* PluginApi::GetResourceManifestRegistry() { return g_pResourceManifestRegistry; }
IResourceHandleUtils* PluginApi::GetResourceHandleUtils() { return g_pResourceHandleUtils; }
IFlattenedSerializers* PluginApi::GetFlattenedSerializers() { return g_pFlattenedSerializers; }
ISerializedEntities* PluginApi::GetSerializedEntities() { return g_pSerializedEntities; }
IGameTypes* PluginApi::GetGameTypes() { return g_pGameTypes; }
IScriptManager* PluginApi::GetScriptManager() { return g_pScriptManager; }
IAsyncFileSystem2* PluginApi::GetAsyncFileSystem() { return g_pAsyncFileSystem; }
IProcessUtils* PluginApi::GetProcessUtils() { return g_pProcessUtils; }

