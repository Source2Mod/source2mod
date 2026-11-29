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
#include "core/hooks/pluginkhook.h"

#include "core/appsystem/appsystem.h"
#include "utils/log.h"

#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace pluginkhook
{
    namespace
    {
        class PluginKHook final : public KHook::IKHook
        {
        public:
            KHook::HookID_t SetupHook(void* pFunction, void* pContext, void* pRemoved_function, void* pPre, void* pPost, void* pMake_return,
                                      void* pMake_call_original, unsigned int uStack_size, bool bAsync) override
            {
                return Track(KHook::__exported__khook->SetupHook(pFunction, pContext, pRemoved_function, pPre, pPost, pMake_return, pMake_call_original, uStack_size, bAsync));
            }

            KHook::HookID_t SetupVirtualHook(void** ppVtable, int iIndex, void* pContext, void* pRemoved_function, void* pPre, void* pPost, void* pMake_return,
                                             void* pMake_call_original, unsigned int uStack_size, bool bAsync) override
            {
                return Track(KHook::__exported__khook->SetupVirtualHook(ppVtable, iIndex, pContext, pRemoved_function, pPre, pPost, pMake_return, pMake_call_original, uStack_size, bAsync));
            }

            void RemoveHook(KHook::HookID_t uId, bool bAsync, void (*pfnHook_removal_fn)(KHook::HookID_t, void*), void* pContext) override
            {
                if (!bAsync)
                {
                    KHook::__exported__khook->RemoveHook(uId, false, pfnHook_removal_fn, pContext);
                    std::lock_guard guard(m_mutex);
                    m_hooks.erase(uId);
                    return;
                }

                {
                    std::lock_guard guard(m_mutex);
                    // KHook drops the callback of a second removal, and answers
                    // none for a hook it no longer has: ours would wait forever.
                    if (!m_hooks.count(uId) || !m_removing.emplace(uId, Removal{ pfnHook_removal_fn, pContext }).second)
                    {
                        if (pfnHook_removal_fn)
                            pfnHook_removal_fn(uId, pContext);
                        return;
                    }
                }
                KHook::__exported__khook->RemoveHook(uId, true, &OnRemoved, this);
            }

            void* GetContextPtr() override { return KHook::__exported__khook->GetContextPtr(); }
            void* GetOriginalFunction() override { return KHook::__exported__khook->GetOriginalFunction(); }
            void* GetOriginalValuePtr() override { return KHook::__exported__khook->GetOriginalValuePtr(); }
            void* GetOverrideValuePtr() override { return KHook::__exported__khook->GetOverrideValuePtr(); }
            void* GetCurrentValuePtr(bool bPop) override { return KHook::__exported__khook->GetCurrentValuePtr(bPop); }
            void DestroyReturnValue() override { KHook::__exported__khook->DestroyReturnValue(); }
            void* FindOriginal(void* pFunction) override { return KHook::__exported__khook->FindOriginal(pFunction); }
            void* FindOriginalVirtual(void** ppVtable, int iIndex) override { return KHook::__exported__khook->FindOriginalVirtual(ppVtable, iIndex); }
            void* DoRecall(KHook::Action eAction, void* pPtr_to_return, std::size_t uReturn_size, void* pInit_op, void* pDeinit_op) override
            {
                return KHook::__exported__khook->DoRecall(eAction, pPtr_to_return, uReturn_size, pInit_op, pDeinit_op);
            }
            void SaveReturnValue(KHook::Action eAction, void* pPtr_to_return, std::size_t uReturn_size, void* pInit_op, void* pDeinit_op, bool bOriginal) override
            {
                KHook::__exported__khook->SaveReturnValue(eAction, pPtr_to_return, uReturn_size, pInit_op, pDeinit_op, bOriginal);
            }
            void* LookupSignature(void* pStart, std::size_t uSize, const char* pszSignature) override { return KHook::__exported__khook->LookupSignature(pStart, uSize, pszSignature); }
            bool WasOriginalFunctionSkipped() override { return KHook::__exported__khook->WasOriginalFunctionSkipped(); }

            /// What is left when the plugin is done, synchronously: the same as
            /// its own hook objects do when they are destroyed.
            size_t RemoveLeftovers()
            {
                std::vector<KHook::HookID_t> left;
                {
                    std::lock_guard guard(m_mutex);
                    for (const auto id : m_hooks)
                    {
                        if (!m_removing.count(id))
                            left.push_back(id);
                    }
                    for (const auto id : left)
                        m_hooks.erase(id);
                }
                for (const auto id : left)
                    KHook::__exported__khook->RemoveHook(id, false, nullptr, nullptr);
                return left.size();
            }

            bool HasPending()
            {
                std::lock_guard guard(m_mutex);
                return !m_removing.empty();
            }

        private:
            struct Removal
            {
                void (*fn)(KHook::HookID_t, void*);
                void* context;
            };

            KHook::HookID_t Track(KHook::HookID_t uId)
            {
                if (uId != KHook::INVALID_HOOK)
                {
                    std::lock_guard guard(m_mutex);
                    m_hooks.insert(uId);
                }
                return uId;
            }

            // On KHook's delete thread, or inside the call for a hook not yet inserted.
            static void OnRemoved(KHook::HookID_t uId, void* pSelf)
            {
                auto* hook = static_cast<PluginKHook*>(pSelf);
                Removal removal{};
                {
                    std::lock_guard guard(hook->m_mutex);
                    const auto it = hook->m_removing.find(uId);
                    if (it == hook->m_removing.end())
                        return;
                    removal = it->second;
                    hook->m_hooks.erase(uId);
                }
                // Unlocked: it may remove more hooks. Pending until it returned,
                // since it runs in the library.
                if (removal.fn)
                    removal.fn(uId, removal.context);

                std::lock_guard guard(hook->m_mutex);
                hook->m_removing.erase(uId);
            }

            std::mutex m_mutex;
            std::unordered_set<KHook::HookID_t> m_hooks;
            std::unordered_map<KHook::HookID_t, Removal> m_removing;
        };

        // Never freed before the core goes: the plugin's own hook objects still
        // reach this when its library closes, after everything else of it is gone.
        std::mutex s_mutex;
        std::unordered_map<PluginId, std::unique_ptr<PluginKHook>> s_hooks;

        PluginKHook* Find(PluginId iOwner)
        {
            std::lock_guard guard(s_mutex);
            const auto it = s_hooks.find(iOwner);
            return it != s_hooks.end() ? it->second.get() : nullptr;
        }

        class PluginKHookSystem final : public appsystem::ISource2ModAppSystem
        {
            appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::PluginKHook; }
            void RemoveAllForPlugin(PluginId iId) override
            {
                auto* hook = Find(iId);
                if (!hook)
                    return;

                if (const size_t left = hook->RemoveLeftovers())
                    FP_WARN("Plugin {} left {} KHook hook(s) behind, removed them.", iId, left);
            }
        } s_system;
    }

    KHook::IKHook* ForPlugin(PluginId iOwner)
    {
        if (iOwner == 0)
            return KHook::__exported__khook;

        std::lock_guard guard(s_mutex);
        auto& hook = s_hooks[iOwner];
        if (!hook)
            hook = std::make_unique<PluginKHook>();
        return hook.get();
    }

    bool HasPendingRemovals(PluginId iOwner)
    {
        auto* hook = Find(iOwner);
        return hook && hook->HasPending();
    }

    void WaitForRemovals(PluginId iOwner)
    {
        // KHook's delete thread looks every 5 ms.
        while (HasPendingRemovals(iOwner))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
