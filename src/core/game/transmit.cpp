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
#include "core/game/transmit.h"

#include "core/plugins/pluginapi.h"
#include "core/runtime/shared.h"
#include "utils/log.h"

#include <entity2/entityinstance.h>
#include <entity2/entitysystem.h>
#include <source2mod/sdk/schema/classes/CCSObserverPawn.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>
#include <tier0/tier0_strtools.h>

#include <algorithm>

namespace transmit
{
    TransmitManager transmitManager;

    /* =========================
    Helpers
    ========================= */

    namespace
    {
        bool IsValidIndex(int iIndex)
        {
            return iIndex > 0 && iIndex < MAX_EDICTS;
        }

        bool IsValidSlot(int iSlot)
        {
            return iSlot >= 0 && iSlot < ABSOLUTE_PLAYER_LIMIT;
        }

        int MaxClients()
        {
            CGlobalVars* globals = pluginApi.GetGlobalVars();
            // Spelled out: <windows.h> has a min() macro.
            if (!globals)
                return 0;
            return globals->maxClients < ABSOLUTE_PLAYER_LIMIT ? globals->maxClients : ABSOLUTE_PLAYER_LIMIT;
        }

        int IndexOf(CEntityInstance* pEntity)
        {
            return pEntity ? pEntity->GetEntityIndex().Get() : -1;
        }

        /// The player pawns are what a hooked controller stands for; hooking
        /// one directly would only fight that.
        bool IsPawn(CEntityInstance* pEntity)
        {
            const char* classname = pEntity->GetClassname();
            return classname && (!V_strcmp(classname, "player") || !V_strcmp(classname, "observer"));
        }

        /// Both bits at once: out of the transmit set, onto the list of
        /// entities the client keeps a record of. Just clearing the first one
        /// makes the client forget the entity, and it then crashes with
        /// "missing client entity" when the entity is sent again.
        void Block(CCheckTransmitInfo* pInfo, int iIndex)
        {
            pInfo->m_pTransmitEntity->Clear(iIndex);
            pInfo->m_pNonTransmitEntity->Set(iIndex);
        }
    }

    /* =========================
    TransmitInfoView
    ========================= */

    bool TransmitInfoView::IsTransmitting(int iEntityIndex) const
    {
        return IsValidIndex(iEntityIndex) && m_pInfo->m_pTransmitEntity->IsBitSet(iEntityIndex);
    }

    void TransmitInfoView::BlockTransmit(int iEntityIndex)
    {
        if (IsValidIndex(iEntityIndex))
            Block(m_pInfo, iEntityIndex);
    }

    void TransmitInfoView::BlockTransmit(CEntityInstance* pEntity)
    {
        BlockTransmit(IndexOf(pEntity));
    }

    void TransmitInfoView::AllowTransmit(int iEntityIndex)
    {
        if (IsValidIndex(iEntityIndex))
            m_pInfo->m_pTransmitEntity->Set(iEntityIndex);
    }

    void TransmitInfoView::AllowTransmit(CEntityInstance* pEntity)
    {
        AllowTransmit(IndexOf(pEntity));
    }

    /* =========================
    EntityHook
    ========================= */

    void EntityHook::SetVisible(int iSlot, bool bVisible, int iChannel)
    {
        uint8_t mask;
        if (iChannel == TRANSMIT_CHANNEL_ALL)
            mask = uint8_t((1u << TRANSMIT_MAX_CHANNELS) - 1);
        else
            mask = uint8_t(1u << std::clamp(iChannel, 0, TRANSMIT_MAX_CHANNELS - 1));

        if (bVisible)
        {
            hidden[iSlot] &= uint8_t(~mask);
            shown[iSlot] = true;
        }
        else
        {
            hidden[iSlot] |= mask;
        }
    }

    /* =========================
    Lookup
    ========================= */

    EntityHook* TransmitManager::FindByIndex(int iIndex)
    {
        if (!IsValidIndex(iIndex))
            return nullptr;

        EntityHook* hook = m_hooks[iIndex].get();
        if (!hook)
            return nullptr;

        // The entity the hook was made for may be gone and its index handed
        // to another one. Compare the handle rather than trust the index.
        CGameEntitySystem* pEntitySystem = pluginApi.GetEntitySystem();
        CEntityInstance* live = pEntitySystem ? pEntitySystem->GetEntityInstance(CEntityIndex(iIndex)) : nullptr;
        if (!live || live->GetRefEHandle() != hook->handle)
        {
            m_hooks[iIndex].reset();
            return nullptr;
        }

        return hook;
    }

