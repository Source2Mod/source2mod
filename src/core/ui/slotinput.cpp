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
#include "core/ui/slotinput.h"

#include "core/data/gameconfig.h"
#include "core/game/addresses.h"
#include "core/game/gamesystems.h"
#include "core/hooks/hooks.h"
#include "core/ui/menus.h"
#include "core/plugins/pluginapi.h"
#include "core/runtime/shared.h"
#include "core/game/sounds.h"
#include "source2mod/sdk/game/shared/usercmd.h"
#include "utils/log.h"

#include <engine2/isource2server.h>
#include <source2mod/sdk/schema/classes/CBasePlayerWeapon.h>
#include <source2mod/sdk/schema/classes/CCSGameRules.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_ItemServices.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_MovementServices.h>
#include <source2mod/sdk/schema/classes/CCSWeaponBase.h>
#include <source2mod/sdk/schema/classes/CCSWeaponBaseVData.h>
#include <source2mod/sdk/schema/classes/CPlayer_WeaponServices.h>
#include <source2mod/sdk/schemasystem_helper.h>
#include <tier0/tier0_strtools.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <khook.hpp>
#include <vector>

#if defined(__linux__)
#include <dlfcn.h>
#include <pthread.h>
#endif

namespace slotinput {
    namespace
    {
        struct KeyDef
        {
            int Key;
            const char* Classname;
            uint16_t DefIndex;      // item definition index
            const char* Subclass;   // the vdata the fake gets (m_nSubclassID)
        };

        // How the client finds the weapon for each key (CCSHudWeaponSelection):
        //   1..5 -> vdata m_GearSlot == key-1 with m_GearSlotPosition in 0..20,
        //           lowest position wins, the LAST one on a tie
        //   6..9 -> econ item definition (44 HE, 43 flash, 45 smoke, 47
        //           decoy), the first match in m_hMyWeapons
        // 6..9 are found by definition only, so their fakes carry the knife's
        // vdata: gear slot knife, where the player always has a real knife.
        // A fake alone in its gear slot makes the client's view flick on the
        // key (1, 2, 4, 5 without a real weapon there; not fixable without an
        // addon -- a second fake in the slot does not help). "4" needs the
        // econ HE vdata "44" (grenade position 0..3; the class-named
        // "weapon_hegrenade" has -1 and is never found by the slot).
        // Inject() puts 6..9 in front of the real weapons and 1..5 behind
        // them, so every key finds its fake before any real weapon.
        constexpr KeyDef kKeys[] = {
            { 1, "weapon_ak47",          7, "weapon_ak47" },
            // Any pistol does (gear slot 1); the client plays the fake's draw
            // sound when it predicts the switch, and the Glock's is loud.
            { 2, "weapon_p250",         36, "weapon_p250" },
            { 3, "weapon_knife",        42, "weapon_knife" },
            { 6, "weapon_hegrenade",    44, "weapon_knife" },
            { 4, "weapon_hegrenade",    44, "44" },
            { 5, "weapon_c4",           49, "weapon_c4" },
            { 7, "weapon_flashbang",    43, "weapon_knife" },
            { 8, "weapon_smokegrenade", 45, "weapon_knife" },
            { 9, "weapon_decoy",        47, "weapon_knife" },
            // Decoys, one per gear slot: the mouse wheel is not a menu key.
            // invnext/invprev walk m_hMyWeapons by gear slot and position and
            // on a tie take the FIRST, the keys 1..5 the LAST -- so a fake at
            // the very front catches the wheel and the key's fake at the end
            // still gets the key. Without them the wheel landed on 7, 8 or 9
            // (front of the knife slot) and turned the page. Selecting one
            // is a wheel step, see WheelTarget. The grenade's definition is
            // not 44: key 6 finds its fake by that.
            { 10, "weapon_ak47",        7, "weapon_ak47" },
            { 11, "weapon_p250",        36, "weapon_p250" },
            { 12, "weapon_knife",       42, "weapon_knife" },
            { 13, "weapon_molotov",     46, "44" },
            { 14, "weapon_c4",          49, "weapon_c4" },
        };

        constexpr int kMaxKey = 9;

        struct Fake
        {
            int Key;
            CHandle<CBasePlayerWeapon> Weapon;
            // Snapshots its owner has been sent it in; after a couple it is
            // kept dormant on the owner's client (see BlockForViewer).
            int Sent = 0;
            // Owned by its pawn for the round restart's map cleanup only.
            bool CleanupOwned = false;
        };

        // Sent this many times to its owner, a fake is not transmitted to
        // them any more: the client keeps it dormant.
        constexpr int kSendsBeforeDormant = 3;

        struct Session
        {
            bool Active = false;
            CHandle<CCSPlayerPawn> Pawn;
            std::vector<Fake> Fakes;
            bool Injected = false;
            // Keys whose fake could not be created -- not retried every frame.
            uint32_t FailedKeys = 0;
            // What the open menu page does something with (bit = key).
            uint32_t MenuKeys = 0;
            // The injected m_hMyWeapons the client was last told about.
            uint64_t SentSignature = 0;
            // Frames left before the fakes go; while > 0 they are owned and
            // still injected, so the client sees them owned once.
            int Handover = 0;
        };

        enum class KeySource : uint8_t
        {
            Unknown,
            SlotOnly,       // plain slotN: take it right away
            CommandBound,   // "slotN;N": the command does it, the slot is ignored
        };

        // Per connected player, kept across menus.
        struct Learned
        {
            CHandle<CCSPlayerController> Owner;
            KeySource Source[kMaxKey + 1] = {};
            int CommandTick[kMaxKey + 1] = {};
            // An "N" command that did something in the open menu. "slotN;N"
            // sends the command first and the slot's weapon switch a tick
            // later -- by then the menu may have moved on or closed, so the
            // switch is matched against this instead.
            int MenuCommandTick[kMaxKey + 1] = {};
            int SlotDeliveredTick[kMaxKey + 1] = {};
        };

        struct PendingKey
        {
            int Slot;
            int Key;
            int DeliverTick;
        };

        Session g_Sessions[ABSOLUTE_PLAYER_LIMIT];
        Learned g_Learned[ABSOLUTE_PLAYER_LIMIT];
        // Players who asked for no fakes: their menus take "N" commands only.
        bool g_KeyWeaponsOff[ABSOLUTE_PLAYER_LIMIT];
        std::vector<PendingKey> g_Pending;
        bool g_bAnyInjected = false;
        bool g_bCleanupOwned = false;
        Source2ModHookId g_RunCommandHook = 0;
        Source2ModHookId g_CanAcquireHook = 0;

        int TickCount()
        {
            const CGlobalVars* globals = pluginApi.GetGlobalVars();
            return globals ? globals->tickcount : 0;
        }

