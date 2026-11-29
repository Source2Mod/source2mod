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
 * As a special exception, Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl gives
 * you permission to link the code of this program (as well as its derivative
 * works) to "Counter-Strike 2," "Source 2," "Steam," and any Game MODs or
 * server software running on software by Valve Corporation. You must obey the
 * GNU General Public License in all respects for all other code used.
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
#include "core/ui/slotinput.h"

#include <source2mod/ISource2ModHooks.h>

#include "core/runtime/slowguard.h"

#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

class CEntityInstance;

/*
 * ISource2ModHooks: the registry every hook point shares (PointList: the
 * handlers of one point with their target and filter, and the dispatch over
 * them) and the manager that hands Hook() to the right kind:
 *   - game functions: gamehooks.cpp (one detour per function);
 *   - engine callbacks and entity events: lists here, dispatched from the
 *     core's own hooks (virtualhooks.cpp, inlinehooks.cpp);
 *   - functions: dynamichooks.cpp.
 */
namespace hooks
{
    /// A HookTarget the core keeps (the class name copied).
    struct StoredTarget
    {
        HookTarget::Kind kind = HookTarget::Kind::All;
        const void* instance = nullptr;
        std::string className;

        static StoredTarget From(const HookTarget& t);
    };

    /// A HookFilter the core keeps.
    struct StoredFilter
    {
        std::string designerName;
        std::string name;

        static StoredFilter From(const HookFilter& f);
    };

    /// What a call is about, for the target and filter checks.
    struct Subject
    {
        const void* object = nullptr;           // compared with Instance / Class targets
        CEntityInstance* entity = nullptr;      // its designer name, for HookFilter::designerName
        const char* name = nullptr;             // the output / input, for HookFilter::name
    };

    Source2ModHookId NextId();

    /// Whether @p object is @p className or derives from it (RTTI; cached per vtable).
    bool IsA(const void* pObject, const std::string& strClassName);

    bool Matches(const StoredTarget& target, const StoredFilter& filter, const Subject& subject);

    // "s2m hookdebug": part of the point names whose calls are logged, "all", or off.
    // "slotinput" logs who removes a menu-key fake, with the stack (slotinput.cpp).
    void SetHookDebug(const char* pszName);
    const char* GetHookDebug();
    bool DebugOn(const char* pszPointName);
    std::string OwnerName(PluginId iOwner);
    const char* ActionName(Action a);

    template <typename CONTEXT>
    struct Entry
    {
        Source2ModHookId id;
        PluginId owner;
        HookHandler<CONTEXT> handler;
        StoredTarget target;
        StoredFilter filter;
    };

    /// What every list of handlers can be asked without its context type.
    class IPointList
    {
    public:
        virtual ~IPointList() = default;
        virtual bool Remove(Source2ModHookId iId) = 0;
        virtual void RemoveOwner(PluginId iOwner) = 0;
        /// Drops the hooks on HookTarget::Instance(instance).
        virtual void RemoveInstance(const void* pInstance) = 0;
        virtual bool Empty() const = 0;
    };

    /// The handlers of one point, pre and post, and the dispatch over them:
    /// Supersede stops the chain, otherwise the strongest answer wins.
    template <typename CONTEXT>
    class PointList final : public IPointList
    {
    public:
        Source2ModHookId Add(PluginId iOwner, HookHandler<CONTEXT> handler, bool bPost, const HookTarget& target, const HookFilter& filter)
        {
            const Source2ModHookId id = NextId();
            (bPost ? m_post : m_pre).push_back({ id, iOwner, std::move(handler), StoredTarget::From(target), StoredFilter::From(filter) });
            return id;
        }

        bool Remove(Source2ModHookId iId) override
        {
            const auto match = [iId](const Entry<CONTEXT>& e) { return e.id == iId; };
            return std::erase_if(m_pre, match) + std::erase_if(m_post, match) > 0;
        }

        void RemoveOwner(PluginId iOwner) override
        {
            const auto match = [iOwner](const Entry<CONTEXT>& e) { return e.owner == iOwner; };
            std::erase_if(m_pre, match);
            std::erase_if(m_post, match);
        }

        void RemoveInstance(const void* pInstance) override
        {
            const auto match = [pInstance](const Entry<CONTEXT>& e)
            {
                return e.target.kind == HookTarget::Kind::Instance && e.target.instance == pInstance;
            };
            std::erase_if(m_pre, match);
            std::erase_if(m_post, match);
        }

        bool Empty() const override { return m_pre.empty() && m_post.empty(); }
        bool Has(bool bPost) const { return !(bPost ? m_post : m_pre).empty(); }