    EntityHook* TransmitManager::Find(CEntityInstance* pEntity)
    {
        if (!pEntity)
            return nullptr;

        const int index = IndexOf(pEntity);
        if (!IsValidIndex(index))
            return nullptr;

        EntityHook* hook = m_hooks[index].get();
        if (!hook)
            return nullptr;

        if (hook->handle != pEntity->GetRefEHandle())
        {
            m_hooks[index].reset();
            return nullptr;
        }

        return hook;
    }

    /* =========================
    Hooking entities
    ========================= */

    bool TransmitManager::HookEntity(PluginId iOwner, CEntityInstance* pEntity, bool bDefaultVisible)
    {
        if (!pEntity)
            return false;

        const int index = IndexOf(pEntity);
        if (!IsValidIndex(index))
        {
            FP_WARN("Transmit: entity index {} is out of range", index);
            return false;
        }

        if (IsPawn(pEntity))
        {
            FP_WARN("Transmit: hook the player's controller, not the pawn ({} at {})", pEntity->GetClassname(), index);
            return false;
        }

        if (Find(pEntity))
        {
            FP_WARN("Transmit: {} at {} is already hooked", pEntity->GetClassname(), index);
            return false;
        }

        auto hook = std::make_unique<EntityHook>();
        hook->owner = iOwner;
        hook->handle = pEntity->GetRefEHandle();
        hook->defaultVisible = bDefaultVisible;
        m_hooks[index] = std::move(hook);
        return true;
    }

    void TransmitManager::UnhookEntity(CEntityInstance* pEntity)
    {
        if (Find(pEntity))
            m_hooks[IndexOf(pEntity)].reset();
    }

    bool TransmitManager::IsEntityHooked(CEntityInstance* pEntity)
    {
        return Find(pEntity) != nullptr;
    }

    /* =========================
    Visibility
    ========================= */

    bool TransmitManager::SetVisible(CEntityInstance* pEntity, CPlayerSlot viewer, bool bVisible, int iChannel)
    {
        EntityHook* hook = Find(pEntity);
        if (!hook || !IsValidSlot(viewer.Get()))
            return false;

        hook->SetVisible(viewer.Get(), bVisible, iChannel);
        return true;
    }

    bool TransmitManager::SetVisibleToAll(CEntityInstance* pEntity, bool bVisible, int iChannel)
    {
        EntityHook* hook = Find(pEntity);
        if (!hook)
            return false;

        for (int slot = 0; slot < ABSOLUTE_PLAYER_LIMIT; slot++)
            hook->SetVisible(slot, bVisible, iChannel);

        return true;
    }

    bool TransmitManager::IsVisible(CEntityInstance* pEntity, CPlayerSlot viewer)
    {
        EntityHook* hook = Find(pEntity);
        if (!hook)
            return true;

        return IsValidSlot(viewer.Get()) && hook->IsVisible(viewer.Get());
    }

    bool TransmitManager::IsHiddenOnChannel(CEntityInstance* pEntity, CPlayerSlot viewer, int iChannel)
    {
        EntityHook* hook = Find(pEntity);
        if (!hook || !IsValidSlot(viewer.Get()))
            return false;

        if (iChannel == TRANSMIT_CHANNEL_ALL)
            return hook->hidden[viewer.Get()] != 0;

        return (hook->hidden[viewer.Get()] >> std::clamp(iChannel, 0, TRANSMIT_MAX_CHANNELS - 1)) & 1;
    }

    bool TransmitManager::SetBlockAll(CEntityInstance* pEntity, bool bBlock)
    {
        EntityHook* hook = Find(pEntity);
        if (!hook)
            return false;

        hook->blockAll = bBlock;
        return true;
    }

    bool TransmitManager::GetBlockAll(CEntityInstance* pEntity)
    {
        EntityHook* hook = Find(pEntity);
        return hook && hook->blockAll;
    }

    bool TransmitManager::SetOwner(CEntityInstance* pEntity, CEntityInstance* pOwner)
    {
        EntityHook* hook = Find(pEntity);
        if (!hook)
            return false;

        const int ownerIndex = IndexOf(pOwner);
        hook->ownerEntity = IsValidIndex(ownerIndex) ? ownerIndex : -1;
        return true;
    }

    CEntityInstance* TransmitManager::GetOwner(CEntityInstance* pEntity)
    {
        EntityHook* hook = Find(pEntity);
        CGameEntitySystem* pEntitySystem = pluginApi.GetEntitySystem();
        if (!hook || hook->ownerEntity < 0 || !pEntitySystem)
            return nullptr;

        return pEntitySystem->GetEntityInstance(CEntityIndex(hook->ownerEntity));
    }

    void TransmitManager::ResetViewer(CPlayerSlot viewer)
    {
        if (!IsValidSlot(viewer.Get()))
            return;

        for (auto& hook : m_hooks)
        {
            if (hook)
                hook->Reset(viewer.Get());
        }
    }