        // How long a slot key and the "N" command of the same press may lie
        // apart: both leave the client in the same frame. 150 ms at 64 tick.
        constexpr int kWindowTicks = 10;

        Learned& LearnedFor(int iSlot, CCSPlayerController* pPlayer)
        {
            Learned& learned = g_Learned[iSlot];
            CHandle<CCSPlayerController> handle(pPlayer);
            if (learned.Owner != handle)
            {
                learned = Learned{};
                learned.Owner = handle;
            }
            return learned;
        }

        // NetworkStateChanged for the whole of m_hMyWeapons: its size AND every
        // element. The plain field NSC (array index -1) only sends the size,
        // so a list that kept its length but changed its contents (page 1 with
        // fake 8, page 2 with fake 7) stayed on the client as it was.
        void MarkListChanged(CPlayer_WeaponServices* pWs)
        {
            static const int16_t chainOffset = schema::FindChainOffset("CPlayer_WeaponServices");
            static const int32_t fieldOffset = schema::GetServerOffset("CPlayer_WeaponServices", "m_hMyWeapons");

            if (chainOffset == 0 || fieldOffset < 0)
            {
                pWs->m_hMyWeapons.NetworkStateChanged();
                return;
            }

            auto* chainer = reinterpret_cast<CNetworkVarChainer*>(reinterpret_cast<uintptr_t>(pWs) + chainOffset);

            NetworkStateChangedData list(static_cast<uint32>(fieldOffset));
            chainer->NetworkStateChanged(list);

            const int count = pWs->m_hMyWeapons().Count();
            for (int i = 0; i < count; i++)
            {
                NetworkStateChangedData element(static_cast<uint32>(fieldOffset), i);
                chainer->NetworkStateChanged(element);
            }
        }

        // The fake, unless it is gone or on its way out. UTIL_Remove only marks
        // an entity (EF_MARKED_FOR_DELETE) and queues it; its handle resolves
        // until the queue is flushed, and the engine leaves it out of the
        // snapshot from the mark on. Injected into m_hMyWeapons in that window,
        // the game's CheckTransmit marked it for its owner by handle -- an
        // entity in the transmit set that is not packed, the "WriteEnterPVS:
        // GetEntServerClass failed" FATAL the CheckTransmit guard now drops.
        CBasePlayerWeapon* Alive(const Fake& fake)
        {
            CBasePlayerWeapon* weapon = fake.Weapon.Get();
            if (!weapon)
                return nullptr;

            const CEntityIdentity* identity = weapon->m_pEntity;
            if (!identity || (identity->m_flags & (EF_MARKED_FOR_DELETE | EF_DELETE_IN_PROGRESS)))
                return nullptr;

            return weapon;
        }

        // Set while slotinput removes a fake itself: "s2m hookdebug slotinput"
        // is for everybody else.
        bool g_bOwnRemove = false;

        // Slotinput creating or removing a fake: the hooks and entity
        // listeners that fire meanwhile skip the plugins (InOwnEntityWork).
        int g_nOwnEntityWork = 0;
        struct OwnEntityWork
        {
            OwnEntityWork() { ++g_nOwnEntityWork; }
            ~OwnEntityWork() { --g_nOwnEntityWork; }
        };

        void RemoveOwn(CBaseEntity* pEntity)
        {
            OwnEntityWork work;
            g_bOwnRemove = true;
            pEntity->Remove();
            g_bOwnRemove = false;
        }

        CPlayer_WeaponServices* WeaponServicesOf(Session& s)
        {
            CCSPlayerPawn* pawn = s.Pawn.Get();
            return pawn ? pawn->m_pWeaponServices() : nullptr;
        }

        // CBaseEntity::UpdateSubclassVData: looks the vdata up for the
        // entity's m_nSubclassID (the subclass name as a string token) and
        // stores it. A bare CreateEntityByName leaves the vdata null and
        // CCSWeaponBase::Spawn reads it straight away. SetSubclass (what
        // subclass_change runs) does the same and then sets the model, which
        // asserts for an entity not spawned yet (SetupModel,
        // EF_IN_STAGING_LIST) -- Spawn sets the model from the vdata anyway.
        using UpdateSubclassVData_t = void (*)(CBaseEntity* entity);

        UpdateSubclassVData_t GetUpdateSubclassVData()
        {
            static UpdateSubclassVData_t fn = [] {
                UpdateSubclassVData_t found = gameconfig::gameConfig.ResolveSignature("CBaseEntity::UpdateSubclassVData").RCast<UpdateSubclassVData_t>();
                if (!found)
                    FP_ERROR("SlotInput: gamedata signature CBaseEntity::UpdateSubclassVData not found; menu keys need binds");
                return found;
            }();
            return fn;
        }

        CBasePlayerWeapon* CreateFake(CCSPlayerPawn* pPawn, const KeyDef& def)
        {
            UpdateSubclassVData_t updateSubclassVData = GetUpdateSubclassVData();
            if (!updateSubclassVData)
                return nullptr;

            // Created, spawned, parented: no plugin hears of it
            OwnEntityWork work;

            // Always a knife, carrying the vdata of the weapon the key stands
            // for, and no owner while the menu is open: the client's HUD lets
            // a knife be selected without an owner, so the key still leaves as
            // weaponselect, and its prediction cannot deploy a weapon without
            // one (CanDeploy) -- no switch on the press. Before the fakes go,
            // they get the pawn as owner for one snapshot (BeginHandover), or
            // the client keeps them in its slot selection after they are gone.
            auto* weapon = CBaseEntity::New<CBasePlayerWeapon>("weapon_knife");
            if (!weapon)
                return nullptr;

            *weapon->m_nSubclassID() = CUtlStringToken(def.Subclass);
            updateSubclassVData(weapon);
            if (!weapon->GetVData())
            {
                FP_ERROR("SlotInput: no vdata for {} ({})", def.Classname, def.Subclass);
                RemoveOwn(weapon);
                return nullptr;
            }

            // Before the spawn, the way the econ item system sets it up.
            auto& item = weapon->m_AttributeManager().m_Item();
            item.m_iItemDefinitionIndex() = def.DefIndex;
            item.m_bInitialized() = true;

            weapon->DispatchSpawn();

            // The client only selects a grenade that has ammo, and checks the
            // clip first -- the player's own grenade ammo stays untouched.
            weapon->m_iClip1() = 1;
            weapon->m_iClip1.NetworkStateChanged();

            Vector origin = pPawn->GetAbsOrigin();
            weapon->Teleport(&origin, nullptr, nullptr);

            // No owner while the menu is open (see above). Non-solid, so
            // nobody touches it to pick it up.
            weapon->m_fEffects() |= EF_NODRAW;
            weapon->m_fEffects.NetworkStateChanged();

            // An ownerless weapon is a dropped one to the client, which draws
            // its world model whatever EF_NODRAW says; nothing to draw, then.
            weapon->m_nRenderMode() = kRenderNone;
            weapon->m_nRenderMode.NetworkStateChanged();
            weapon->m_clrRender() = Color(255, 255, 255, 0);
            weapon->m_clrRender.NetworkStateChanged();

            weapon->m_Collision().m_nSolidType() = SOLID_NONE;
            weapon->m_Collision().m_usSolidFlags() |= FSOLID_NOT_SOLID;
            weapon->CollisionRulesChanged();

            // Follows the pawn, so it stays in the owner's PVS.
            weapon->AcceptInput("SetParent", pPawn, pPawn, "!activator");
            return weapon;
        }

