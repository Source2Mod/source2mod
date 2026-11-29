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

/*
 * The core's SourcePawn natives: the SourceMod API (as declared by the include
 * set in addons/source2mod/scripting/include) on Source2Mod's own systems.
 */
#pragma once

#include <source2mod/ISource2ModTypes.h>
#include <source2mod/ISource2ModFunctions.h>

#include <entityhandle.h>

#include <sp_vm_api.h>

#include <cstddef>
#include <string>
#include <vector>

namespace sp
{
    class BaseRuntime;
}

class CEntityInstance;
class CGameTrace;
class IGameEvent;
class Timer;
class ISource2ModNatives;
class Source2ModCommandArgs;
class Source2ModCommandContext;
struct Source2ModHTTPHeader;

namespace sourcepawn
{
    class ScriptPlugin;

    // enum Source2ModAction (types.inc): what hooks and forward functions answer
    constexpr cell_t kActionIgnore = 0;
    constexpr cell_t kActionOverride = 1;
    constexpr cell_t kActionSupersede = 2;

    /// Every native the core binds, terminated by { nullptr, nullptr }.
    const sp_nativeinfo_t* GetCoreNatives();

    // The tables GetCoreNatives() is made of: one per file, named after the
    // core/ system it is the SourcePawn side of.
    const sp_nativeinfo_t* GetAdtNatives();           // natives_adt.cpp
    const sp_nativeinfo_t* GetApiNatives();           // natives_api.cpp
    const sp_nativeinfo_t* GetClientNatives();        // natives_clients.cpp
    const sp_nativeinfo_t* GetConsoleNatives();       // natives_console.cpp
    const sp_nativeinfo_t* GetPatchNatives();         // natives_patches.cpp
    const sp_nativeinfo_t* GetCustomMenuNatives();    // natives_custommenu.cpp
    const sp_nativeinfo_t* GetStringTableNatives();   // natives_stringtables.cpp
    const sp_nativeinfo_t* GetCommandNatives();       // natives_commands.cpp
    const sp_nativeinfo_t* GetConfigNatives();        // natives_configs.cpp
    const sp_nativeinfo_t* GetConVarNatives();        // natives_convars.cpp
    const sp_nativeinfo_t* GetCookieNatives();        // natives_cookies.cpp
    const sp_nativeinfo_t* GetCustomHudNatives();     // natives_customhud.cpp
    const sp_nativeinfo_t* GetDynamicHookNatives();   // natives_dynamichooks.cpp: HookFunction, FunctionContext
    const sp_nativeinfo_t* GetEntityNatives();        // natives_entities.cpp
    const sp_nativeinfo_t* GetEventNatives();         // natives_events.cpp
    const sp_nativeinfo_t* GetFeatureNatives();       // natives_features.cpp
    const sp_nativeinfo_t* GetFileNatives();          // natives_files.cpp
    const sp_nativeinfo_t* GetFunctionNatives();      // natives_functions.cpp
    const sp_nativeinfo_t* GetGameConfigNatives();    // natives_gameconfig.cpp
    const sp_nativeinfo_t* GetGameHookNatives();      // natives_gamehooks.cpp
    const sp_nativeinfo_t* GetGameSystemNatives();    // natives_gamesystems.cpp
    const sp_nativeinfo_t* GetGeoIPNatives();         // natives_geoip.cpp
    const sp_nativeinfo_t* GetHttpNatives();          // natives_http.cpp
    const sp_nativeinfo_t* GetJsonNatives();          // natives_json.cpp
    const sp_nativeinfo_t* GetVoiceNatives();         // natives_voice.cpp
    const sp_nativeinfo_t* GetMapNatives();           // natives_maps.cpp
    const sp_nativeinfo_t* GetSpawnGroupNatives();    // natives_spawngroups.cpp
    const sp_nativeinfo_t* GetSnapshotNatives();      // natives_snapshots.cpp
    const sp_nativeinfo_t* GetMathNatives();          // natives_math.cpp
    const sp_nativeinfo_t* GetMenuNatives();          // natives_menus.cpp
    const sp_nativeinfo_t* GetNetworkMessageNatives();// natives_networkmessages.cpp
    const sp_nativeinfo_t* GetPathNatives();          // natives_paths.cpp
    const sp_nativeinfo_t* GetPermissionNatives();    // natives_permissions.cpp
    const sp_nativeinfo_t* GetPluginSysNatives();     // pluginsys.cpp
    const sp_nativeinfo_t* GetRaytraceNatives();      // natives_raytrace.cpp
    const sp_nativeinfo_t* GetSchedulerNatives();     // natives_scheduler.cpp
    const sp_nativeinfo_t* GetScriptNatives();        // natives_scripts.cpp
    const sp_nativeinfo_t* GetSoundNatives();         // natives_sounds.cpp
    const sp_nativeinfo_t* GetSqlNatives();           // natives_sql.cpp
    const sp_nativeinfo_t* GetTargetingNatives();     // natives_targeting.cpp
    const sp_nativeinfo_t* GetTranslationNatives();   // natives_translations.cpp
    const sp_nativeinfo_t* GetTransmitNatives();      // natives_transmit.cpp
    const sp_nativeinfo_t* GetUtilNatives();          // natives_utils.cpp
    const sp_nativeinfo_t* GetWebSocketNatives();     // natives_websockets.cpp

