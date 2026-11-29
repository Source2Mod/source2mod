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
 * Player helpers the controller classes do not have (ISource2ModClients).
 */
#pragma once
#include "core/appsystem/appsystem.h"

#include <source2mod/ISource2ModClients.h>

#include <cstdint>
#include <random>
#include <string>
#include <vector>

class CCSPlayerController;
class CCLCMsg_RespondCvarValue;

namespace clients
{
    class ClientsManager final : public ISource2ModClients, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Clients; }

        CServerSideClient* GetServerSideClient(CPlayerSlot slot) override;
        bool IsConnected(CPlayerSlot slot) override;
        bool IsInGame(CPlayerSlot slot) override;
        bool IsFakeClient(CPlayerSlot slot) override;
        bool IsAuthorized(CPlayerSlot slot) override;
        std::string GetAuthId(CPlayerSlot slot, ESource2ModAuthId eForm, bool bValidated = true) override;
        float GetLatency(CPlayerSlot slot) override;
        float GetConnectionTime(CPlayerSlot slot) override;
        std::string GetClientConVar(CPlayerSlot slot, const char* pszName) override;
        int QueryClientConVar(CPlayerSlot slot, const char* pszName, ClientConVarQueryCallback callback) override;
        bool ReplicateConVar(CPlayerSlot slot, const char* pszName, const char* pszValue) override;
        std::string GetIpAddress(CPlayerSlot slot) override;
        void PrintToConsole(CPlayerSlot slot, const char* pszMessage) override;
        void PrintToChat(CPlayerSlot slot, const char* pszMessage) override;
        void PrintToCenter(CPlayerSlot slot, const char* pszMessage) override;
        void PrintToCenterAlert(CPlayerSlot slot, const char* pszMessage) override;
        void PrintToCenterHtml(CPlayerSlot slot, const char* pszMessage, int iDuration = 5, bool bMenu = false) override;
        void ExecuteClientCommand(CPlayerSlot slot, const char* pszCommand) override;
        void ExecuteClientCommandFromServer(CPlayerSlot slot, const char* pszCommand) override;
        void FireEventToClient(CPlayerSlot slot, IGameEvent* pEvent) override;
        void Disconnect(CPlayerSlot slot, ENetworkDisconnectionReason eReason, const char* pszInternalReason = nullptr) override;
        int GetClientCount(bool bInGameOnly = true) override;

        // ---- core side ----

        /// The controller of a connected (connecting or in game) slot; nullptr otherwise.
        static CCSPlayerController* Connected(CPlayerSlot slot);
        /// A SteamID64 in a form; empty for 0.
        static std::string FormatSteamId(uint64_t uSteamId, ESource2ModAuthId eForm);
        /// Any SteamID form back to a SteamID64; 0 when the text is none.
        static uint64_t ParseSteamId(const char* pszText);

        /// QueryClientConVar on behalf of @p owner (a script names its own).
        int QueryClientConVar(PluginId iOwner, CPlayerSlot slot, const char* pszName, ClientConVarQueryCallback callback);
        /// A CLC_RespondCvarValue off the wire (FilterMessage).
        void OnRespondCvarValue(CPlayerSlot slot, const CCLCMsg_RespondCvarValue& msg);
        /// The slot's open queries answer CANCELLED.
        void OnClientDisconnectPost(CPlayerSlot slot) override;
        /// Drops a plugin's open queries unanswered: its callbacks are about to go.
        void RemoveAllForPlugin(PluginId iId) override;

    private:
        struct PendingQuery
        {
            int cookie;
            CPlayerSlot slot;
            PluginId owner;
            std::string name;
            ClientConVarQueryCallback callback;
        };

        std::vector<PendingQuery> m_queries;
        std::mt19937 m_random{ std::random_device{}() };
    };

    extern ClientsManager clientsManager;
}