        // Takes every fake of this menu out of the pawn's list -- however many
        // times and wherever it sits -- and every dead handle with them: a fake
        // deleted while it was in the list stays there as one (the game only
        // takes out a weapon it owns), and those piled up until nothing fitted
        // in the inventory (a shop molotov that landed on the floor). Run on
        // every Eject for every open menu, injected or not.
        void RemoveFromList(CPlayer_WeaponServices* pWs, Session& s)
        {
            auto& myWeapons = pWs->m_hMyWeapons();
            bool deadRemoved = false;
            for (int i = myWeapons.Count() - 1; i >= 0; --i)
            {
                const CHandle<CBasePlayerWeapon> handle = myWeapons[i];
                if (!handle.Get())
                {
                    myWeapons.Remove(i);
                    deadRemoved = true;
                    continue;
                }
                for (const Fake& fake : s.Fakes)
                {
                    if (fake.Weapon == handle)
                    {
                        myWeapons.Remove(i);
                        break;
                    }
                }
            }

            // The client had the dead entries too: it gets the clean list.
            if (deadRemoved)
                MarkListChanged(pWs);
        }

        // Closing, in two steps: the fakes are sent again (out of dormancy)
        // still ownerless, and only once the client has them active do they
        // get the pawn as owner, then they go. The client drops a fake from
        // its slot selection only on an owner change of an ACTIVE entity --
        // leaving dormancy with the owner already set in the same snapshot
        // left the fake behind.
        constexpr int kHandoverFrames = 8;
        constexpr int kHandoverOwnerAt = 4;

        bool BeginHandover(Session& s)
        {
            CCSPlayerPawn* pawn = s.Pawn.Get();
            if (!pawn || !pawn->m_pWeaponServices())
                return false;

            s.Handover = kHandoverFrames;
            return true;
        }

        void HandOver(Session& s)
        {
            CCSPlayerPawn* pawn = s.Pawn.Get();
            if (!pawn)
                return;

            for (const Fake& fake : s.Fakes)
            {
                if (CBasePlayerWeapon* weapon = Alive(fake))
                {
                    weapon->m_hOwnerEntity() = CHandle<CBaseEntity>(pawn);
                    weapon->m_hOwnerEntity.NetworkStateChanged();
                }
            }
        }

        void Stop(int iSlot)
        {
            Session& s = g_Sessions[iSlot];
            if (!s.Active)
                return;


            if (CPlayer_WeaponServices* ws = WeaponServicesOf(s))
            {
                RemoveFromList(ws, s);

                // Once more with the real list, so the client drops the fakes too.
                MarkListChanged(ws);
            }

            for (const Fake& fake : s.Fakes)
            {
                if (CBasePlayerWeapon* weapon = fake.Weapon.Get())
                    RemoveOwn(weapon);
            }

            s = Session{};
        }

        // One fake per key for the whole menu, except the keys the player's
        // binds already send as "N". The page only decides what Inject() puts
        // in the list: deleting a fake on a page change left the client with
        // the one it had just switched to gone, and it then ignored a new one.
        void Sync(Session& s, const Learned& learned)
        {
            CCSPlayerPawn* pawn = s.Pawn.Get();
            if (!pawn)
                return;

            for (const KeyDef& def : kKeys)
            {
                auto it = std::find_if(s.Fakes.begin(), s.Fakes.end(), [&](const Fake& f) { return f.Key == def.Key; });

                if (it != s.Fakes.end() && !Alive(*it))
                {
                    FP_WARN("SlotInput: the fake for key {} was deleted by someone", def.Key);
                    s.Fakes.erase(it);
                    it = s.Fakes.end();
                }

                // CCSWeaponBase::Spawn starts the "WpnCsBase_RemoveUnownedWpn"
                // think (every 0.2 s, all but the C4) unless mp_death_drop_gun
                // is on (in warmup: mp_warmup_items_drop_policy). With
                // weapon_auto_cleanup_time 0 it removes a weapon that had no
                // owner for more than 3 thinks in a row -- the ownerless fakes
                // went a second after the menu opened. The count, reset every
                // frame, never gets there.
                if (it != s.Fakes.end())
                    static_cast<CCSWeaponBase*>(it->Weapon.Get())->m_numRemoveUnownedWeaponThink() = 0;

                const bool wanted = def.Key > kMaxKey || learned.Source[def.Key] != KeySource::CommandBound;

                if (!wanted && it != s.Fakes.end())
                {
                    if (CPlayer_WeaponServices* ws = WeaponServicesOf(s))
                        ws->m_hMyWeapons().FindAndRemove(it->Weapon);
                    RemoveOwn(it->Weapon.Get());
                    s.Fakes.erase(it);
                }
                else if (wanted && it == s.Fakes.end() && !(s.FailedKeys & (1u << def.Key)))
                {
                    CBasePlayerWeapon* weapon = CreateFake(pawn, def);
                    if (!weapon)
                    {
                        FP_WARN("SlotInput: could not create {} for key {}", def.Classname, def.Key);
                        s.FailedKeys |= 1u << def.Key;
                        continue;
                    }

                    s.Fakes.push_back({ def.Key, CHandle<CBasePlayerWeapon>(weapon) });
                }
            }
        }

        // Keys the player's open menu does something with right now; 0 = no
        // menu, a menu that takes no keys, or nobody alive to hold a fake.
        uint32_t MenuKeys(CCSPlayerController* pPlayer)
        {
            if (!pPlayer || pPlayer->IsBot() || !pPlayer->m_bPawnIsAlive())
                return 0;

            const int slot = pPlayer->GetPlayerSlot().Get();
            if (slot < 0 || slot >= ABSOLUTE_PLAYER_LIMIT || g_KeyWeaponsOff[slot])
                return 0;

            CCSPlayerPawn* pawn = pPlayer->GetPlayerPawn();
            if (!pawn || !pawn->m_pWeaponServices())
                return 0;

            return menus::menuManager.ActiveKeyMask(pPlayer);
        }