    /// A Source2ModHTTPHeaders argument (null allowed); false after a script
    /// error (natives_http.cpp).
    bool HttpHeadersArg(SourcePawn::IPluginContext* pCtx, cell_t nHandle, const std::vector<Source2ModHTTPHeader>** ppOut);

    /// The core function behind a Source2ModFunction handle (natives_functions.cpp).
    ISource2ModFunction* DescribedFunction(SourcePawn::IPluginContext* pCtx, cell_t nHandle);

    /// Drops the function hooks a script made (natives_dynamichooks.cpp).
    void ForgetFunctionHooks(PluginId nId);
    void ForgetEntityListeners(PluginId nId);
    bool UnhookFunctionHook(PluginId nOwner, Source2ModHookId nId);
    /// A float operator native the x64 JIT cannot inline: bound with SP_NTVFLAG_EPHEMERAL.
    bool IsEphemeralMathNative(const char* pszName);

    /**
     * SourceMod's format: the string at params[fmtParam], its arguments right
     * after it (by reference, as `any ...` passes them). %d %i %u %b %f %x %X
     * %s %c %N %L %%, with -, 0, width and precision. Reports a script error
     * and returns false on a bad format or a missing argument.
     */
    bool FormatParams(SourcePawn::IPluginContext* pCtx, const cell_t* pParams, int nFmtParam, char* pszOut, size_t nMaxlen, size_t* pWritten = nullptr);

    /// Whom Format's %t translates for (a player slot, -1 = the server).
    void SetFormatTarget(int nSlot);

    /**
     * The translated text of phrase `name` for `target` into `result`, its
     * {n} placeholders formatted from params[arg...] (arg moves past them) by
     * the phrase's #format specs. A phrase not there shows as its name.
     */
    bool TranslateInto(SourcePawn::IPluginContext* pCtx, const cell_t* pParams, int& nArg, int nTarget, const char* pszName, std::string& strResult, int nDepth = 0);

    /// A string argument; "" when the address is bad.
    const char* LocalString(SourcePawn::IPluginContext* pCtx, cell_t nAddr);

    // Per-area cleanup when a plugin goes (RemoveAllForPlugin calls these).
    void ForgetEventHooks(PluginId nId);     // natives.cpp
    void ForgetConVarHooks(PluginId nId);    // natives_convars.cpp
    void ForgetGameHooks(PluginId nId);            // natives_gamehooks.cpp
    void ForgetPermissionHooks(PluginId nId);      // natives_permissions.cpp
    void ForgetCustomHudHooks(PluginId nId);       // natives_customhud.cpp
    void ForgetScriptHooks(PluginId nId);          // natives_scripts.cpp
    void ForgetNetworkMessageHooks(PluginId nId);  // natives_networkmessages.cpp
    void ForgetSoundHooks(PluginId nId);           // natives_sounds.cpp
    void ForgetConsoleListeners(PluginId nId);     // natives_console.cpp
    void ShutdownConsoleListeners();              // natives_console.cpp

    /// ISource2ModNatives001, for native plugins (pluginsys.cpp).
    ISource2ModNatives* NativesInterface();
    /// A plugin's own instance of it.
    ISource2ModNatives* CreateNativesForPlugin(PluginId nOwner);

    /// The object behind a SchemaObject handle, nullptr (and a script error) when it is gone.
    void* SchemaObjectPointer(SourcePawn::IPluginContext* pCtx, cell_t nHandle);
    /// A SchemaObject for a raw pointer; 0 for nullptr.
    cell_t SchemaObjectForPointer(void* pPtr);

    /**
     * A NetMessage handle over a live protobuf the game owns (natives_networkmessages.cpp):
     * a script cannot close it or send it, and reading a nested message the
     * field does not have answers null instead of creating it. The caller frees it.
     */
    cell_t LendGameMessage(void* pMsg, PluginId nOwner);

    /// A Source2ModCommandArgs handle for `args`; the caller frees it (Handles().Free) before args goes.
    cell_t LendCommandArgs(const ::Source2ModCommandArgs* pArgs, PluginId nOwner);

    /// A Source2ModCommandContext handle for `context`; the caller frees it (Handles().Free) before it goes.
    cell_t LendCommandContext(const ::Source2ModCommandContext* pContext, PluginId nOwner);

    /// The function behind a Source2ModAddress (addresses.inc); nullptr when not resolved, and a script error for a bad value.

    /// A TraceResult handle (trace.inc) holding a copy of `trace`, owned by the caller (natives_world.cpp).
    cell_t NewTraceResult(SourcePawn::IPluginContext* pCtx, const CGameTrace* pTrace);

