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
 * SourcePawn natives for source2mod/permissions.inc: Source2ModPermissions
 * on the core's permissions manager (core/permissions.cpp).
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/permissions.h"

#include <source2mod/sdk/schema/classes/CBaseEntity.h>

#include <sp_callable.h>

#include <cstdlib>
#include <map>
#include <string>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        PluginId CallerId(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }

        IPluginFunction* Function(IPluginContext* pCtx, cell_t iId)
        {
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(iId));
            if (!fn)
                pCtx->ThrowNativeError("Invalid function id (%X)", iId);
            return fn;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t iAddr, cell_t iMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        // ---- Source2ModPermissions -------------------------------------------------

        uint64 SteamId(IPluginContext* pCtx, cell_t iAddr)
        {
            return std::strtoull(LocalString(pCtx, iAddr), nullptr, 10);
        }

        CPlayerSlot Slot(cell_t iValue)
        {
            return CPlayerSlot(iValue);
        }

        auto& Perms()
        {
            return permissions::permissionsManager;
        }

        cell_t N_PermHasPermission(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Perms().HasPermission(SteamId(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
        }

        cell_t N_PermPlayerHasPermission(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Perms().PlayerHasPermission(Slot(pParams[1]), LocalString(pCtx, pParams[2]));
        }

        cell_t N_PermCheckAccess(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Perms().CheckAccess(Slot(pParams[1]), LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]));
        }

        cell_t N_PermInGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Perms().InGroup(SteamId(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
        }

        cell_t N_PermGetImmunity(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Perms().GetImmunity(SteamId(pCtx, pParams[1]));
        }

        cell_t N_PermCanTarget(IPluginContext*, const cell_t* pParams)
        {
            return Perms().CanTarget(Slot(pParams[1]), Slot(pParams[2]));
        }

        cell_t N_PermGetPlayerSteamID(IPluginContext* pCtx, const cell_t* pParams)
        {
            const std::string text = std::to_string(Perms().GetPlayerSteamID(Slot(pParams[1])));
            return ToBuffer(pCtx, pParams[2], pParams[3], text.c_str());
        }

        cell_t N_PermIsPlayerAuthorized(IPluginContext*, const cell_t* pParams)
        {
            return Perms().IsPlayerAuthorized(Slot(pParams[1]));
        }

        cell_t N_PermGrantPermission(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().GrantPermission(CallerId(pCtx), SteamId(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PermRevokePermission(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().RevokePermission(CallerId(pCtx), SteamId(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PermAddToGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().AddToGroup(CallerId(pCtx), SteamId(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PermRemoveFromGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().RemoveFromGroup(CallerId(pCtx), SteamId(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PermSetImmunity(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().SetImmunity(CallerId(pCtx), SteamId(pCtx, pParams[1]), pParams[2]);
            return 0;
        }

        cell_t N_PermClearPlayer(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().ClearPlayer(CallerId(pCtx), SteamId(pCtx, pParams[1]));
            return 0;
        }

        cell_t N_PermCreateGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().CreateGroup(CallerId(pCtx), LocalString(pCtx, pParams[1]), pParams[2]);
            return 0;
        }

        cell_t N_PermDeleteGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().DeleteGroup(CallerId(pCtx), LocalString(pCtx, pParams[1]));
            return 0;
        }

        cell_t N_PermAddGroupPermission(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().AddGroupPermission(CallerId(pCtx), LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PermRemoveGroupPermission(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().RemoveGroupPermission(CallerId(pCtx), LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PermAddGroupParent(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().AddGroupParent(CallerId(pCtx), LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PermRemoveGroupParent(IPluginContext* pCtx, const cell_t* pParams)
        {
            Perms().RemoveGroupParent(CallerId(pCtx), LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        // Access-denied handler ids per plugin; cleared when it unloads.
        std::map<Source2ModHookId, PluginId> g_deniedHandlers;

        cell_t N_PermSetAccessDeniedHandler(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = Function(pCtx, pParams[1]);
            if (!fn)
                return 0;
            const PluginId owner = CallerId(pCtx);
            AccessDeniedHandler handler([fn, owner](const Source2ModCommandContext& c, const Source2ModCommandArgs& a, const char* pszPermission)
            {
                const cell_t context = LendCommandContext(&c, owner);
                const cell_t args = LendCommandArgs(&a, owner);
                sp::CallArgs call;
                call.PushCell(context);
                call.PushCell(args);
                call.PushString(pszPermission ? pszPermission : "");
                Invoke(fn, call);
                Handles().Free(args, 0, true);
                Handles().Free(context, 0, true);
            });
            const Source2ModAccessDeniedHandlerId id = Perms().SetAccessDeniedHandler(std::move(handler));
            if (id)
                g_deniedHandlers[id] = owner;
            return static_cast<cell_t>(id);
        }

        cell_t N_PermClearAccessDeniedHandler(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto it = g_deniedHandlers.find(pParams[1]);
            if (it == g_deniedHandlers.end() || it->second != CallerId(pCtx))
                return 0;
            g_deniedHandlers.erase(it);
            return Perms().ClearAccessDeniedHandler(pParams[1]);
        }

        const sp_nativeinfo_t g_permissionNatives[] = {
            { "Source2ModPermissions.HasPermission", N_PermHasPermission },
            { "Source2ModPermissions.PlayerHasPermission", N_PermPlayerHasPermission },
            { "Source2ModPermissions.CheckAccess", N_PermCheckAccess },
            { "Source2ModPermissions.InGroup", N_PermInGroup },
            { "Source2ModPermissions.GetImmunity", N_PermGetImmunity },
            { "Source2ModPermissions.CanTarget", N_PermCanTarget },
            { "Source2ModPermissions.GetPlayerSteamID", N_PermGetPlayerSteamID },
            { "Source2ModPermissions.IsPlayerAuthorized", N_PermIsPlayerAuthorized },
            { "Source2ModPermissions.GrantPermission", N_PermGrantPermission },
            { "Source2ModPermissions.RevokePermission", N_PermRevokePermission },
            { "Source2ModPermissions.AddToGroup", N_PermAddToGroup },
            { "Source2ModPermissions.RemoveFromGroup", N_PermRemoveFromGroup },
            { "Source2ModPermissions.SetImmunity", N_PermSetImmunity },
            { "Source2ModPermissions.ClearPlayer", N_PermClearPlayer },
            { "Source2ModPermissions.CreateGroup", N_PermCreateGroup },
            { "Source2ModPermissions.DeleteGroup", N_PermDeleteGroup },
            { "Source2ModPermissions.AddGroupPermission", N_PermAddGroupPermission },
            { "Source2ModPermissions.RemoveGroupPermission", N_PermRemoveGroupPermission },
            { "Source2ModPermissions.AddGroupParent", N_PermAddGroupParent },
            { "Source2ModPermissions.RemoveGroupParent", N_PermRemoveGroupParent },
            { "Source2ModPermissions.SetAccessDeniedHandler", N_PermSetAccessDeniedHandler },
            { "Source2ModPermissions.ClearAccessDeniedHandler", N_PermClearAccessDeniedHandler },
            { nullptr, nullptr },
        };
    }

    void ForgetPermissionHooks(PluginId iId)
    {
        for (auto it = g_deniedHandlers.begin(); it != g_deniedHandlers.end();)
        {
            if (it->second == iId)
            {
                permissions::permissionsManager.ClearAccessDeniedHandler(it->first);
                it = g_deniedHandlers.erase(it);
            }
            else
                ++it;
        }
    }

    const sp_nativeinfo_t* GetPermissionNatives()
    {
        return g_permissionNatives;
    }
}