        // The menu sound SourceMod menus had, for a key from the keyboard and
        // only one the page does something with. Stock CS2 UI soundevents.
        void PlayKeySound(CCSPlayerController* pPlayer, int iKey)
        {
            const int slot = pPlayer->GetPlayerSlot().Get();
            if (slot < 0 || slot >= ABSOLUTE_PLAYER_LIMIT)
                return;

            const Session& s = g_Sessions[slot];
            if (!s.Active || !(s.MenuKeys & (1u << iKey)))
                return;

            const char* sound = iKey == 9 ? "UIPanorama.mainmenu_press_quit"
                : (iKey == 7 || iKey == 8) ? "UIPanorama.sidemenu_select"
                : "UIPanorama.submenu_select";

            static_cast<ISource2ModSounds&>(sounds::soundsManager).EmitSoundToPlayers(SoundRecipients(1) << slot, sound);
        }

        // A slot key read from a usercmd. Either the command already brought
        // it, or it goes out right away; should the "N" of a "slotN;N" bind
        // turn up after it, OnMenuCommand swallows that one.
        void OnSlotKey(int iSlot, CCSPlayerController* pPlayer, int iKey)
        {
            Learned& learned = LearnedFor(iSlot, pPlayer);
            const int tick = TickCount();

            if (learned.Source[iKey] == KeySource::CommandBound)
                return;

            if (learned.CommandTick[iKey] && tick - learned.CommandTick[iKey] <= kWindowTicks)
            {
                learned.Source[iKey] = KeySource::CommandBound;
                return;
            }

            g_Pending.push_back({ iSlot, iKey, tick });
        }

        void DeliverPending()
        {
            if (g_Pending.empty())
                return;

            const int tick = TickCount();
            std::vector<PendingKey> due;

            for (auto it = g_Pending.begin(); it != g_Pending.end();)
            {
                if (it->DeliverTick <= tick)
                {
                    due.push_back(*it);
                    it = g_Pending.erase(it);
                }
                else
                    ++it;
            }

            // The menus' handlers are plugin code: no fakes in the list for them
            HiddenFromPlugins hidden;

            // Menu handlers may open other menus or queue more; work on a copy.
            for (const PendingKey& p : due)
            {
                CCSPlayerController* player = CCSPlayerController::FromSlot(p.Slot);
                if (!player)
                    continue;

                Learned& learned = LearnedFor(p.Slot, player);
                learned.SlotDeliveredTick[p.Key] = tick;

                // A slot key that went out without its command: slot-only,
                // also for one learned as bound before (binds changed).
                learned.Source[p.Key] = KeySource::SlotOnly;

                PlayKeySound(player, p.Key);
                menus::menuManager.OnKeyPress(player, p.Key);
            }
        }

        // Where the client's wheel walks: gear slot, then position.
        struct WheelPos
        {
            int GearSlot;
            int Position;

            bool operator<(const WheelPos& other) const
            {
                return GearSlot != other.GearSlot ? GearSlot < other.GearSlot : Position < other.Position;
            }
            bool operator==(const WheelPos& other) const
            {
                return GearSlot == other.GearSlot && Position == other.Position;
            }
        };

        bool WheelPosOf(CBasePlayerWeapon* pWeapon, WheelPos& pos)
        {
            auto* vdata = pWeapon ? pWeapon->GetWeaponVData() : nullptr;
            if (!vdata)
                return false;

            pos = { static_cast<int>(vdata->m_GearSlot()), vdata->m_GearSlotPosition() };
            return true;
        }

        // What CCSHudWeaponSelection's next (sub_1811AB5D0) and previous
        // (sub_1811AB860) step take from `from`: the closest position after or
        // before it, wrapping around at the end of the list.
        const WheelPos* WheelStep(const std::vector<WheelPos>& list, const WheelPos& from, bool bNext)
        {
            const WheelPos* closest = nullptr;
            const WheelPos* wrapped = nullptr;
            for (const WheelPos& pos : list)
            {
                if (bNext ? from < pos : pos < from)
                {
                    if (!closest || (bNext ? pos < *closest : *closest < pos))
                        closest = &pos;
                }
                if (!wrapped || (bNext ? pos < *wrapped : *wrapped < pos))
                    wrapped = &pos;
            }
            return closest ? closest : wrapped;
        }

        // The wheel landed on a decoy. The command names only where it landed,
        // so its direction comes from walking the list the client walked, real
        // weapons and decoys, and the same step over the real weapons alone is
        // the one the game would have taken. Null: no other weapon to go to.
        CBasePlayerWeapon* WheelTarget(const Session& s, CPlayer_WeaponServices* pWs, CBasePlayerWeapon* pDecoy)
        {
            WheelPos landed;
            if (!WheelPosOf(pDecoy, landed))
                return nullptr;

            CBasePlayerWeapon* active = pWs->m_hActiveWeapon().Get();
            WheelPos from;
            if (!WheelPosOf(active, from))
                from = { -1, -1 };

            std::vector<WheelPos> real;
            std::vector<WheelPos> seen;
            auto& myWeapons = pWs->m_hMyWeapons();
            FOR_EACH_VEC(myWeapons, i)
            {
                WheelPos pos;
                if (WheelPosOf(myWeapons[i].Get(), pos))
                    real.push_back(pos);
            }
            if (real.empty())
                return nullptr;

            seen = real;
            for (const Fake& fake : s.Fakes)
            {
                WheelPos pos;
                if (fake.Key > kMaxKey && WheelPosOf(Alive(fake), pos))
                    seen.push_back(pos);
            }

            // Neither step lands there: a slot key the open page does not use
            // (slotN takes the lowest position, so it can land on a decoy).
            // That key's own weapon, or nothing.
            const WheelPos* afterStep = WheelStep(seen, from, true);
            const WheelPos* beforeStep = WheelStep(seen, from, false);
            const WheelPos* target = nullptr;
            if (afterStep && *afterStep == landed)
                target = WheelStep(real, from, true);
            else if (beforeStep && *beforeStep == landed)
                target = WheelStep(real, from, false);
            else
            {
                for (const WheelPos& pos : real)
                {
                    if (pos.GearSlot == landed.GearSlot && (!target || pos < *target))
                        target = &pos;
                }
            }
            if (!target)
                return nullptr;

            FOR_EACH_VEC(myWeapons, i)
            {
                WheelPos pos;
                if (WheelPosOf(myWeapons[i].Get(), pos) && pos == *target)
                    return myWeapons[i].Get() == active ? nullptr : myWeapons[i].Get();
            }
            return nullptr;
        }

