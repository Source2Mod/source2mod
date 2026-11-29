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
#include "core/hooks/virtualhooks.h"

#include <igameevents.h>
#include <source2mod/ISource2ModEvents.h>
#include <source2mod/ISource2ModPlugin.h>

#include <functional>

class IGameEvent;

namespace events {
    struct EventEntry
    {
        PluginId owner;
        GameEventHandler handler;
        bool post;
        Source2ModHookId id;
    };

    class EventListener : public IGameEventListener2
    {
        void FireGameEvent(IGameEvent* pEvent) override;
    };

    class EventManager : public ISource2ModEvents, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Events; }
        void Shutdown() override;


        Source2ModEventHookId HookGameEvent(const char* pszName, GameEventHandler handler, bool bPost) override { const PluginId owner = PluginId(0); return HookGameEvent(owner, pszName, std::move(handler), bPost); }
        bool UnhookGameEvent(const char* pszName, const GameEventHandler& handler, bool bPost) override { return UnhookGameEvent(PluginId(0), pszName, handler, bPost); }
        bool UnhookGameEvent(Source2ModEventHookId iId) override { return Unhook(iId); }
        void FireEventToClient(CPlayerSlot slot, IGameEvent* pEvent) override;

        int GetEventCount() override;
        const char* GetEventName(int iEventId) override;
        int GetEventID(const char* pszName) override;
        int GetEventListenerCount(const char* pszName, Source2ModEventListenerType eType) override;
        bool IsClientListening(CPlayerSlot slot, const char* pszName) override;
        const char* GetEventFile(const char* pszName) override;
        bool IsEventLocal(const char* pszName) override;
        bool IsEventReliable(const char* pszName) override;

        // The same with the owner spelled out: what the calls above resolve
        // to, and what the core itself calls.
        Source2ModEventHookId HookGameEvent(PluginId iOwner, const char* pszName, GameEventHandler handler, bool bPost);
        bool UnhookGameEvent(PluginId iOwner, const char* pszName, const GameEventHandler& handler, bool bPost);
        bool Unhook(Source2ModHookId iId);
    public:
        void RemoveAllForPlugin(PluginId iId) override;
    };

    extern EventManager eventManager;

    // Adds Source2Mod's listener to every hooked event that lost it. Called
    // after each LoadEventsFromFile: an event a file defines again starts
    // with no listeners, and the game only creates an event (CreateEvent
    // without bForce) that somebody listens to.
    void InitEvents();
    void DestructEvents();

    bool DispatchGameEvent(IGameEvent *pEvent, bool bPost, bool &bDontBroadcast);
}
