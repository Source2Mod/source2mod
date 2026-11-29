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
 * Command text to players (ISource2ModTargeting). See targeting.h.
 */
#include "core/game/targeting.h"

#include "core/game/clients.h"
#include "core/hooks/hookid.h"
#include "core/game/permissions.h"
#include "core/game/raytrace.h"
#include "core/runtime/shared.h"

#include <interfaces/interfaces.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace targeting
{
    TargetingManager targetingManager;

    namespace
    {
        bool EqualNoCase(const std::string& a, const std::string& b)
        {
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
                [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
        }

        bool ContainsNoCase(const std::string& strText, const std::string& strPart)
        {
            auto it = std::search(strText.begin(), strText.end(), strPart.begin(), strPart.end(),
                [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
            return it != strText.end();
        }

        CCSPlayerController* PlayerAt(int iSlot)
        {
            return clients::ClientsManager::Connected(CPlayerSlot(iSlot));
        }

        std::string NameOf(CCSPlayerController* pPlayer)
        {
            const char* name = pPlayer ? pPlayer->m_iszPlayerName() : nullptr;
            return name ? name : "";
        }

        int UserIdOf(int iSlot)
        {
            return g_pEngineServer ? g_pEngineServer->GetPlayerUserId(CPlayerSlot(iSlot)).Get() : -1;
        }

        bool IsAlive(CCSPlayerController* pPlayer)
        {
            return pPlayer && pPlayer->m_bPawnIsAlive();
        }

        /// The player under the caller's crosshair, or -1.
        int AimTarget(CPlayerSlot caller)
        {
            CCSPlayerController* player = PlayerAt(caller.Get());
            CCSPlayerPawn* pawn = player ? player->GetPlayerPawn() : nullptr;
            if (!pawn)
                return -1;
            TraceOptions options;
            options.InteractsWith = MASK_SHOT;
            const TraceResult tr = raytrace::rayTrace.TraceShape(pawn->GetEyePosition(), pawn->GetEyeAngles(), pawn, &options);
            auto* hit = static_cast<CBaseEntity*>(tr.HitEntity());
            if (!hit)
                return -1;
            for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
            {
                CCSPlayerController* other = PlayerAt(slot);
                if (other && slot != caller.Get() && other->GetPlayerPawn() == hit)
                    return slot;
            }
            return -1;
        }

        struct Pattern
        {
            const char* name;    // without the @
            const char* phrase;  // in common.phrases
        };

        constexpr Pattern kPatterns[] = {
            { "all", "all players" },
            { "t", "all terrorists" },
            { "ct", "all counter-terrorists" },
            { "spec", "all spectators" },
            { "alive", "all alive players" },
            { "dead", "all dead players" },
            { "bots", "all bots" },
            { "humans", "all humans" },
            { "!me", "all but yourself" },
        };

        /// Whether a slot belongs to a built-in multi-player pattern.
        bool InPattern(const std::string& strName, int iSlot, CCSPlayerController* pPlayer, CPlayerSlot caller)
        {
            if (strName == "all")
                return true;
            if (strName == "t")
                return pPlayer->m_iTeamNum() == CS_TEAM_T;
            if (strName == "ct")
                return pPlayer->m_iTeamNum() == CS_TEAM_CT;
            if (strName == "spec")
                return pPlayer->m_iTeamNum() == CS_TEAM_SPECTATOR;
            if (strName == "alive")
                return IsAlive(pPlayer);
            if (strName == "dead")
                return !IsAlive(pPlayer);
            if (strName == "bots")
                return pPlayer->IsBot();
            if (strName == "humans")
                return !pPlayer->IsBot();
            if (strName == "!me")
                return iSlot != caller.Get();
            return false;
        }

        /// Applies the filters to one candidate: 1 = keep, <= 0 an error for a lone target.
        int Check(int iSlot, CPlayerSlot caller, int iFlags)
        {
            CCSPlayerController* player = PlayerAt(iSlot);
            if (!player)
                return SOURCE2MOD_TARGET_NONE;
            if (!(iFlags & SOURCE2MOD_TARGET_CONNECTED) && player->m_iConnected() != PlayerConnectedState::Connected)
                return SOURCE2MOD_TARGET_NOT_IN_GAME;
            if ((iFlags & SOURCE2MOD_TARGET_NO_BOTS) && player->IsBot())
                return SOURCE2MOD_TARGET_NOT_HUMAN;
            if ((iFlags & SOURCE2MOD_TARGET_ALIVE) && !IsAlive(player))
                return SOURCE2MOD_TARGET_NOT_ALIVE;
            if ((iFlags & SOURCE2MOD_TARGET_DEAD) && IsAlive(player))
                return SOURCE2MOD_TARGET_NOT_DEAD;
            if (!(iFlags & SOURCE2MOD_TARGET_NO_IMMUNITY) && caller.Get() >= 0 && iSlot != caller.Get()
                && !permissions::permissionsManager.CanTarget(caller, CPlayerSlot(iSlot)))
                return SOURCE2MOD_TARGET_IMMUNE;
            return 1;
        }

        /// One named player through the filters.
        int Single(int iSlot, CPlayerSlot caller, int iFlags, std::vector<CPlayerSlot>& targets, Source2ModTargetName* pName)
        {
            const int result = Check(iSlot, caller, iFlags);
            if (result <= 0)
                return result;
            targets.push_back(CPlayerSlot(iSlot));
            if (pName)
            {
                pName->text = NameOf(PlayerAt(iSlot));
                pName->isPhrase = false;
            }
            return 1;
        }
    }

    int TargetingManager::ProcessTargetString(const char* pszPattern, CPlayerSlot caller, int iFlags,
                                              std::vector<CPlayerSlot>& targets, Source2ModTargetName* pName)
    {
        targets.clear();
        const std::string text = pszPattern ? pszPattern : "";
        if (text.empty())
            return SOURCE2MOD_TARGET_NONE;

        // @ patterns
        if (text[0] == '@')
        {
            const std::string what = text.substr(1);
            if (what == "me")
                return caller.Get() >= 0 ? Single(caller.Get(), caller, iFlags | SOURCE2MOD_TARGET_NO_IMMUNITY, targets, pName) : SOURCE2MOD_TARGET_NONE;
            if (what == "aim")
            {
                const int slot = caller.Get() >= 0 ? AimTarget(caller) : -1;
                return slot >= 0 ? Single(slot, caller, iFlags, targets, pName) : SOURCE2MOD_TARGET_NONE;
            }

            const Pattern* builtin = nullptr;
            for (const Pattern& p : kPatterns)
            {
                if (EqualNoCase(what, p.name))
                    builtin = &p;
            }
            const Filter* custom = nullptr;
            for (const Filter& f : m_filters)
            {
                if (EqualNoCase(what, f.name))
                    custom = &f;
            }
            if (!builtin && !custom)
                return SOURCE2MOD_TARGET_NONE;
            if (iFlags & SOURCE2MOD_TARGET_NO_MULTI)
                return SOURCE2MOD_TARGET_AMBIGUOUS;

            std::vector<CPlayerSlot> candidates;
            if (builtin)
            {
                const std::string lower = builtin->name;
                for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
                {
                    CCSPlayerController* player = PlayerAt(slot);
                    if (player && InPattern(lower, slot, player, caller))
                        candidates.push_back(CPlayerSlot(slot));
                }
            }
            else
            {
                // The filter runs plugin code; a copy, since it may remove filters.
                const Source2ModTargetFilter filter = custom->filter;
                const std::string phrase = custom->phrase;
                const bool isPhrase = custom->phraseIsTranslation;
                if (!filter(caller, candidates))
                    candidates.clear();
                if (pName)
                {
                    pName->text = phrase;
                    pName->isPhrase = isPhrase;
                }
                std::sort(candidates.begin(), candidates.end(), [](CPlayerSlot a, CPlayerSlot b) { return a.Get() < b.Get(); });
                candidates.erase(std::unique(candidates.begin(), candidates.end(), [](CPlayerSlot a, CPlayerSlot b) { return a.Get() == b.Get(); }), candidates.end());
            }

            for (CPlayerSlot slot : candidates)
            {
                if (Check(slot.Get(), caller, iFlags) > 0)
                    targets.push_back(slot);
            }
            if (builtin && pName)
            {
                pName->text = builtin->phrase;
                pName->isPhrase = true;
            }
            return targets.empty() ? SOURCE2MOD_TARGET_EMPTY_FILTER : static_cast<int>(targets.size());
        }

        // #userid, #SteamID, #exact name
        if (text[0] == '#' && text.size() > 1)
        {
            const std::string rest = text.substr(1);
            char* end = nullptr;
            const long userid = std::strtol(rest.c_str(), &end, 10);
            if (end && !*end)
            {
                for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
                {
                    if (PlayerAt(slot) && UserIdOf(slot) == userid)
                        return Single(slot, caller, iFlags, targets, pName);
                }
            }
            if (const uint64_t steamId = clients::ClientsManager::ParseSteamId(rest.c_str()))
            {
                for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
                {
                    CCSPlayerController* player = PlayerAt(slot);
                    if (player && !player->IsBot() && player->m_steamID() == steamId)
                        return Single(slot, caller, iFlags, targets, pName);
                }
                return SOURCE2MOD_TARGET_NONE;
            }
            for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
            {
                if (PlayerAt(slot) && NameOf(PlayerAt(slot)) == rest)
                    return Single(slot, caller, iFlags, targets, pName);
            }
            return SOURCE2MOD_TARGET_NONE;
        }

        // A bare SteamID
        if (const uint64_t steamId = clients::ClientsManager::ParseSteamId(text.c_str()))
        {
            for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
            {
                CCSPlayerController* player = PlayerAt(slot);
                if (player && !player->IsBot() && player->m_steamID() == steamId)
                    return Single(slot, caller, iFlags, targets, pName);
            }
        }

        // Part of a name: an exact (case-insensitive) match wins.
        std::vector<int> partial;
        for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
        {
            CCSPlayerController* player = PlayerAt(slot);
            if (!player)
                continue;
            const std::string playerName = NameOf(player);
            if (EqualNoCase(playerName, text))
                return Single(slot, caller, iFlags, targets, pName);
            if (ContainsNoCase(playerName, text))
                partial.push_back(slot);
        }
        if (partial.empty())
            return SOURCE2MOD_TARGET_NONE;
        if (partial.size() > 1)
            return SOURCE2MOD_TARGET_AMBIGUOUS;
        return Single(partial[0], caller, iFlags, targets, pName);
    }

    int TargetingManager::FindTarget(const char* pszPattern, CPlayerSlot caller, int iFlags, CPlayerSlot& target)
    {
        std::vector<CPlayerSlot> targets;
        const int result = ProcessTargetString(pszPattern, caller, iFlags | SOURCE2MOD_TARGET_NO_MULTI, targets);
        if (result == 1)
            target = targets[0];
        return result;
    }

    const char* TargetingManager::GetTargetErrorPhrase(int iError)
    {
        switch (iError)
        {
        case SOURCE2MOD_TARGET_NOT_ALIVE: return "Target must be alive";
        case SOURCE2MOD_TARGET_NOT_DEAD: return "Target must be dead";
        case SOURCE2MOD_TARGET_NOT_IN_GAME: return "Target is not in game";
        case SOURCE2MOD_TARGET_IMMUNE: return "Unable to target";
        case SOURCE2MOD_TARGET_EMPTY_FILTER: return "No matching clients";
        case SOURCE2MOD_TARGET_NOT_HUMAN: return "Cannot target bot";
        case SOURCE2MOD_TARGET_AMBIGUOUS: return "More than one client matched";
        default: return "No matching client";
        }
    }

    const char* TargetingManager::GetTargetErrorText(int iError)
    {
        switch (iError)
        {
        case SOURCE2MOD_TARGET_NOT_ALIVE: return "This command can only be used on alive players.";
        case SOURCE2MOD_TARGET_NOT_DEAD: return "This command can only be used on dead players.";
        case SOURCE2MOD_TARGET_NOT_IN_GAME: return "The given player is not fully in-game yet.";
        case SOURCE2MOD_TARGET_IMMUNE: return "You cannot target this player.";
        case SOURCE2MOD_TARGET_EMPTY_FILTER: return "No matching clients were found.";
        case SOURCE2MOD_TARGET_NOT_HUMAN: return "This command cannot target bots.";
        case SOURCE2MOD_TARGET_AMBIGUOUS: return "More than one client matched the given pattern.";
        default: return "No matching client was found.";
        }
    }

    Source2ModTargetFilterId TargetingManager::AddTargetFilter(const char* pszName, Source2ModTargetFilter filter, const char* pszPhrase, bool bPhraseIsTranslation)
    {
        const PluginId owner = PluginId(0);
        return AddTargetFilterFor(owner, pszName, std::move(filter), pszPhrase, bPhraseIsTranslation);
    }

    Source2ModHookId TargetingManager::AddTargetFilterFor(PluginId iOwner, const char* pszName, Source2ModTargetFilter filter, const char* pszPhrase, bool bPhraseIsTranslation)
    {
        if (!pszName || !filter)
            return 0;
        std::string bare = pszName[0] == '@' ? pszName + 1 : pszName;
        if (bare.empty() || bare == "me" || bare == "aim")
            return 0;
        for (const Pattern& p : kPatterns)
        {
            if (EqualNoCase(bare, p.name))
                return 0;
        }
        for (const Filter& f : m_filters)
        {
            if (EqualNoCase(bare, f.name))
                return 0;
        }
        const Source2ModHookId id = hookid::Next();
        m_filters.push_back({ iOwner, id, std::move(bare), pszPhrase ? pszPhrase : "", bPhraseIsTranslation, std::move(filter) });
        return id;
    }

    bool TargetingManager::RemoveTargetFilter(Source2ModTargetFilterId iId)
    {
        const auto before = m_filters.size();
        std::erase_if(m_filters, [iId](const Filter& f) { return f.id == iId; });
        return m_filters.size() != before;
    }

    void TargetingManager::RemoveAllForPlugin(PluginId iId)
    {
        std::erase_if(m_filters, [iId](const Filter& f) { return f.owner == iId; });
    }
}