        // The usercmd's weaponselect: a fake is a key and never a switch, a
        // decoy is a wheel step. A real weapon is an ordinary switch (the
        // wheel, lastinv) -- a key the menu uses finds its fake instead --
        // unless it is the switch half of a "slotN;N" bind.
        bool OnWeaponSelect(CCSPlayerController* pPlayer, CUserCmd* pCmd)
        {
            const int slot = pPlayer->GetPlayerSlot().Get();
            if (slot < 0 || slot >= ABSOLUTE_PLAYER_LIMIT)
                return false;

            Session& s = g_Sessions[slot];
            const int index = pCmd->base().weaponselect();

            if (s.Active)
            {
                for (const Fake& fake : s.Fakes)
                {
                    CBasePlayerWeapon* weapon = Alive(fake);
                    if (weapon && weapon->GetEntityIndex().Get() == index)
                    {
                        if (fake.Key > kMaxKey)
                        {
                            // The switch half of a "slotN;N" bind whose fake is
                            // gone and who has no weapon in that slot: not a step.
                            const Learned& bound = LearnedFor(slot, pPlayer);
                            const int boundKey = fake.Key - kMaxKey;
                            if (bound.MenuCommandTick[boundKey] && TickCount() - bound.MenuCommandTick[boundKey] <= kWindowTicks)
                            {
                                pCmd->mutable_base()->clear_weaponselect();
                                return true;
                            }

                            CCSPlayerPawn* owner = pPlayer->GetPlayerPawn();
                            CBasePlayerWeapon* target = owner && owner->m_pWeaponServices() ? WheelTarget(s, owner->m_pWeaponServices(), weapon) : nullptr;
                            if (target)
                                pCmd->mutable_base()->set_weaponselect(target->GetEntityIndex().Get());
                            else
                                pCmd->mutable_base()->clear_weaponselect();
                            return true;
                        }

                        pCmd->mutable_base()->clear_weaponselect();
                        OnSlotKey(slot, pPlayer, fake.Key);
                        return true;
                    }
                }
            }

            CCSPlayerPawn* pawn = pPlayer->GetPlayerPawn();
            CPlayer_WeaponServices* ws = pawn ? pawn->m_pWeaponServices() : nullptr;
            if (!ws)
                return false;

            CBasePlayerWeapon* selected = nullptr;
            auto& myWeapons = ws->m_hMyWeapons();
            FOR_EACH_VEC(myWeapons, i)
            {
                CBasePlayerWeapon* weapon = myWeapons[i].Get();
                if (weapon && weapon->GetEntityIndex().Get() == index)
                {
                    selected = weapon;
                    break;
                }
            }

            if (!selected)
                return false;

            auto* vdata = selected->GetWeaponVData();
            const int gearSlot = vdata ? static_cast<int>(vdata->m_GearSlot()) : -1;
            const char* classname = selected->GetClassname();

            static const char* const kKeyGrenades[] = { "weapon_hegrenade", "weapon_flashbang", "weapon_smokegrenade", "weapon_decoy" };
            auto fitsKey = [&](int iKey) {
                if (iKey <= 5)
                    return gearSlot == iKey - 1;
                return !V_strcmp(classname, kKeyGrenades[iKey - 6]);
            };

            // The switch half of a "slotN;N" bind whose "N" was a menu action a
            // moment ago -- the menu may have changed page or closed since.
            Learned& learned = LearnedFor(slot, pPlayer);
            const int tick = TickCount();
            for (int key = 1; key <= kMaxKey; key++)
            {
                if (learned.MenuCommandTick[key] && tick - learned.MenuCommandTick[key] <= kWindowTicks && fitsKey(key))
                {
                    pCmd->mutable_base()->clear_weaponselect();
                    return true;
                }
            }

            // The switch half of a "slotN;N" bind that got here before its "N".
            // Not the wheel: on a position its decoy shares, the wheel takes the
            // decoy (first on a tie).
            const int boundKey = gearSlot + 1;
            if (s.Active && boundKey >= 1 && boundKey <= 5 && (s.MenuKeys & (1u << boundKey)) && learned.Source[boundKey] == KeySource::CommandBound)
            {
                WheelPos selectedPos;
                const bool sharesDecoy = WheelPosOf(selected, selectedPos) && std::any_of(s.Fakes.begin(), s.Fakes.end(), [&](const Fake& fake) {
                    WheelPos pos;
                    return fake.Key > kMaxKey && WheelPosOf(Alive(fake), pos) && pos == selectedPos;
                });
                if (sharesDecoy)
                {
                    pCmd->mutable_base()->clear_weaponselect();
                    return true;
                }
            }

            return false;
        }

        HookReturn<void> OnRunCommand(RunCommandContext& ctx, bool bPost)
        {
            Eject();

            auto* cmd = static_cast<CUserCmd*>(ctx.cmd);
            if (!cmd || !ctx.services)
                return { Action::Ignore };

            const auto& base = cmd->base();
            if (!base.has_weaponselect() || base.weaponselect() <= 0)
                return { Action::Ignore };

            CCSPlayerPawn* pawn = ctx.services->GetPlayerPawn();
            CCSPlayerController* controller = pawn ? pawn->GetController() : nullptr;
            if (!controller || !controller->m_bPawnIsAlive() || controller->IsBot())
                return { Action::Ignore };

            const int index = base.weaponselect();
            const bool taken = OnWeaponSelect(controller, cmd);

            // "s2m hookdebug slotinput": what a press during a menu selected and
            // what became of it -- a key whose fake the client did not pick shows
            // here as a real weapon or an entity that is no fake.
            const int slot = controller->GetPlayerSlot().Get();
            if (hooks::DebugOn("slotinput") && slot >= 0 && slot < ABSOLUTE_PLAYER_LIMIT && g_Sessions[slot].Active)
            {
                const Session& s = g_Sessions[slot];
                std::string what = "no fake";
                std::string fakes;
                for (const Fake& fake : s.Fakes)
                {
                    CBasePlayerWeapon* weapon = Alive(fake);
                    const int fakeIndex = weapon ? weapon->GetEntityIndex().Get() : -1;
                    if (fakeIndex == index)
                        what = fmt::format("fake for key {}", fake.Key);
                    fakes += fmt::format(" {}:{}{}", fake.Key, fakeIndex, fake.Sent >= kSendsBeforeDormant ? "d" : "");
                }
                if (what == "no fake")
                {
                    auto* entity = GameEntitySystem() ? static_cast<CBaseEntity*>(GameEntitySystem()->GetEntityInstance(CEntityIndex(index))) : nullptr;
                    auto* weapon = entity && !V_strncmp(entity->GetClassname(), "weapon_", 7) ? static_cast<CBasePlayerWeapon*>(entity) : nullptr;
                    what = entity ? fmt::format("{} def {}", entity->GetClassname(),
                                                weapon ? weapon->m_AttributeManager().m_Item().m_iItemDefinitionIndex() : -1)
                                  : "nothing";
                }
                FP_INFO("hookdebug slotinput press of slot {}: weaponselect {} = {} -> {} (now {}), menu keys 0x{:x}, fakes{}",
                        slot, index, what, taken ? "taken" : "passed", cmd->base().weaponselect(), s.MenuKeys, fakes);
            }
            return { Action::Ignore };
        }

