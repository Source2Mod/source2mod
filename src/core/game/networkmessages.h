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
#include "core/runtime/shared.h"

#include <source2mod/ISource2ModNetworkMessages.h>

#include <unordered_map>

class CNetMessage;

namespace networkmessages
{
    class NetworkMessagesManager : public ISource2ModNetworkMessages, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::NetworkMessages; }

        void* AllocateNetMessageByID(int nMsgid) override;
        void* AllocateNetMessageByPartialName(const char* pszName) override;
        void DeallocateNetMessage(void* pMsg) override;

        bool HasField(void* pMsg, const char* fieldName) override;

        int GetInt32(void* pMsg, const char* fieldName) override;
        int GetRepeatedInt32(void* pMsg, const char* fieldName, int index) override;
        void SetInt32(void* pMsg, const char* fieldName, int nValue) override;
        void SetRepeatedInt32(void* pMsg, const char* fieldName, int index, int nValue) override;
        void AddInt32(void* pMsg, const char* fieldName, int nValue) override;

        int64_t GetInt64(void* pMsg, const char* fieldName) override;
        int64_t GetRepeatedInt64(void* pMsg, const char* fieldName, int index) override;
        void SetInt64(void* pMsg, const char* fieldName, int64_t nValue) override;
        void SetRepeatedInt64(void* pMsg, const char* fieldName, int index, int64_t nValue) override;
        void AddInt64(void* pMsg, const char* fieldName, int64_t nValue) override;

        uint32_t GetUInt32(void* pMsg, const char* fieldName) override;
        uint32_t GetRepeatedUInt32(void* pMsg, const char* fieldName, int index) override;
        void SetUInt32(void* pMsg, const char* fieldName, uint32_t nValue) override;
        void SetRepeatedUInt32(void* pMsg, const char* fieldName, int index, uint32_t nValue) override;
        void AddUInt32(void* pMsg, const char* fieldName, uint32_t nValue) override;

        uint64_t GetUInt64(void* pMsg, const char* fieldName) override;
        uint64_t GetRepeatedUInt64(void* pMsg, const char* fieldName, int index) override;
        void SetUInt64(void* pMsg, const char* fieldName, uint64_t nValue) override;
        void SetRepeatedUInt64(void* pMsg, const char* fieldName, int index, uint64_t nValue) override;
        void AddUInt64(void* pMsg, const char* fieldName, uint64_t nValue) override;

        bool GetBool(void* pMsg, const char* fieldName) override;
        bool GetRepeatedBool(void* pMsg, const char* fieldName, int index) override;
        void SetBool(void* pMsg, const char* fieldName, bool bValue) override;
        void SetRepeatedBool(void* pMsg, const char* fieldName, int index, bool bValue) override;
        void AddBool(void* pMsg, const char* fieldName, bool bValue) override;

        float GetFloat(void* pMsg, const char* fieldName) override;
        float GetRepeatedFloat(void* pMsg, const char* fieldName, int index) override;
        void SetFloat(void* pMsg, const char* fieldName, float flValue) override;
        void SetRepeatedFloat(void* pMsg, const char* fieldName, int index, float flValue) override;
        void AddFloat(void* pMsg, const char* fieldName, float flValue) override;

        double GetDouble(void* pMsg, const char* fieldName) override;
        double GetRepeatedDouble(void* pMsg, const char* fieldName, int index) override;
        void SetDouble(void* pMsg, const char* fieldName, double flValue) override;
        void SetRepeatedDouble(void* pMsg, const char* fieldName, int index, double flValue) override;
        void AddDouble(void* pMsg, const char* fieldName, double flValue) override;

        std::string GetString(void* pMsg, const char* fieldName) override;
        std::string GetRepeatedString(void* pMsg, const char* fieldName, int index) override;
        void SetString(void* pMsg, const char* fieldName, const char* pszValue) override;
        void SetRepeatedString(void* pMsg, const char* fieldName, int index, const char* pszValue) override;
        void AddString(void* pMsg, const char* fieldName, const char* pszValue) override;

        Vector2D GetVector2D(void* pMsg, const char* fieldName) override;
        Vector2D GetRepeatedVector2D(void* pMsg, const char* fieldName, int index) override;
        void SetVector2D(void* pMsg, const char* fieldName, Vector2D vecValue) override;
        void SetRepeatedVector2D(void* pMsg, const char* fieldName, int index, Vector2D vecValue) override;
        void AddVector2D(void* pMsg, const char* fieldName, Vector2D vecValue) override;

        Vector GetVector(void* pMsg, const char* fieldName) override;
        Vector GetRepeatedVector(void* pMsg, const char* fieldName, int index) override;
        void SetVector(void* pMsg, const char* fieldName, Vector vecValue) override;
        void SetRepeatedVector(void* pMsg, const char* fieldName, int index, Vector vecValue) override;
        void AddVector(void* pMsg, const char* fieldName, Vector vecValue) override;

        Color GetColor(void* pMsg, const char* fieldName) override;
        Color GetRepeatedColor(void* pMsg, const char* fieldName, int index) override;
        void SetColor(void* pMsg, const char* fieldName, Color clrValue) override;
        void SetRepeatedColor(void* pMsg, const char* fieldName, int index, Color clrValue) override;
        void AddColor(void* pMsg, const char* fieldName, Color clrValue) override;

        QAngle GetQAngle(void* pMsg, const char* fieldName) override;
        QAngle GetRepeatedQAngle(void* pMsg, const char* fieldName, int index) override;
        void SetQAngle(void* pMsg, const char* fieldName, QAngle angValue) override;
        void SetRepeatedQAngle(void* pMsg, const char* fieldName, int index, QAngle angValue) override;
        void AddQAngle(void* pMsg, const char* fieldName, QAngle angValue) override;

        int GetBytes(uint8_t* pOut, void* pMsg, const char* fieldName) override;
        int GetRepeatedBytes(uint8_t* pOut, void* pMsg, const char* fieldName, int index) override;
        void SetBytes(void* pMsg, const char* fieldName, const char* pszValue, int nValueLength) override;
        void SetRepeatedBytes(void* pMsg, const char* fieldName, int index, const char* pszValue, int nValueLength) override;
        void AddBytes(void* pMsg, const char* fieldName, const char* pszValue, int nValueLength) override;

        void* GetNestedMessage(void* pMsg, const char* fieldName) override;
        void* GetRepeatedNestedMessage(void* pMsg, const char* fieldName, int index) override;
        void* AddNestedMessage(void* pMsg, const char* fieldName) override;

        int GetRepeatedFieldSize(void* pMsg, const char* fieldName) override;
        void ClearRepeatedField(void* pMsg, const char* fieldName) override;
        void Clear(void* pMsg) override;

        void SendMessage(void* pMsg, int nMsgid, CPlayerSlot slot) override;
        bool SendMessageToClient(void* pMsg, CPlayerSlot slot, bool bReliable);
        void SendMessageToPlayers(void* pMsg, int nMsgid, uint64_t nPlayermask) override;


        Source2ModNetMessageHookId HookServerMessage(NetMessageServerHook handler) override { const PluginId owner = PluginId(0); return HookServerMessage(owner, std::move(handler)); }
        bool UnhookServerMessage(const NetMessageServerHook& handler) override { return UnhookServerMessage(PluginId(0), handler); }
        bool UnhookServerMessage(Source2ModNetMessageHookId nId) override { return m_serverHooks.RemoveId(nId); }
        Source2ModNetMessageHookId HookClientMessage(NetMessageClientHook handler) override { const PluginId owner = PluginId(0); return HookClientMessage(owner, std::move(handler)); }
        bool UnhookClientMessage(const NetMessageClientHook& handler) override { return UnhookClientMessage(PluginId(0), handler); }
        bool UnhookClientMessage(Source2ModNetMessageHookId nId) override { return m_clientHooks.RemoveId(nId); }
        Source2ModNetMessageHookId HookServerInternalMessage(NetMessageClientHook handler) override { const PluginId owner = PluginId(0); return HookServerInternalMessage(owner, std::move(handler)); }
        bool UnhookServerInternalMessage(const NetMessageClientHook& handler) override { return UnhookServerInternalMessage(PluginId(0), handler); }
        bool UnhookServerInternalMessage(Source2ModNetMessageHookId nId) override { return m_serverInternalHooks.RemoveId(nId); }

        // The same with the owner spelled out: what the calls above resolve
        // to, and what the core itself calls.
        Source2ModNetMessageHookId HookServerMessage(PluginId nOwner, NetMessageServerHook handler);
        bool UnhookServerMessage(PluginId nOwner, const NetMessageServerHook& handler);
        Source2ModNetMessageHookId HookClientMessage(PluginId nOwner, NetMessageClientHook handler);
        bool UnhookClientMessage(PluginId nOwner, const NetMessageClientHook& handler);
        Source2ModNetMessageHookId HookServerInternalMessage(PluginId nOwner, NetMessageClientHook handler);
        bool UnhookServerInternalMessage(PluginId nOwner, const NetMessageClientHook& handler);
        // Any of the three kinds -- the script side, which checks the kind itself.
        bool UnhookNetMessage(Source2ModHookId nId);

        // Called when a plugin unloads, like every other plugin-owned registry.
        void RemoveAllForPlugin(PluginId nId) override;

    public:

        hookid::HookList<NetMessageServerHook> m_serverHooks;
        hookid::HookList<NetMessageClientHook> m_clientHooks;
        hookid::HookList<NetMessageClientHook> m_serverInternalHooks;
    };

    extern NetworkMessagesManager networkMessagesManager;

    Action DispatchServerHook(uint64_t* pClients, int nMessageid, CNetMessage* pNetmsg);
    Action DispatchClientHook(CPlayerSlot slot, int nMessageid, CNetMessage* pNetmsg);
    Action DispatchServerInternalHook(CPlayerSlot slot, int nMessageid, CNetMessage* pNetmsg);
}