        /// APPLY(ctx, value) takes a value a handler returned with its
        /// action into ctx.result, before the next handler runs.
        template <typename APPLY>
        Action Dispatch(CONTEXT& ctx, bool bPost, const Subject& subject, const char* pszPointName, APPLY&& apply) const
        {
            // The menus' fakes are not for plugins: nothing about one reaches a
            // handler (its creation, spawn, parenting, removal, or a call on it),
            // and while a pack has them in m_hMyWeapons they are out for the call.
            // A function hook on a fake (its own think) has it as the object only;
            // IsFake compares pointers, so an object that is no entity never matches.
            if (slotinput::InOwnEntityWork() || (subject.entity && slotinput::IsFake(subject.entity)) ||
                (subject.object && slotinput::IsFake(static_cast<const CEntityInstance*>(subject.object))))
                return Action::Ignore;
            slotinput::HiddenFromPlugins hidden;

            // A copy: a handler may unhook from inside itself.
            const auto list = bPost ? m_post : m_pre;
            Action result = Action::Ignore;

            for (const auto& e : list)
            {
                if (!Matches(e.target, e.filter, subject))
                    continue;

                Action a;
                {
                    ::slow::Guard slowGuard("hook handler", pszPointName, e.owner);
                    const auto answer = e.handler(ctx, bPost);
                    a = answer.action;
                    if constexpr (!std::is_void_v<typename CONTEXT::Return>)
                    {
                        if (answer.hasValue && a != Action::Ignore)
                            apply(ctx, answer.value);
                    }
                }

                if (DebugOn(pszPointName))
                    LogAnswer(pszPointName, bPost, e.owner, a);

                if (a == Action::Supersede)
                    return a;
                if (static_cast<int>(a) > static_cast<int>(result))
                    result = a;
            }
            return result;
        }

        /// A point without a return value, or one whose result field the
        /// handler sets itself.
        Action Dispatch(CONTEXT& ctx, bool bPost, const Subject& subject, const char* pszPointName) const
        {
            return Dispatch(ctx, bPost, subject, pszPointName, [](CONTEXT& c, const auto& value)
            {
                if constexpr (!std::is_void_v<typename CONTEXT::Return>)
                    c.result = value;
            });
        }

    private:
        static void LogAnswer(const char* pszPointName, bool bPost, PluginId iOwner, Action a);

        std::vector<Entry<CONTEXT>> m_pre;
        std::vector<Entry<CONTEXT>> m_post;
    };

    void LogHookAnswer(const char* pszPointName, bool bPost, PluginId iOwner, Action a);

    template <typename CONTEXT>
    void PointList<CONTEXT>::LogAnswer(const char* pszPointName, bool bPost, PluginId iOwner, Action a)
    {
        LogHookAnswer(pszPointName, bPost, iOwner, a);
    }

    class HooksManager final : public ISource2ModHooks, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Hooks; }

        HooksManager();

        Source2ModHookId AddHook(HookPointId ePoint, ISource2ModFunction* pFunction, const HookTarget& target,
                                 const HookFilter& filter, const void* pHandler, bool bPost) override;
        bool Unhook(Source2ModHookId iId) override;
        bool IsAvailable(HookPointId ePoint) override;

        /// Hook() with the owner given: the SourcePawn natives, whose
        /// handlers are the core's code.
        Source2ModHookId AddHookFor(PluginId iOwner, HookPointId ePoint, ISource2ModFunction* pFunction, const HookTarget& target,
                                    const HookFilter& filter, const void* pHandler, bool bPost);

        void RemoveAllForPlugin(PluginId iId) override;
        void RemoveInstance(const void* pInstance);

        /// The list of an engine or entity point.
        template <typename CONTEXT>
        PointList<CONTEXT>& List(HookPointId ePoint)
        {
            return *static_cast<PointList<CONTEXT>*>(m_lists.at(ePoint).get());
        }

        /// Runs an engine or entity point's handlers; Ignore when it has none.
        template <typename CONTEXT>
        Action Dispatch(HookPointId ePoint, CONTEXT& ctx, bool bPost, const Subject& subject = {})
        {
            auto& list = List<CONTEXT>(ePoint);
            if (!list.Has(bPost))
                return Action::Ignore;
            return list.Dispatch(ctx, bPost, subject, PointName(ePoint));
        }

        static const char* PointName(HookPointId ePoint);

    private:
        std::unordered_map<HookPointId, std::unique_ptr<IPointList>> m_lists;
    };

    extern HooksManager hooksManager;

    /// An object is going away (an entity deleted): every hook on
    /// HookTarget::Instance(it) goes with it.
    void ForgetInstance(const void* pInstance);
}