        // A fake belongs to the player whose menu made it: nobody else picks it
        // up. The item is compared by address with the fakes' own, so an item
        // that is not a weapon's (a loadout's) is never read as one.
        HookReturn<CanAcquireContext::Return> OnCanAcquire(CanAcquireContext& ctx, bool bPost)
        {
            // Every weapon a player gets asks here first (GiveNamedItem, a pickup, a purchase): whenever
            // it runs, the fakes leave the list before the game counts the player's slots, or the
            // weapon finds its slot taken by one and lands on the floor.
            Eject();

            if (!ctx.item || !ctx.services)
                return { Action::Ignore };

            CCSPlayerPawn* pawn = ctx.services->GetPlayerPawn();

            for (const Session& s : g_Sessions)
            {
                if (!s.Active || s.Pawn.Get() == pawn)
                    continue;

                for (const Fake& fake : s.Fakes)
                {
                    CBasePlayerWeapon* weapon = fake.Weapon.Get();
                    if (weapon && &weapon->m_AttributeManager().m_Item() == ctx.item)
                        return { Action::Supersede, AcquireResult::NotAllowedByMode };
                }
            }

            return { Action::Ignore };
        }
    }

    namespace
    {
        Source2ModGameSystemId g_GameSystem = 0;

        // "s2m hookdebug slotinput": who removes a fake, with the stack. Taken
        // from the stack memory, a KHook trampoline stops an unwinder: every
        // value that is an address right behind a call in a loaded library,
        // so stale frames can be among them. The offsets are for IDA. It stops
        // at the game frame: below that is only the engine's main loop.
#if defined(__linux__)
        bool FollowsCall(uintptr_t uAddress, uintptr_t uBase)
        {
            if (uAddress < uBase + 7)
                return false;

            const auto* code = reinterpret_cast<const uint8_t*>(uAddress);
            if (code[-5] == 0xE8)
                return true;
            if (code[-2] == 0xFF && ((code[-1] >> 3) & 7) == 2)
                return true;
            if (code[-3] == 0xFF && ((code[-2] >> 3) & 7) == 2)
                return true;
            return (code[-6] == 0xFF && ((code[-5] >> 3) & 7) == 2) || (code[-7] == 0xFF && ((code[-6] >> 3) & 7) == 2);
        }

        void LogStack()
        {
            pthread_attr_t attr;
            if (pthread_getattr_np(pthread_self(), &attr) != 0)
                return;

            void* stackLow = nullptr;
            size_t stackSize = 0;
            pthread_attr_getstack(&attr, &stackLow, &stackSize);
            pthread_attr_destroy(&attr);

            const auto* sp = static_cast<const uintptr_t*>(__builtin_frame_address(0));
            const auto* end = reinterpret_cast<const uintptr_t*>(static_cast<const char*>(stackLow) + stackSize);

            int shown = 0;
            for (const uintptr_t* p = sp; p < end && p < sp + 8192 && shown < 24; p++)
            {
                Dl_info info{};
                if (*p < 0x10000 || !dladdr(reinterpret_cast<void*>(*p), &info) || !info.dli_fbase || !info.dli_fname)
                    continue;

                const auto base = reinterpret_cast<uintptr_t>(info.dli_fbase);
                if (!FollowsCall(*p, base))
                    continue;

                const char* file = strrchr(info.dli_fname, '/');
                FP_INFO("hookdebug slotinput   {}+0x{:x} {}", file ? file + 1 : info.dli_fname, *p - base, info.dli_sname ? info.dli_sname : "");
                shown++;

                if (info.dli_sname && strstr(info.dli_sname, "Hook_GameFrame"))
                    break;
            }
        }
#else
        void LogStack() {}
#endif

        void LogIfFake(const char* pszHow, const void* pEntity)
        {
            if (!pEntity || g_bOwnRemove || !hooks::DebugOn("slotinput"))
                return;

            for (int slot = 0; slot < ABSOLUTE_PLAYER_LIMIT; slot++)
            {
                const Session& s = g_Sessions[slot];
                for (const Fake& fake : s.Fakes)
                {
                    if (fake.Weapon.Get() != pEntity)
                        continue;

                    FP_INFO("hookdebug slotinput {} fake for key {} of slot {}: owner {} cleanup-owned {} injected {} handover {}", pszHow, fake.Key, slot,
                            fake.Weapon.Get()->m_hOwnerEntity().Get() != nullptr, fake.CleanupOwned, s.Injected, s.Handover);
                    LogStack();
                    return;
                }
            }

            // A real weapon of a player with a menu open: who takes a weapon
            // that was just given (a shop grenade gone right after buying it).
            for (int slot = 0; slot < ABSOLUTE_PLAYER_LIMIT; slot++)
            {
                const Session& s = g_Sessions[slot];
                CCSPlayerPawn* pawn = s.Active ? s.Pawn.Get() : nullptr;
                if (!pawn || !pawn->m_pWeaponServices())
                    continue;

                const auto& myWeapons = pawn->m_pWeaponServices()->m_hMyWeapons();
                FOR_EACH_VEC(myWeapons, i)
                {
                    CBasePlayerWeapon* weapon = myWeapons[i].Get();
                    if (weapon != pEntity)
                        continue;

                    FP_INFO("hookdebug slotinput {} real weapon {} def {} of slot {}: injected {} handover {}", pszHow, weapon->GetClassname(),
                            weapon->m_AttributeManager().m_Item().m_iItemDefinitionIndex(), slot, s.Injected, s.Handover);
                    LogStack();
                    return;
                }
            }
        }

        KHook::Function<void, CBaseEntity*>* g_hRemove = nullptr;
        KHook::Function<void, void*, CBasePlayerWeapon*>* g_hDestroy = nullptr;

        KHook::Return<void> Hook_Remove(CBaseEntity* pEntity)
        {
            LogIfFake("UTIL_Remove", pEntity);
            return { KHook::Action::Ignore };
        }

        KHook::Return<void> Hook_Destroy(void*, CBasePlayerWeapon* pWeapon)
        {
            LogIfFake("WeaponServices::Destroy", pWeapon);
            return { KHook::Action::Ignore };
        }
    }