    /* =========================
    Hooks
    ========================= */

    Source2ModTransmitHookId TransmitManager::HookCheckTransmit(PluginId iOwner, CheckTransmitHook handler)
    {
        return m_checkHooks.Add(iOwner, std::move(handler));
    }

    bool TransmitManager::UnhookCheckTransmit(PluginId iOwner, const CheckTransmitHook& handler)
    {
        return m_checkHooks.RemoveHandler(iOwner, handler);
    }

    bool TransmitManager::UnhookCheckTransmitId(Source2ModHookId iId)
    {
        return m_checkHooks.RemoveId(iId);
    }

    /* =========================
    CheckTransmit
    ========================= */

    void TransmitManager::OnCheckTransmit(CCheckTransmitInfo** ppInfoList, int iInfoCount, const uint16_t* pEntityIndices, int iEntities)
    {
        if (iInfoCount <= 0)
            return;

        const int maxClients = MaxClients();
        CGameEntitySystem* pEntitySystem = pluginApi.GetEntitySystem();
        int viewCount = 0;

        for (int i = 0; i < iInfoCount && viewCount < ABSOLUTE_PLAYER_LIMIT; i++)
        {
            auto* info = reinterpret_cast<CCheckTransmitInfo*>(ppInfoList[i]);
            if (!info || !info->m_pTransmitEntity || !info->m_pNonTransmitEntity)
                continue;

            m_views[viewCount].m_pInfo = info;
            m_viewPtrs[viewCount] = &m_views[viewCount];
            viewCount++;

            const int viewerSlot = info->m_nPlayerSlot.Get();
            if (!IsValidSlot(viewerSlot))
                continue;

            const int viewerController = viewerSlot + 1;

            // Players. A controller's hook is applied to the pawns it drives;
            // the controller itself keeps going so the scoreboard stays whole.
            // Left alone on a full update: the client has to have seen a
            // player at least once to keep a record of them afterwards.
            if (!info->m_bFullUpdate)
            {
                for (int c = 1; c <= maxClients; c++)
                {
                    if (c == viewerController)
                        continue;

                    EntityHook* hook = FindByIndex(c);
                    if (!hook || hook->IsVisible(viewerSlot))
                        continue;

                    auto* controller = static_cast<CCSPlayerController*>(pEntitySystem->GetEntityInstance(CEntityIndex(c)));
                    if (!controller)
                        continue;

                    if (CCSPlayerPawn* pawn = controller->GetPawn())
                        Block(info, pawn->GetEntityIndex().Get());

                    if (CCSObserverPawn* observer = controller->GetObserverPawn())
                        Block(info, observer->GetEntityIndex().Get());

                    if (CCSPlayerPawn* playerPawn = controller->GetPlayerPawn())
                        Block(info, playerPawn->GetEntityIndex().Get());
                }
            }

            // Everything else, only what the engine put in this tick.
            for (int e = 0; e < iEntities; e++)
            {
                const int index = pEntityIndices[e];
                if (index <= maxClients || !info->m_pTransmitEntity->IsBitSet(index))
                    continue;

                EntityHook* hook = FindByIndex(index);
                if (!hook)
                    continue;

                if (!hook->IsVisible(viewerSlot))
                {
                    Block(info, index);
                    continue;
                }

                if (hook->ownerEntity >= 0)
                {
                    EntityHook* ownerHook = FindByIndex(hook->ownerEntity);
                    if (ownerHook && !ownerHook->IsVisible(viewerSlot))
                        Block(info, index);
                }
            }
        }

        if (viewCount == 0 || m_checkHooks.empty())
            return;

        // A handler may unhook itself; iterate a copy of the list.
        for (const CheckTransmitHook& handler : m_checkHooks.Snapshot())
            handler(m_viewPtrs.data(), viewCount, pEntityIndices, iEntities);
    }

    /* =========================
    Lifetime
    ========================= */

    void TransmitManager::OnClientDisconnect(CPlayerSlot slot)
    {
        ResetViewer(slot);
    }

    void TransmitManager::OnEntityDeleted(CEntityInstance* pEntity)
    {
        const int index = IndexOf(pEntity);
        if (!IsValidIndex(index) || !m_hooks[index])
            return;

        if (m_hooks[index]->handle == pEntity->GetRefEHandle())
            m_hooks[index].reset();
    }

    void TransmitManager::RemoveAllForPlugin(PluginId iId)
    {
        for (auto& hook : m_hooks)
        {
            if (hook && hook->owner == iId)
                hook.reset();
        }

        m_checkHooks.RemoveOwner(iId);
    }

    void TransmitManager::Clear()
    {
        for (auto& hook : m_hooks)
            hook.reset();
    }
}
