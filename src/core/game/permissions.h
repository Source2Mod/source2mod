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
#include "core/appsystem/appsystem.h"
#include "core/hooks/hookid.h"

#include <const.h>
#include <playerslot.h>
#include <source2mod/ISource2ModConfigs.h>
#include <source2mod/ISource2ModPermissions.h>
#include <steam/steam_gameserver.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace permissions
{
    /// Which SteamID a connected player is checked under (core.json SteamAuthMode).
    enum class SteamAuthMode
    {
        Auto,       // the claimed one when the server does not validate tickets, else the validated one
        Flexible,   // the claimed one right away
        Strict,     // the validated one only
    };

    SteamAuthMode ParseSteamAuthMode(const std::string& mode);

    class PermissionsManager : public ISource2ModPermissions, public ISource2ModConfigListener, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Permissions; }
        void OnGameFrame(bool) override { OnGameFrame(); }

        // ISource2ModPermissions
        bool HasPermission(uint64 nSteamId, const char* pszPermission) override;
        bool PlayerHasPermission(CPlayerSlot slot, const char* pszPermission) override;
        bool CheckAccess(CPlayerSlot slot, const char* pszName, const char* pszDefaultPermission) override;
        bool InGroup(uint64 nSteamId, const char* pszGroup) override;
        int GetImmunity(uint64 nSteamId) override;
        bool CanTarget(CPlayerSlot caller, CPlayerSlot target) override;
        uint64 GetPlayerSteamID(CPlayerSlot slot) override;
        bool IsPlayerAuthorized(CPlayerSlot slot) override;

        void GrantPermission(uint64 nSteamId, const char* pszPermission) override { return GrantPermission(PluginId(0), nSteamId, pszPermission); }
        void GrantPermission(PluginId nOwner, uint64 nSteamId, const char* pszPermission);
        void RevokePermission(uint64 nSteamId, const char* pszPermission) override { return RevokePermission(PluginId(0), nSteamId, pszPermission); }
        void RevokePermission(PluginId nOwner, uint64 nSteamId, const char* pszPermission);
        void AddToGroup(uint64 nSteamId, const char* pszGroup) override { return AddToGroup(PluginId(0), nSteamId, pszGroup); }
        void AddToGroup(PluginId nOwner, uint64 nSteamId, const char* pszGroup);
        void RemoveFromGroup(uint64 nSteamId, const char* pszGroup) override { return RemoveFromGroup(PluginId(0), nSteamId, pszGroup); }
        void RemoveFromGroup(PluginId nOwner, uint64 nSteamId, const char* pszGroup);
        void SetImmunity(uint64 nSteamId, int nImmunity) override { return SetImmunity(PluginId(0), nSteamId, nImmunity); }
        void SetImmunity(PluginId nOwner, uint64 nSteamId, int nImmunity);
        void ClearPlayer(uint64 nSteamId) override { return ClearPlayer(PluginId(0), nSteamId); }
        void ClearPlayer(PluginId nOwner, uint64 nSteamId);

        void CreateGroup(const char* pszGroup, int nImmunity) override { return CreateGroup(PluginId(0), pszGroup, nImmunity); }
        void CreateGroup(PluginId nOwner, const char* pszGroup, int nImmunity);
        void DeleteGroup(const char* pszGroup) override { return DeleteGroup(PluginId(0), pszGroup); }
        void DeleteGroup(PluginId nOwner, const char* pszGroup);
        void AddGroupPermission(const char* pszGroup, const char* pszPermission) override { return AddGroupPermission(PluginId(0), pszGroup, pszPermission); }
        void AddGroupPermission(PluginId nOwner, const char* pszGroup, const char* pszPermission);
        void RemoveGroupPermission(const char* pszGroup, const char* pszPermission) override { return RemoveGroupPermission(PluginId(0), pszGroup, pszPermission); }
        void RemoveGroupPermission(PluginId nOwner, const char* pszGroup, const char* pszPermission);
        void AddGroupParent(const char* pszGroup, const char* pszParent) override { return AddGroupParent(PluginId(0), pszGroup, pszParent); }
        void AddGroupParent(PluginId nOwner, const char* pszGroup, const char* pszParent);
        void RemoveGroupParent(const char* pszGroup, const char* pszParent) override { return RemoveGroupParent(PluginId(0), pszGroup, pszParent); }
        void RemoveGroupParent(PluginId nOwner, const char* pszGroup, const char* pszParent);

        Source2ModAccessDeniedHandlerId SetAccessDeniedHandler(AccessDeniedHandler handler) override { return SetAccessDeniedHandler(PluginId(0), std::move(handler)); }
        Source2ModAccessDeniedHandlerId SetAccessDeniedHandler(PluginId nOwner, AccessDeniedHandler handler);
        bool ClearAccessDeniedHandler(Source2ModAccessDeniedHandlerId nId) override;

        // Core side
        bool Init(char* pszError, size_t nMaxlen) override;
        void Shutdown() override;

        /// Re-reads permissions.json into the file's layer. False with `error` when it does not parse.
        bool LoadFile(std::string& strError);
        /// Re-reads SteamAuthMode and AccessDeniedMessage from core.json.
        void ApplyCoreConfig();

        /// The permission a command needs: its "Overrides" entry, else what it was registered with.
        std::string CommandPermission(const std::string& strCommand, const std::string& strRegistered) const;

        /// Tells a refused player so: the plugin handler set last, else the core's line.
        void Deny(const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, const std::string& strPermission);

        void OnClientPutInServer(CPlayerSlot slot, int nType, uint64 nXuid) override;
        void OnClientDisconnectPost(CPlayerSlot slot) override;
        void OnGameFrame();
        void OnSteamAPIActivated() override;
        void OnSteamAPIDeactivated() override;

        void RemoveAllForPlugin(PluginId nId) override;

        /// For "s2m admins": one line per connected player, and what one SteamID holds.
        std::vector<std::string> DescribePlayers();
        std::vector<std::string> DescribeSteamID(uint64 nSteamId);

        /// "76561198...", "STEAM_1:0:123", "[U:1:246]"; 0 when it is none of them.
        static uint64 ParseSteamID(const std::string& strText);

    private:
        struct GroupDef
        {
            std::set<std::string> permissions;
            std::set<std::string> parents;
            std::optional<int> immunity;
        };

        struct PlayerDef
        {
            std::set<std::string> permissions;
            std::set<std::string> groups;
            std::optional<int> immunity;
        };

        /// What one source holds: the file (owner 0) or one plugin.
        struct Layer
        {
            std::unordered_map<std::string, GroupDef> groups;
            std::unordered_map<uint64, PlayerDef> players;
        };

        /// What a SteamID ends up with across every layer and group.
        struct Effective
        {
            std::vector<std::string> permissions;
            std::unordered_set<std::string> groups;
            int immunity = 0;
            bool root = false;
        };

        struct SlotState
        {
            bool connected = false;
            bool fake = false;
            bool authorized = false;
            bool refused = false;
            uint64 xuid = 0;        // what the client claimed
            uint64 steamId = 0;     // what it is checked under now
        };

        const Effective& Resolve(uint64 nSteamId);
        static bool Matches(const std::vector<std::string>& held, const std::string& strPermission);

        Layer& LayerOf(PluginId nOwner) { return m_layers[nOwner]; }
        void Changed(uint64 nSteamId);
        void ChangedAll();

        bool UsesClaimedSteamID() const;
        void Authorize(int nSlot);
        void OnValidateAuthTicket(ValidateAuthTicketResponse_t* response);

        SlotState* Slot(CPlayerSlot slot);

        std::map<PluginId, Layer> m_layers;
        std::unordered_map<std::string, std::string> m_overrides;

        // permissions.json, on the configs manager. Validate builds the layer
        // (a file that does not build is refused and the old one stays),
        // Changed commits it.
        bool OnConfigValidate(ISource2ModConfig* pConfig, const ISource2ModJSONValue* pRoot, char* pszError, size_t nMaxlen) override;
        void OnConfigChanged(ISource2ModConfig* pConfig, ConfigChange eReason) override;
        bool Build(const ISource2ModJSONValue* pRoot, Layer& layer, std::unordered_map<std::string, std::string>& overrides,
                   std::string& strError);

        ISource2ModConfig* m_pConfig = nullptr;
        Layer m_pendingLayer;
        std::unordered_map<std::string, std::string> m_pendingOverrides;
        std::unordered_map<uint64, Effective> m_cache;
        bool m_bNotifyAll = false;

        SteamAuthMode m_authMode = SteamAuthMode::Auto;
        std::string m_deniedMessage;
        SlotState m_slots[ABSOLUTE_PLAYER_LIMIT];

        hookid::HookList<AccessDeniedHandler> m_deniedHandlers;

        CCallbackManual<PermissionsManager, ValidateAuthTicketResponse_t, true> m_authCallback;
        bool m_bAuthCallback = false;
    };

    extern PermissionsManager permissionsManager;
}