    /// The scheduler's timer behind a timer handle; nullptr once it has ended (or a script error for a bad handle) (natives.cpp).
    Timer* ScriptTimer(SourcePawn::IPluginContext* pCtx, cell_t nHandle);

    /// The event behind an Event handle (hooked or created); nullptr and a script error when it is none (natives.cpp).
    IGameEvent* ScriptEvent(SourcePawn::IPluginContext* pCtx, cell_t nHandle);
    /// A created-event handle (IGameEventManager2.CreateEvent's kind) owning `event`; frees the event on failure.
    cell_t NewScriptEvent(IGameEvent* pEvent, PluginId nOwner);
    /// Takes the event out of a created-event handle and closes the handle; nullptr (and a script error) for another handle.
    IGameEvent* TakeScriptEvent(SourcePawn::IPluginContext* pCtx, cell_t nHandle);

    /// The message behind a NetMessage handle (a protobuf Message*); nullptr and a script error when empty (natives_netsound.cpp).
    void* NetMessagePointer(SourcePawn::IPluginContext* pCtx, cell_t nHandle);

    /// A new ArrayList (block size 1) holding `items`, owned by `owner` (natives_adt.cpp).
    cell_t NewCellList(const std::vector<cell_t>& items, PluginId nOwner);

    /**
     * Strings into an ArrayList (natives_adt.cpp): into `handle` when it is
     * one (cleared first with `clear`), else into a new one of `blocksize`
     * cells owned by `owner`. Returns the handle, 0 after a script error.
     */
    cell_t FillStringList(SourcePawn::IPluginContext* pCtx, cell_t nHandle, const std::vector<std::string>& items, bool bClear, cell_t nBlocksize, PluginId nOwner);

    /// The items of an ArrayList read as strings (natives_adt.cpp); false (and a script error) for a bad handle.
    bool ReadStringList(SourcePawn::IPluginContext* pCtx, cell_t nHandle, std::vector<std::string>& items);

    /// The first cell of each item of an ArrayList (natives_adt.cpp); false (and a script error) for a bad handle.
    bool ReadCellList(SourcePawn::IPluginContext* pCtx, cell_t nHandle, std::vector<cell_t>& items);

    /// A StringMap's string and cell (as decimal) entries; false (and a script error) for a bad handle (natives_adt.cpp).
    bool StringMapStrings(SourcePawn::IPluginContext* pCtx, cell_t nHandle, std::vector<std::pair<std::string, std::string>>& out);

    /**
     * Entities on the script side (natives_entities.cpp): every entity
     * methodmap value is an entity handle -- index and serial -- so a value
     * kept after its entity is removed reads as gone instead of naming
     * whatever reuses the index. -1 is NULL_ENTITY (and CEntityHandle's own
     * invalid value). EntityCell(handle) does not check the entity is alive.
     */
    cell_t EntityCell(CEntityInstance* pInst);
    cell_t EntityCell(CEntityHandle handle);
    /// Whether `value` has an entity cell's shape (NULL_ENTITY does not); says nothing about the entity being alive.
    bool IsEntityCell(cell_t nValue);
    /// The entity index an entity cell carries, alive or not; -1 for NULL_ENTITY and anything else.
    cell_t EntityCellIndex(cell_t nValue);
    /// The live entity an entity cell names; nullptr for NULL_ENTITY, a removed entity, or anything else.
    CEntityInstance* EntityFromCell(cell_t nValue);
    template <typename T>
    T* EntityFromCell(cell_t nValue)
    {
        return static_cast<T*>(EntityFromCell(nValue));
    }
    /// An entity argument: the live entity, or nullptr after a script error (null, not an entity, removed).
    CEntityInstance* EntityArg(SourcePawn::IPluginContext* pCtx, cell_t nValue);
    /// An argument that may be NULL_ENTITY (nullptr, *ok true); *ok is false after a script error.
    CEntityInstance* OptionalEntityArg(SourcePawn::IPluginContext* pCtx, cell_t nValue, bool* pOk);
    /// The handle of the live entity a cell names; an empty one for NULL_ENTITY or a removed entity.
    CEntityHandle HandleFromCell(cell_t nValue);

    /// The ConVar handle for an access index, made on first use.
    cell_t ConVarHandle(uint16_t nAccessIndex);

    namespace pluginsys
    {
        /// A plugin native (CreateNative / ISource2ModNatives) by name: -1 when
        /// none was ever registered, 0 while its plugin is unloaded, 1 when callable.
        int NativeStatus(const char* pszName);

        /// Whether some loaded plugin registered the library.
        bool LibraryAvailable(const char* pszName);

        /// Binds the native at `index` if a plugin registered one by that name.
        bool BindNative(sp::BaseRuntime* pRuntime, uint32_t nIndex, const char* pszName);

        /// A script that could not load for want of plugin natives: tried
        /// again when some plugin registers natives.
        void NoteWaiting(const std::string& strPath);

        /// The plugin finished loading: its libraries are announced.
        void OnPluginLoaded(PluginId nId);

        void RemoveAllForPlugin(PluginId nId);
    }
}