    void Init()
    {
        g_RunCommandHook = hooks::hooksManager.Hook(HookPoint::RunCommand, HookTarget::All(), OnRunCommand, false);
        g_CanAcquireHook = hooks::hooksManager.Hook(HookPoint::CanAcquire, HookTarget::All(), OnCanAcquire, false);

        if (void* remove = addresses::FindSignature("UTIL::Remove").GetPtr())
        {
            g_hRemove = new KHook::Function<void, CBaseEntity*>(&Hook_Remove, nullptr);
            g_hRemove->Configure(remove);
        }
        if (void* destroy = addresses::FindSignature("CCSPlayer_WeaponServices::Destroy").GetPtr())
        {
            g_hDestroy = new KHook::Function<void, void*, CBasePlayerWeapon*>(&Hook_Destroy, nullptr);
            g_hDestroy->Configure(destroy);
        }

        // The fakes are in the weapon list only while the snapshots are built
        // (CheckTransmit injects them). The snapshots go out in the async post
        // tick work; right after it they leave the list again, so nothing that
        // runs before the next frame -- Steam and GC callbacks, an econ plugin
        // swapping a player's weapons, a strip -- ever sees them.
        auto& gs = gamesystems::gameSystemsManager;
        g_GameSystem = gs.Create(0, "Source2Mod_SlotInput");
        if (g_GameSystem)
        {
            gs.Hook(0, g_GameSystem, GameSystemEvent::ServerPostEndAsyncPostTickWork, GameSystemHandler([](const void*)
            {
                Eject();
            }));
            gs.Register(g_GameSystem);
        }
    }

    void Shutdown()
    {
        delete g_hRemove;
        g_hRemove = nullptr;
        delete g_hDestroy;
        g_hDestroy = nullptr;

        if (g_RunCommandHook)
            hooks::hooksManager.Unhook(g_RunCommandHook);
        g_RunCommandHook = 0;
        if (g_CanAcquireHook)
            hooks::hooksManager.Unhook(g_CanAcquireHook);
        g_CanAcquireHook = 0;
        if (g_GameSystem)
            gamesystems::gameSystemsManager.Destroy(g_GameSystem);
        g_GameSystem = 0;
        g_Pending.clear();

        // Server shutdown: the entity system is gone before the core unloads,
        // and the fakes with it. A handle can no longer be looked up then
        // (GetEntityInstance on a null system crashed the shutdown).
        if (!GameEntitySystem())
        {
            for (Session& s : g_Sessions)
                s = Session{};
            g_bAnyInjected = false;
            return;
        }

        Eject();
        for (int slot = 0; slot < ABSOLUTE_PLAYER_LIMIT; slot++)
            Stop(slot);
    }

    void ResetPlayer(CPlayerSlot slot)
    {
        const int s = slot.Get();
        if (s < 0 || s >= ABSOLUTE_PLAYER_LIMIT)
            return;

        g_Learned[s] = Learned{};
        g_KeyWeaponsOff[s] = false;
        std::erase_if(g_Pending, [s](const PendingKey& p) { return p.Slot == s; });
    }

    void SetKeyWeapons(CPlayerSlot slot, bool bEnabled)
    {
        const int s = slot.Get();
        if (s >= 0 && s < ABSOLUTE_PLAYER_LIMIT)
            g_KeyWeaponsOff[s] = !bEnabled;
    }

    bool GetKeyWeapons(CPlayerSlot slot)
    {
        const int s = slot.Get();
        return s >= 0 && s < ABSOLUTE_PLAYER_LIMIT && !g_KeyWeaponsOff[s];
    }

    bool OnMenuCommand(CPlayerSlot playerSlot, int iKey)
    {
        const int slot = playerSlot.Get();
        if (iKey < 1 || iKey > kMaxKey || slot < 0 || slot >= ABSOLUTE_PLAYER_LIMIT)
            return true;

        CCSPlayerController* player = CCSPlayerController::FromSlot(slot);
        if (!player)
            return true;

        Learned& learned = LearnedFor(slot, player);
        const int tick = TickCount();
        learned.CommandTick[iKey] = tick;

        // Called before the menu gets the key: MenuKeys is the page it was
        // pressed on.
        const Session& session = g_Sessions[slot];
        if (session.Active && (session.MenuKeys & (1u << iKey)))
            learned.MenuCommandTick[iKey] = tick;

        // The same press already queued through the slot path: drop that.
        const auto pending = std::find_if(g_Pending.begin(), g_Pending.end(),
            [&](const PendingKey& p) { return p.Slot == slot && p.Key == iKey; });

        const bool slotDelivered = learned.SlotDeliveredTick[iKey] && tick - learned.SlotDeliveredTick[iKey] <= kWindowTicks;
        const bool twin = pending != g_Pending.end() || slotDelivered;

        if (pending != g_Pending.end())
            g_Pending.erase(pending);

        if (!slotDelivered)
            PlayKeySound(player, iKey);

        if (twin)
            learned.Source[iKey] = KeySource::CommandBound;

        return !slotDelivered;
    }

    void OnFrame()
    {
        // Should round_poststart never have come (a restart that stopped
        // half way): before anything is sent, the fakes are ownerless again.
        OnRoundPostStart();

        for (int slot = 0; slot < ABSOLUTE_PLAYER_LIMIT; slot++)
        {
            CCSPlayerController* player = CCSPlayerController::FromSlot(slot);
            Session& s = g_Sessions[slot];

            const uint32_t menuKeys = MenuKeys(player);
            if (!menuKeys)
            {
                // Closing: out of dormancy, then the owner, then the fakes go.
                if (s.Active && s.Handover == 0 && BeginHandover(s))
                    continue;
                if (s.Handover > 0 && --s.Handover > 0)
                {
                    if (s.Handover == kHandoverOwnerAt)
                        HandOver(s);
                    continue;
                }
                Stop(slot);
                continue;
            }

            CCSPlayerPawn* pawn = player->GetPlayerPawn();
            if (s.Active && s.Pawn.Get() != pawn)
                Stop(slot);
            // A menu reopened while the old fakes are being handed over: finish
            // the handover first (at most kHandoverFrames). Cutting it short
            // deleted the fakes without the owner step, so the client kept them
            // in its slot selection, and a spammed menu churned nine entities
            // per open.
            if (s.Active && s.Handover > 0)
            {
                if (--s.Handover > 0)
                {
                    if (s.Handover == kHandoverOwnerAt)
                        HandOver(s);
                    continue;
                }
                Stop(slot);
            }

            if (!s.Active)
            {
                s.Active = true;
                s.Pawn = CHandle<CCSPlayerPawn>(pawn);

                // A menu opening: keys learned as bound get their fake back,
                // or after the binds are dropped the key could never unlearn
                // itself. Still bound, the first press puts it back.
                Learned& learned = LearnedFor(slot, player);
                for (KeySource& source : learned.Source)
                {
                    if (source == KeySource::CommandBound)
                        source = KeySource::Unknown;
                }
            }

            s.MenuKeys = menuKeys;
            Sync(s, LearnedFor(slot, player));
        }

        DeliverPending();
    }

    bool AnyInjected()
    {
        return g_bAnyInjected;
    }

    bool InOwnEntityWork()
    {
        return g_nOwnEntityWork > 0;
    }

    bool IsFake(const CEntityInstance* pEntity)
    {
        if (!pEntity)
            return false;

        for (const Session& s : g_Sessions)
        {
            if (!s.Active)
                continue;
            for (const Fake& fake : s.Fakes)
            {
                if (fake.Weapon.Get() == pEntity)
                    return true;
            }
        }
        return false;
    }

