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

#include <source2mod/ISource2ModConVars.h>

#include <vector>

namespace convars {
    struct ConVarChangeEntry
    {
        PluginId owner;
        ConVarChangeHandler handler;
        Source2ModHookId id;
    };

    class ConVarsManager final : public ISource2ModConVars, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::ConVars; }

        uint16 GetConvarAccessIndexByName(const char* pszName) override;
        ConVarRefAbstract GetConvarRef(uint16 uAccessIndex) override;

        const char* GetName(uint16 uAccessIndex) override;
        const char* GetHelpText(uint16 uAccessIndex) override;

        EConVarType GetType(uint16 uAccessIndex) override;

        uint64 GetFlags(uint16 uAccessIndex) override;
        void SetFlags(uint16 uAccessIndex, uint64 uFlags) override;

        void* GetValueAddress(uint16 uAccessIndex, CSplitScreenSlot slot) override;

        const char* GetString(uint16 uAccessIndex, CSplitScreenSlot slot) override;
        void SetString(uint16 uAccessIndex, const char* pszValue, CSplitScreenSlot slot) override;

        bool GetBool(uint16 uAccessIndex, CSplitScreenSlot slot) override;
        int32 GetInt(uint16 uAccessIndex, CSplitScreenSlot slot) override;
        float GetFloat(uint16 uAccessIndex, CSplitScreenSlot slot) override;
        double GetDouble(uint16 uAccessIndex, CSplitScreenSlot slot) override;

        void SetBool(uint16 uAccessIndex, bool bValue, CSplitScreenSlot slot) override;
        void SetInt(uint16 uAccessIndex, int32 iValue, CSplitScreenSlot slot) override;
        void SetFloat(uint16 uAccessIndex, float flValue, CSplitScreenSlot slot) override;
        void SetDouble(uint16 uAccessIndex, double flValue, CSplitScreenSlot slot) override;

        Vector2D GetVector2(uint16 uAccessIndex, CSplitScreenSlot slot) override;
        Vector GetVector3(uint16 uAccessIndex, CSplitScreenSlot slot) override;
        Vector4D GetVector4(uint16 uAccessIndex, CSplitScreenSlot slot) override;
        QAngle GetQAngle(uint16 uAccessIndex, CSplitScreenSlot slot) override;
        Color GetColor(uint16 uAccessIndex, CSplitScreenSlot slot) override;

        void SetVector2(uint16 uAccessIndex, const Vector2D& vecValue, CSplitScreenSlot slot) override;
        void SetVector3(uint16 uAccessIndex, const Vector& vecValue, CSplitScreenSlot slot) override;
        void SetVector4(uint16 uAccessIndex, const Vector4D& vecValue, CSplitScreenSlot slot) override;
        void SetQAngle(uint16 uAccessIndex, const QAngle& angValue, CSplitScreenSlot slot) override;
        void SetColor(uint16 uAccessIndex, const Color& clrValue, CSplitScreenSlot slot) override;

        void GetValue(uint16 uAccessIndex, void* pOutValue, CSplitScreenSlot slot) override;
        void SetValue(uint16 uAccessIndex, const void* pValue, CSplitScreenSlot slot) override;

        uint16 CreateConVar(const char* name, EConVarType eType, const char* help, uint64 flags,
                            bool hasMin, bool hasMax,
                            void* defaultValue, const void* minValue, const void* maxValue) override;

        void DeleteConVar(uint16 uAccessIndex) override;

        void TrackConVar(ConVarRefAbstract* pRef) override { return TrackConVar(PluginId(0), pRef); }
        void TrackConVar(PluginId iOwner, ConVarRefAbstract* pRef);
        void TrackConCommand(ConCommandRef* pRef) override { return TrackConCommand(PluginId(0), pRef); }
        void TrackConCommand(PluginId iOwner, ConCommandRef* pRef);

        int QueryClientConVar(CPlayerSlot slot, const char* pszName, ClientConVarQueryCallback callback) override;
        bool ReplicateConVar(CPlayerSlot slot, const char* pszName, const char* pszValue) override;

        Source2ModConVarHookId HookConVarChange(ConVarChangeHandler handler) override { const PluginId owner = PluginId(0); return HookConVarChange(owner, std::move(handler)); }
        bool UnhookConVarChange(const ConVarChangeHandler& handler) override { return UnhookConVarChange(PluginId(0), handler); }
        bool UnhookConVarChange(Source2ModConVarHookId iId) override { return UnhookConVarChangeId(iId); }

        // The same with the owner spelled out: what the calls above resolve
        // to, and what the core itself calls.
        Source2ModConVarHookId HookConVarChange(PluginId iOwner, ConVarChangeHandler handler);
        bool UnhookConVarChange(PluginId iOwner, const ConVarChangeHandler& handler);
        bool UnhookConVarChangeId(Source2ModHookId iId);

    public:
        void UnlockConVars();

        // Called from the one engine-level callback the manager installs.
        void DispatchConVarChange(ConVarRefAbstract* pRef, CSplitScreenSlot slot,
                                  const char* pszNewValue, const char* pszOldValue);

        // A handler is a std::function holding code inside the plugin's library,
        // so it cannot outlive it.
        void RemoveAllForPlugin(PluginId iId) override;
        void Shutdown() override;

    private:
        void EnsureGlobalCallbackInstalled();
        static bool ReleaseConVarName(const char* pszName, uint16 uAccessIndex);
        void RemoveGlobalCallbackIfIdle();

        std::vector<ConVarChangeEntry> m_changeHandlers;
        bool m_bGlobalCallbackInstalled = false;

        // The plugins' own ConVars and ConCommands (SOURCE2MOD_SAVEVARS): a copy
        // to take them out by (a plugin's ConVar_Unregister invalidates its own
        // refs, not these), and the plugin's ref, invalidated once its slot is
        // gone.
        struct PluginConVar
        {
            PluginId owner;
            ConVarRefAbstract copy;
            ConVarRefAbstract* plugin;
        };
        struct PluginConCommand
        {
            PluginId owner;
            ConCommandRef copy;
            ConCommandRef* plugin;
        };
        std::vector<PluginConVar> m_pluginConVars;
        std::vector<PluginConCommand> m_pluginConCommands;

        inline ConVarRefAbstract GetRef(uint16 uIdx)
        {
            return ConVarRefAbstract(uIdx);
        }
    };

    extern ConVarsManager convarsManager;
}
