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
 * SourcePawn natives for source2mod/menus.inc on the core's menus
 * (core/menus.cpp).
 *
 * A CenterHtmlMenu handle owns its menu. Deleting it closes the menu for
 * everyone who has it open, on the next frame: the delete may come from the
 * menu's own option handler, and the core still reads the menu after that
 * handler returns. Until then its options do nothing.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/ui/menus.h"
#include "core/runtime/scheduler.h"

#include <source2mod/sdk/schema/classes/CBaseEntity.h>
#include <source2mod/sdk/schema/classes/CCSCustomHudLayout.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>

#include <sp_callable.h>

#include <functional>
#include <string>
#include <unordered_map>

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

        template <typename T>
        T* TypedEntityArg(IPluginContext* pCtx, cell_t iEntity)
        {
            return static_cast<T*>(EntityArg(pCtx, iEntity));
        }

        CCSPlayerController* PlayerArg(IPluginContext* pCtx, cell_t iEntity)
        {
            return TypedEntityArg<CCSPlayerController>(pCtx, iEntity);
        }

        // ---- CenterHtmlMenu ------------------------------------------------------------

        struct ScriptMenu;

        /// The script's CenterHtmlMenu: IBaseMenu::OnOptionSelected goes through
        /// the menu-wide OnSelect callback first, when the script set one.
        struct ScriptCenterMenu final : CenterHtmlMenu
        {
            ScriptCenterMenu(const char* pszTitle, ScriptMenu* pOwner) : CenterHtmlMenu(pszTitle), script(pOwner) {}

            void OnOptionSelected(CCSPlayerController* pPlayer, ChatMenuOption& option, int iIndex) override;

            ScriptMenu* script;
        };

        struct ScriptMenu : HandleObject
        {
            explicit ScriptMenu(const char* pszTitle) : menu(pszTitle, this) {}

            ScriptCenterMenu menu;
            PluginId owner = 0;
            cell_t handle = 0;
            bool dead = false;
            IPluginFunction* onSelect = nullptr;   // OnSelect: (player, menu, option) -> bool
        };

        void ScriptCenterMenu::OnOptionSelected(CCSPlayerController* pPlayer, ChatMenuOption& option, int iIndex)
        {
            ScriptMenu* m = script;
            if (m->dead)
                return;
            if (m->onSelect)
            {
                sp::CallArgs args;
                args.PushCell(EntityCell(pPlayer));
                args.PushCell(m->handle);
                args.PushCell(iIndex);
                cell_t run = 1;
                if (!Invoke(m->onSelect, args, &run) || m->dead || !run)
                    return;
            }
            // The option's own handler can rebuild the menu (ClearOptions), so
            // it is looked up again rather than trusting the reference.
            if (iIndex < 0 || iIndex >= static_cast<int>(Options().size()))
                return;
            CenterHtmlMenu::OnOptionSelected(pPlayer, Options()[iIndex], iIndex);
        }

        /// The script menus by their CenterHtmlMenu, for GetActiveMenu.
        std::unordered_map<const IMenu*, ScriptMenu*> g_menus;

        /// Closes a script menu wherever it is open (also as a submenu) and
        /// unlinks it from the script menus that open it as a submenu.
        void CloseEverywhere(CenterHtmlMenu* pMenu)
        {
            menus::menuManager.CloseMenu(pMenu);
            for (auto& [key, other] : g_menus)
            {
                for (ChatMenuOption& opt : other->menu.Options())
                {
                    if (opt.Submenu == pMenu)
                        opt.Submenu = nullptr;
                }
            }
        }

        HandleType MenuType()
        {
            static const HandleType t = Handles().CreateType("CenterHtmlMenu", [](void* p)
            {
                auto* m = static_cast<ScriptMenu*>(p);
                m->dead = true;
                g_menus.erase(&m->menu);
                scheduler::schedulerManager.NextFrame(0, [m]()
                {
                    CloseEverywhere(&m->menu);
                    delete m;
                });
            });
            return t;
        }

        ScriptMenu* MenuOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<ScriptMenu*>(ReadHandle(pCtx, iHandle, MenuType()));
        }

        bool OptionOk(IPluginContext* pCtx, ScriptMenu* m, cell_t iOption)
        {
            if (iOption < 0 || iOption >= static_cast<cell_t>(m->menu.Options().size()))
            {
                pCtx->ThrowNativeError("Invalid option %d (count: %d)", iOption, static_cast<int>(m->menu.Options().size()));
                return false;
            }
            return true;
        }

        /// Calls the script's option handler: (player, menu, option, data).
        void SelectOption(ScriptMenu* m, IPluginFunction* pFn, cell_t iOption, cell_t iData, CCSPlayerController* pPlayer)
        {
            if (m->dead)
                return;
            sp::CallArgs args;
            args.PushCell(EntityCell(pPlayer));
            args.PushCell(m->handle);
            args.PushCell(iOption);
            args.PushCell(iData);
            Invoke(pFn, args);
        }

        constexpr cell_t kInvalidFunction = -1;     // INVALID_FUNCTION

        /// An unset function argument: INVALID_FUNCTION compiles to 0 with this spcomp, -1 with others.
        bool IsUnset(cell_t iId)
        {
            return iId == kInvalidFunction || iId == 0;
        }

        /// An evaluator calling the script's (player, menu, option, data) -> bool;
        /// run each time the menu is drawn. @p whenDead answers once the menu is deleted.
        std::function<bool(CCSPlayerController*)> Evaluator(ScriptMenu* m, IPluginFunction* pFn, cell_t iOption, cell_t iData, bool bWhenDead)
        {
            return [m, pFn, iOption, iData, bWhenDead](CCSPlayerController* pPlayer) -> bool
            {
                if (m->dead)
                    return bWhenDead;
                sp::CallArgs args;
                args.PushCell(EntityCell(pPlayer));
                args.PushCell(m->handle);
                args.PushCell(iOption);
                args.PushCell(iData);
                cell_t res = 0;
                Invoke(pFn, args, &res);
                return res != 0;
            };
        }

        /// Text from the script's (player, menu, option, buffer, maxlen, data); option -1 is the title.
        std::function<std::string(CCSPlayerController*)> TextFrom(ScriptMenu* m, IPluginFunction* pFn, cell_t iOption, cell_t iData)
        {
            return [m, pFn, iOption, iData](CCSPlayerController* pPlayer) -> std::string
            {
                if (m->dead)
                    return {};
                char buffer[1024] = {};
                sp::CallArgs args;
                args.PushCell(EntityCell(pPlayer));
                args.PushCell(m->handle);
                args.PushCell(iOption);
                args.PushString(buffer, sizeof(buffer), SM_PARAM_STRING_UTF8 | SM_PARAM_STRING_COPY | SM_PARAM_COPYBACK);
                args.PushCell(sizeof(buffer));
                args.PushCell(iData);
                Invoke(pFn, args);
                buffer[sizeof(buffer) - 1] = '\0';
                return buffer;
            };
        }

        /// The option handler for AddMenuOption-style options.
        std::function<void(CCSPlayerController*, ChatMenuOption&)> Handler(ScriptMenu* m, IPluginFunction* pFn, cell_t iOption, cell_t iData)
        {
            if (!pFn)
                return nullptr;
            return [m, pFn, iOption, iData](CCSPlayerController* pPlayer, ChatMenuOption&)
            {
                SelectOption(m, pFn, iOption, iData, pPlayer);
            };
        }

        cell_t N_MenuNew(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* m = new ScriptMenu(LocalString(pCtx, pParams[1]));
            m->owner = CallerId(pCtx);
            m->handle = Handles().Create(MenuType(), m, m->owner);
            if (!m->handle)
            {
                delete m;
                return 0;
            }
            g_menus[&m->menu] = m;
            return m->handle;
        }

        cell_t N_MenuSetTitle(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ScriptMenu* m = MenuOf(pCtx, pParams[1]))
                m->menu.SetTitle(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_MenuGetTitle(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m ? ToBuffer(pCtx, pParams[2], pParams[3], m->menu.Title().c_str()) : 0;
        }

        // AddMenuOption(text, handler, data, disabled)
        cell_t N_MenuAddMenuOption(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            IPluginFunction* fn = m ? Function(pCtx, pParams[3]) : nullptr;
            if (!fn)
                return -1;
            const cell_t option = static_cast<cell_t>(m->menu.Options().size());
            const cell_t data = pParams[4];
            m->menu.AddMenuOption(LocalString(pCtx, pParams[2]), [m, fn, option, data](CCSPlayerController* pPlayer, ChatMenuOption&)
            {
                SelectOption(m, fn, option, data, pPlayer);
            }, pParams[5] != 0);
            return option;
        }

        // SetCooldownHandlers(canSelect, onSelect): for this script's options, an unset
        // one stays as it is, as in IBaseMenu::SetCooldownHandlers.
        cell_t N_MenuSetCooldownHandlers(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            if (!plugin)
                return 0;
            if (!IsUnset(pParams[1]))
            {
                IPluginFunction* fn = Function(pCtx, pParams[1]);
                if (!fn)
                    return 0;
                plugin->CooldownCanSelect = fn;
            }
            if (!IsUnset(pParams[2]))
            {
                IPluginFunction* fn = Function(pCtx, pParams[2]);
                if (!fn)
                    return 0;
                plugin->CooldownOnSelect = fn;
            }
            return 0;
        }

        // AddMenuOptionWithCooldown(text, handler, data, disabled, close, evaluator): IBaseMenu's
        // version with this script's cooldown handlers (none set: no cooldown). evaluator came
        // later: scripts built before it pass none.
        cell_t N_MenuAddMenuOptionWithCooldown(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            IPluginFunction* fn = m ? Function(pCtx, pParams[3]) : nullptr;
            if (!fn)
                return -1;
            IPluginFunction* eval = nullptr;
            // INVALID_FUNCTION compiles to 0 with this spcomp, -1 with others: both are "none".
            if (pParams[0] >= 7 && !IsUnset(pParams[7]) && !(eval = Function(pCtx, pParams[7])))
                return -1;
            const cell_t option = static_cast<cell_t>(m->menu.Options().size());
            const cell_t data = pParams[4];
            const bool close = pParams[6] != 0;
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            m->menu.AddMenuOption(LocalString(pCtx, pParams[2]), [m, fn, option, data, close, plugin](CCSPlayerController* pPlayer, ChatMenuOption& opt)
            {
                // Dead goes with the script: past this check the plugin is still there.
                if (m->dead)
                    return;
                if (plugin && plugin->CooldownCanSelect)
                {
                    sp::CallArgs args;
                    args.PushCell(EntityCell(pPlayer));
                    cell_t canSelect = 0;
                    Invoke(plugin->CooldownCanSelect, args, &canSelect);
                    if (!canSelect || m->dead)
                        return;
                }
                const std::string text = opt.Text;
                SelectOption(m, fn, option, data, pPlayer);
                if (!m->dead && plugin && plugin->CooldownOnSelect)
                {
                    sp::CallArgs args;
                    args.PushCell(EntityCell(pPlayer));
                    Invoke(plugin->CooldownOnSelect, args);
                }
                if (close)
                {
                    menus::menuManager.CloseActiveMenu(pPlayer);
                    if (pPlayer)
                        pPlayer->PrintToCenterHtml(text.c_str(), 5, true);
                }
            }, pParams[5] != 0);
            if (eval)
                m->menu.Options().back().DisabledEvaluator = Evaluator(m, eval, option, data, true);
            return option;
        }

        cell_t N_MenuClearOptions(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ScriptMenu* m = MenuOf(pCtx, pParams[1]))
                m->menu.ClearOptions();
            return 0;
        }

        cell_t N_MenuOptionCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m ? static_cast<cell_t>(m->menu.Options().size()) : 0;
        }

        cell_t N_MenuSetOptionText(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (m && OptionOk(pCtx, m, pParams[2]))
                m->menu.Options()[pParams[2]].Text = LocalString(pCtx, pParams[3]);
            return 0;
        }

        cell_t N_MenuGetOptionText(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m && OptionOk(pCtx, m, pParams[2]) ? ToBuffer(pCtx, pParams[3], pParams[4], m->menu.Options()[pParams[2]].Text.c_str()) : 0;
        }

        cell_t N_MenuSetOptionDisabled(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (m && OptionOk(pCtx, m, pParams[2]))
                m->menu.Options()[pParams[2]].Disabled = pParams[3] != 0;
            return 0;
        }

        cell_t N_MenuIsOptionDisabled(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m && OptionOk(pCtx, m, pParams[2]) && m->menu.Options()[pParams[2]].Disabled;
        }

        // SetOptionDisabledEvaluator(option, evaluator, data): INVALID_FUNCTION removes it.
        cell_t N_MenuSetOptionDisabledEvaluator(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m || !OptionOk(pCtx, m, pParams[2]))
                return 0;
            ChatMenuOption& opt = m->menu.Options()[pParams[2]];
            if (IsUnset(pParams[3]))
            {
                opt.DisabledEvaluator = nullptr;
                return 0;
            }
            if (IPluginFunction* fn = Function(pCtx, pParams[3]))
                opt.DisabledEvaluator = Evaluator(m, fn, pParams[2], pParams[4], true);
            return 0;
        }

        // SetOptionHandler(option, handler, data): the option's handler from now
        // on; INVALID_FUNCTION removes it (the option stays, picking it does nothing).
        cell_t N_MenuSetOptionHandler(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m || !OptionOk(pCtx, m, pParams[2]))
                return 0;
            ChatMenuOption& opt = m->menu.Options()[pParams[2]];
            if (IsUnset(pParams[3]))
            {
                opt.OnSelect = nullptr;
                return 0;
            }
            if (IPluginFunction* fn = Function(pCtx, pParams[3]))
                opt.OnSelect = Handler(m, fn, pParams[2], pParams[4]);
            return 0;
        }

        // SetOptionTextEvaluator(option, text, data): the option's text worked out
        // per player from now on; INVALID_FUNCTION goes back to its fixed text.
        cell_t N_MenuSetOptionTextEvaluator(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m || !OptionOk(pCtx, m, pParams[2]))
                return 0;
            ChatMenuOption& opt = m->menu.Options()[pParams[2]];
            if (IsUnset(pParams[3]))
            {
                opt.TextEvaluator = nullptr;
                return 0;
            }
            if (IPluginFunction* fn = Function(pCtx, pParams[3]))
                opt.TextEvaluator = TextFrom(m, fn, pParams[2], pParams[4]);
            return 0;
        }

        // SetOptionVisibleEvaluator(option, visible, data): INVALID_FUNCTION removes it.
        cell_t N_MenuSetOptionVisibleEvaluator(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m || !OptionOk(pCtx, m, pParams[2]))
                return 0;
            ChatMenuOption& opt = m->menu.Options()[pParams[2]];
            if (IsUnset(pParams[3]))
            {
                opt.VisibleEvaluator = nullptr;
                return 0;
            }
            if (IPluginFunction* fn = Function(pCtx, pParams[3]))
                opt.VisibleEvaluator = Evaluator(m, fn, pParams[2], pParams[4], false);
            return 0;
        }

        // GetOptionSubmenu(option) -> the CenterHtmlMenu it opens, null when none.
        cell_t N_MenuGetOptionSubmenu(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m || !OptionOk(pCtx, m, pParams[2]))
                return 0;
            const IBaseMenu* sub = m->menu.Options()[pParams[2]].Submenu;
            const auto it = sub ? g_menus.find(sub) : g_menus.end();
            return it != g_menus.end() && !it->second->dead ? it->second->handle : 0;
        }

        // IsOptionText(option): a line added with AddText.
        cell_t N_MenuIsOptionText(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m && OptionOk(pCtx, m, pParams[2]) && m->menu.Options()[pParams[2]].IsText;
        }

        // OnSelect(callback): (player, menu, option) -> bool before any option's
        // own handler; false skips that handler. INVALID_FUNCTION removes it.
        cell_t N_MenuOnSelect(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m)
                return 0;
            if (IsUnset(pParams[2]))
            {
                m->onSelect = nullptr;
                return 0;
            }
            m->onSelect = Function(pCtx, pParams[2]);
            return 0;
        }

        // AddSubmenu(text, submenu, disabled)
        cell_t N_MenuAddSubmenu(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            ScriptMenu* sub = m ? MenuOf(pCtx, pParams[3]) : nullptr;
            if (!sub)
                return -1;
            if (sub == m)
                return pCtx->ThrowNativeError("A menu cannot be its own submenu");
            const cell_t option = static_cast<cell_t>(m->menu.Options().size());
            m->menu.AddSubmenu(LocalString(pCtx, pParams[2]), &sub->menu, pParams[0] >= 4 && pParams[4]);
            return option;
        }

        cell_t N_MenuAddText(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m)
                return -1;
            const cell_t option = static_cast<cell_t>(m->menu.Options().size());
            m->menu.AddText(LocalString(pCtx, pParams[2]));
            return option;
        }

        // AddDynamicOption(text, handler, data, disabled, visible)
        cell_t N_MenuAddDynamicOption(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            IPluginFunction* text = m ? Function(pCtx, pParams[2]) : nullptr;
            if (!text)
                return -1;
            IPluginFunction *handler = nullptr, *disabled = nullptr, *visible = nullptr;
            if ((pParams[0] >= 3 && !IsUnset(pParams[3]) && !(handler = Function(pCtx, pParams[3])))
                || (pParams[0] >= 5 && !IsUnset(pParams[5]) && !(disabled = Function(pCtx, pParams[5])))
                || (pParams[0] >= 6 && !IsUnset(pParams[6]) && !(visible = Function(pCtx, pParams[6]))))
                return -1;
            const cell_t option = static_cast<cell_t>(m->menu.Options().size());
            const cell_t data = pParams[0] >= 4 ? pParams[4] : 0;
            m->menu.AddDynamicOption(TextFrom(m, text, option, data), Handler(m, handler, option, data),
                                     disabled ? Evaluator(m, disabled, option, data, true) : nullptr,
                                     visible ? Evaluator(m, visible, option, data, false) : nullptr);
            return option;
        }

        // Option flags (menus.inc MenuOption_*).
        constexpr cell_t kOptDisabled = 1 << 0;
        constexpr cell_t kOptHidden = 1 << 1;
        constexpr cell_t kOptClose = 1 << 2;
        constexpr cell_t kOptStay = 1 << 3;

        cell_t N_MenuSetOptionFlags(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m || !OptionOk(pCtx, m, pParams[2]))
                return 0;
            ChatMenuOption& opt = m->menu.Options()[pParams[2]];
            const cell_t flags = pParams[3];
            opt.Disabled = (flags & kOptDisabled) != 0;
            opt.Hidden = (flags & kOptHidden) != 0;
            opt.CloseOnSelect = (flags & kOptClose) != 0;
            opt.StayOnPage = (flags & kOptStay) != 0;
            return 0;
        }

        cell_t N_MenuGetOptionFlags(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m || !OptionOk(pCtx, m, pParams[2]))
                return 0;
            const ChatMenuOption& opt = m->menu.Options()[pParams[2]];
            return (opt.Disabled ? kOptDisabled : 0) | (opt.Hidden ? kOptHidden : 0) | (opt.CloseOnSelect ? kOptClose : 0)
                 | (opt.StayOnPage ? kOptStay : 0);
        }

        // SetDynamicTitle(text, data): INVALID_FUNCTION goes back to the fixed title.
        cell_t N_MenuSetDynamicTitle(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m)
                return 0;
            if (IsUnset(pParams[2]))
            {
                m->menu.SetDynamicTitle(nullptr);
                return 0;
            }
            if (IPluginFunction* fn = Function(pCtx, pParams[2]))
                m->menu.SetDynamicTitle(TextFrom(m, fn, -1, pParams[0] >= 3 ? pParams[3] : 0));
            return 0;
        }

        // OnEnd(callback): (player, menu, reason); INVALID_FUNCTION removes it.
        cell_t N_MenuOnEnd(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m)
                return 0;
            if (IsUnset(pParams[2]))
            {
                m->menu.SetEndHandler(nullptr);
                return 0;
            }
            IPluginFunction* fn = Function(pCtx, pParams[2]);
            if (!fn)
                return 0;
            m->menu.SetEndHandler([m, fn](CCSPlayerController* pPlayer, MenuEndReason eReason)
            {
                if (m->dead)
                    return;
                sp::CallArgs args;
                args.PushCell(EntityCell(pPlayer));
                args.PushCell(m->handle);
                args.PushCell(static_cast<cell_t>(eReason));
                Invoke(fn, args);
            });
            return 0;
        }

        cell_t N_MenuItemsPerPageGet(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m ? m->menu.GetItemsPerPage() : 0;
        }

        cell_t N_MenuItemsPerPageSet(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ScriptMenu* m = MenuOf(pCtx, pParams[1]))
                m->menu.SetItemsPerPage(pParams[2]);
            return 0;
        }

        cell_t N_MenuTimeoutGet(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m ? m->menu.GetTimeout() : 0;
        }

        cell_t N_MenuTimeoutSet(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ScriptMenu* m = MenuOf(pCtx, pParams[1]))
                m->menu.SetTimeout(pParams[2]);
            return 0;
        }

        // Close(player = NULL_ENTITY): one player, or everyone.
        cell_t N_MenuClose(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m)
                return 0;
            const cell_t index = pParams[0] >= 2 ? pParams[2] : -1;
            if (index == -1)
            {
                menus::menuManager.CloseMenu(&m->menu);
                return 0;
            }
            CCSPlayerController* player = PlayerArg(pCtx, index);
            if (player && menus::menuManager.IsMenuOpen(player, &m->menu))
            {
                menus::menuManager.CloseActiveMenu(player);
                player->PrintToCenterHtml(" ", 3, true);
            }
            return 0;
        }

        cell_t N_MenuIsOpenFor(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            CCSPlayerController* player = m ? PlayerArg(pCtx, pParams[2]) : nullptr;
            return player && menus::menuManager.IsMenuOpen(player, &m->menu);
        }

        cell_t N_MenuPostSelectGet(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m ? static_cast<cell_t>(m->menu.GetPostSelectAction()) : 0;
        }

        cell_t N_MenuPostSelectSet(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (!m)
                return 0;
            if (pParams[2] < static_cast<cell_t>(PostSelectAction::Close) || pParams[2] > static_cast<cell_t>(PostSelectAction::Nothing))
                return pCtx->ThrowNativeError("Invalid PostSelectAction %d", pParams[2]);
            m->menu.SetPostSelectAction(static_cast<PostSelectAction>(pParams[2]));
            return 0;
        }

        cell_t N_MenuExitButtonGet(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            return m && m->menu.GetExitButton();
        }

        cell_t N_MenuExitButtonSet(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ScriptMenu* m = MenuOf(pCtx, pParams[1]))
                m->menu.SetExitButton(pParams[2] != 0);
            return 0;
        }

        std::string* ColorOf(IPluginContext* pCtx, ScriptMenu* m, cell_t iWhich)
        {
            switch (iWhich)
            {
            case 0: return &m->menu.TitleColor;
            case 1: return &m->menu.EnabledColor;
            case 2: return &m->menu.DisabledColor;
            case 3: return &m->menu.PrevPageColor;
            case 4: return &m->menu.NextPageColor;
            case 5: return &m->menu.CloseColor;
            }
            pCtx->ThrowNativeError("Invalid menu color %d", iWhich);
            return nullptr;
        }

        cell_t N_MenuSetColor(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            if (std::string* color = m ? ColorOf(pCtx, m, pParams[2]) : nullptr)
                *color = LocalString(pCtx, pParams[3]);
            return 0;
        }

        cell_t N_MenuGetColor(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptMenu* m = MenuOf(pCtx, pParams[1]);
            std::string* color = m ? ColorOf(pCtx, m, pParams[2]) : nullptr;
            return color ? ToBuffer(pCtx, pParams[3], pParams[4], color->c_str()) : 0;
        }

        // ---- Source2ModMenus -----------------------------------------------------------

        cell_t N_MenusOpenCenterHtmlMenu(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* player = PlayerArg(pCtx, pParams[1]);
            ScriptMenu* m = player ? MenuOf(pCtx, pParams[2]) : nullptr;
            if (m)
                menus::menuManager.OpenCenterHtmlMenu(CallerId(pCtx), player, &m->menu);
            return 0;
        }

        cell_t N_MenusHasActiveMenu(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* player = PlayerArg(pCtx, pParams[1]);
            return player && menus::menuManager.GetActiveMenu(player) != nullptr;
        }

        cell_t N_MenusGetActiveMenu(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* player = PlayerArg(pCtx, pParams[1]);
            IMenu* open = player ? menus::menuManager.GetOpenMenu(player) : nullptr;
            if (!open)
                return 0;
            auto it = g_menus.find(open);
            return it != g_menus.end() && it->second->owner == CallerId(pCtx) ? it->second->handle : 0;
        }

        cell_t N_MenusCloseActiveMenu(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerController* player = PlayerArg(pCtx, pParams[1]))
                menus::menuManager.CloseActiveMenu(player);
            return 0;
        }

        // IMenuInstance::Display: draws the open menu now (it is redrawn every frame anyway).
        cell_t N_MenusRedrawActiveMenu(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* player = PlayerArg(pCtx, pParams[1]);
            if (IMenuInstance* open = player ? menus::menuManager.GetActiveMenu(player) : nullptr)
                open->Display();
            return 0;
        }

        // IMenuInstance::Reset: back to the first page, then drawn.
        cell_t N_MenusResetActiveMenu(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* player = PlayerArg(pCtx, pParams[1]);
            if (IMenuInstance* open = player ? menus::menuManager.GetActiveMenu(player) : nullptr)
            {
                open->Reset();
                open->Display();
            }
            return 0;
        }

        cell_t N_MenusOnKeyPress(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerController* player = PlayerArg(pCtx, pParams[1]))
                menus::menuManager.OnKeyPress(player, pParams[2]);
            return 0;
        }

        const sp_nativeinfo_t g_menuNatives[] = {
            { "CenterHtmlMenu.CenterHtmlMenu", N_MenuNew },
            { "CenterHtmlMenu.SetTitle", N_MenuSetTitle },
            { "CenterHtmlMenu.GetTitle", N_MenuGetTitle },
            { "CenterHtmlMenu.AddMenuOption", N_MenuAddMenuOption },
            { "CenterHtmlMenu.SetCooldownHandlers", N_MenuSetCooldownHandlers },
            { "CenterHtmlMenu.AddMenuOptionWithCooldown", N_MenuAddMenuOptionWithCooldown },
            { "CenterHtmlMenu.ClearOptions", N_MenuClearOptions },
            { "CenterHtmlMenu.OptionCount", N_MenuOptionCount },
            { "CenterHtmlMenu.SetOptionText", N_MenuSetOptionText },
            { "CenterHtmlMenu.GetOptionText", N_MenuGetOptionText },
            { "CenterHtmlMenu.SetOptionDisabled", N_MenuSetOptionDisabled },
            { "CenterHtmlMenu.IsOptionDisabled", N_MenuIsOptionDisabled },
            { "CenterHtmlMenu.SetOptionDisabledEvaluator", N_MenuSetOptionDisabledEvaluator },
            { "CenterHtmlMenu.SetOptionHandler", N_MenuSetOptionHandler },
            { "CenterHtmlMenu.SetOptionTextEvaluator", N_MenuSetOptionTextEvaluator },
            { "CenterHtmlMenu.SetOptionVisibleEvaluator", N_MenuSetOptionVisibleEvaluator },
            { "CenterHtmlMenu.GetOptionSubmenu", N_MenuGetOptionSubmenu },
            { "CenterHtmlMenu.IsOptionText", N_MenuIsOptionText },
            { "CenterHtmlMenu.OnSelect", N_MenuOnSelect },
            { "CenterHtmlMenu.AddSubmenu", N_MenuAddSubmenu },
            { "CenterHtmlMenu.AddText", N_MenuAddText },
            { "CenterHtmlMenu.AddDynamicOption", N_MenuAddDynamicOption },
            { "CenterHtmlMenu.SetOptionFlags", N_MenuSetOptionFlags },
            { "CenterHtmlMenu.GetOptionFlags", N_MenuGetOptionFlags },
            { "CenterHtmlMenu.SetDynamicTitle", N_MenuSetDynamicTitle },
            { "CenterHtmlMenu.OnEnd", N_MenuOnEnd },
            { "CenterHtmlMenu.ItemsPerPage.get", N_MenuItemsPerPageGet },
            { "CenterHtmlMenu.ItemsPerPage.set", N_MenuItemsPerPageSet },
            { "CenterHtmlMenu.Timeout.get", N_MenuTimeoutGet },
            { "CenterHtmlMenu.Timeout.set", N_MenuTimeoutSet },
            { "CenterHtmlMenu.Close", N_MenuClose },
            { "CenterHtmlMenu.IsOpenFor", N_MenuIsOpenFor },
            { "CenterHtmlMenu.PostSelect.get", N_MenuPostSelectGet },
            { "CenterHtmlMenu.PostSelect.set", N_MenuPostSelectSet },
            { "CenterHtmlMenu.ExitButton.get", N_MenuExitButtonGet },
            { "CenterHtmlMenu.ExitButton.set", N_MenuExitButtonSet },
            { "CenterHtmlMenu.SetColor", N_MenuSetColor },
            { "CenterHtmlMenu.GetColor", N_MenuGetColor },
            { "Source2ModMenus.OpenCenterHtmlMenu", N_MenusOpenCenterHtmlMenu },
            { "Source2ModMenus.HasActiveMenu", N_MenusHasActiveMenu },
            { "Source2ModMenus.GetActiveMenu", N_MenusGetActiveMenu },
            { "Source2ModMenus.CloseActiveMenu", N_MenusCloseActiveMenu },
            { "Source2ModMenus.RedrawActiveMenu", N_MenusRedrawActiveMenu },
            { "Source2ModMenus.ResetActiveMenu", N_MenusResetActiveMenu },
            { "Source2ModMenus.OnKeyPress", N_MenusOnKeyPress },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetMenuNatives()
    {
        return g_menuNatives;
    }
}