    void Inject()
    {
        InjectFakes(true);
    }

    void Reinject()
    {
        InjectFakes(false);
    }

    void InjectFakes(bool bMark)
    {
        if (g_bAnyInjected)
            Eject();

        for (Session& s : g_Sessions)
        {
            if (!s.Active || s.Fakes.empty())
                continue;

            CCSPlayerPawn* pawn = s.Pawn.Get();
            if (!pawn || !pawn->m_pWeaponServices())
                continue;

            // Only the keys the page uses. 6..9 are found by item definition,
            // the FIRST match wins: in front. 1..5 by gear slot, and on a tie
            // the LAST one wins: at the end. The decoys come last in kKeys and
            // go in front of everything.
            auto& myWeapons = pawn->m_pWeaponServices()->m_hMyWeapons();
            int front = 0;
            int decoyFront = 0;
            for (const KeyDef& def : kKeys)
            {
                if (def.Key <= kMaxKey && !(s.MenuKeys & (1u << def.Key)))
                    continue;

                for (const Fake& fake : s.Fakes)
                {
                    if (fake.Key != def.Key || !Alive(fake))
                        continue;

                    if (def.Key > kMaxKey)
                        myWeapons.InsertBefore(decoyFront++, fake.Weapon);
                    else if (def.Key >= 6)
                        myWeapons.InsertBefore(front++, fake.Weapon);
                    else
                        myWeapons.AddToTail(fake.Weapon);
                }
            }

            // Marked only when the list differs from the last one sent: marking
            // it every snapshot made the client rebuild its loadout HUD every
            // tick (it flickered, in a different order each time). A full
            // repack reads the memory as it is now, fakes included, so an
            // unchanged list needs no mark.
            uint64_t signature = 1469598103934665603ull;
            for (int i = 0; i < myWeapons.Count(); i++)
                signature = (signature ^ static_cast<uint32_t>(myWeapons[i].ToInt())) * 1099511628211ull;
            // Reinject (a plugin call in the middle of a pack) puts back what
            // was there: no mark, nothing extra on the wire.
            if (bMark && signature != s.SentSignature)
            {
                MarkListChanged(pawn->m_pWeaponServices());
                s.SentSignature = signature;
            }
            s.Injected = true;
            g_bAnyInjected = true;
        }
    }

    void Eject()
    {
        // Every open menu, injected or not: whatever put a fake in the list
        // (or left a dead one there), it is out before game code runs.
        for (Session& s : g_Sessions)
        {
            if (!s.Active)
                continue;

            if (CPlayer_WeaponServices* ws = WeaponServicesOf(s))
                RemoveFromList(ws, s);

            s.Injected = false;
        }

        g_bAnyInjected = false;
    }

    // Nobody else ever gets a player's fakes. The owner gets each one a few
    // times and then no more: the client keeps it dormant (non-transmit, not
    // deleted). The loadout HUD skips dormant weapons -- it would otherwise add
    // an ownerless fake's row every update and delete it the next, because it
    // keeps a row only for a weapon owned by the player -- while the slot
    // selection still finds the dormant fake and sends the key. The owner gets
    // them again on a full update, and during the handover, so the owner the
    // fakes get before they go reaches the client.
    void BlockForViewer(CCheckTransmitInfo* pInfo)
    {
        if (!pInfo || !pInfo->m_pTransmitEntity || !pInfo->m_pNonTransmitEntity)
            return;

        const int viewerSlot = pInfo->m_nPlayerSlot.Get();
        for (int slot = 0; slot < ABSOLUTE_PLAYER_LIMIT; slot++)
        {
            Session& s = g_Sessions[slot];
            if (!s.Active)
                continue;

            const bool own = slot == viewerSlot;
            for (Fake& fake : s.Fakes)
            {
                CBasePlayerWeapon* weapon = Alive(fake);
                if (!weapon)
                    continue;

                if (own)
                {
                    if (pInfo->m_bFullUpdate || s.Handover > 0)
                        fake.Sent = 0;
                    if (s.Handover > 0 || fake.Sent++ < kSendsBeforeDormant)
                        continue;
                }

                const int index = weapon->GetEntityIndex().Get();
                pInfo->m_pTransmitEntity->Clear(index);
                // "Keep a dormant record" only for the owner, whose client was
                // sent the fake. Everybody else never had it: a non-transmit
                // bit tells their client to keep an entity it does not know --
                // with fakes recreated many times a second (menu spam) the
                // index was often one their client still held as another
                // entity, and every other player lost the connection.
                if (own)
                    pInfo->m_pNonTransmitEntity->Set(index);
                else
                    pInfo->m_pNonTransmitEntity->Clear(index);
            }
        }
    }

    // The round restart (CCSGameRules::RestartRound) fires round_prestart,
    // then cleans the map up -- every CCSWeaponBase without an owner is
    // deleted (CleanUpMap: the weapon's vfunc 371, "no m_hOwnerEntity") --
    // and fires round_poststart at its end, all in one tick. For that while
    // the fakes have their pawn as owner, without NetworkStateChanged: no
    // snapshot falls in between, so the client never learns of it (an owner
    // on a fake it has is what makes it leave the client's slot selection).
    // A complete reset (mp_restartgame, m_bCompleteReset) deletes every
    // weapon, owned or not: the fakes go here, and OnFrame makes new ones in
    // the same tick.
    void OnRoundPreStart()
    {
        const bool completeReset = shared::g_pGameRules && shared::g_pGameRules->m_bCompleteReset();

        for (Session& s : g_Sessions)
        {
            if (!s.Active)
                continue;

            CCSPlayerPawn* pawn = s.Pawn.Get();
            if (!pawn)
                continue;

            if (completeReset)
            {
                for (const Fake& fake : s.Fakes)
                {
                    if (CBasePlayerWeapon* weapon = Alive(fake))
                        RemoveOwn(weapon);
                }
                s.Fakes.clear();
                continue;
            }

            for (Fake& fake : s.Fakes)
            {
                CBasePlayerWeapon* weapon = Alive(fake);
                if (!weapon || weapon->m_hOwnerEntity().Get())
                    continue;

                weapon->m_hOwnerEntity() = CHandle<CBaseEntity>(pawn);
                fake.CleanupOwned = true;
                g_bCleanupOwned = true;
            }
        }
    }

    void OnRoundPostStart()
    {
        if (!g_bCleanupOwned)
            return;

        for (Session& s : g_Sessions)
        {
            for (Fake& fake : s.Fakes)
            {
                if (!fake.CleanupOwned)
                    continue;

                if (CBasePlayerWeapon* weapon = fake.Weapon.Get())
                    weapon->m_hOwnerEntity() = CHandle<CBaseEntity>();
                fake.CleanupOwned = false;
            }
        }

        g_bCleanupOwned = false;
    }
}
