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
 * The handle table. Numbers are SourceMod's shape: the slot in the low 16
 * bits, a serial above it, so a handle that was freed and whose slot was
 * reused reads as "changed" instead of reaching the new object.
 */
#include "handles.h"

#include <algorithm>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        constexpr uint32_t kIndexBits = 16;
        constexpr uint32_t kIndexMask = (1u << kIndexBits) - 1;
        constexpr uint32_t kSerialMask = 0x7FFF;    // keeps the handle positive
    }

    HandleSystem& Handles()
    {
        static HandleSystem* s_handles = new HandleSystem();
        return *s_handles;
    }

    HandleType HandleSystem::CreateType(const char* pszName, std::function<void(void*)> destroy, HandleType nParent,
                                        bool bClosable, PluginId nOwner)
    {
        HandleTypeInfo info;
        info.name = pszName ? pszName : "";
        info.parent = nParent;
        info.destroy = std::move(destroy);
        info.closable = bClosable;
        info.owner = nOwner;
        info.alive = true;
        m_types.push_back(std::move(info));
        return static_cast<HandleType>(m_types.size() - 1);
    }

    HandleType HandleSystem::FindType(const char* pszName) const
    {
        for (size_t i = 1; i < m_types.size(); i++)
            if (m_types[i].alive && m_types[i].name == pszName)
                return static_cast<HandleType>(i);
        return 0;
    }

    const HandleTypeInfo* HandleSystem::TypeInfo(HandleType nType) const
    {
        if (nType == 0 || nType >= m_types.size() || !m_types[nType].alive)
            return nullptr;
        return &m_types[nType];
    }

    cell_t HandleSystem::Encode(uint32_t nIndex) const
    {
        return static_cast<cell_t>(((m_entries[nIndex].serial & kSerialMask) << kIndexBits) | nIndex);
    }

    cell_t HandleSystem::Create(HandleType nType, void* pObject, PluginId nOwner)
    {
        if (!TypeInfo(nType))
            return kInvalidHandle;

        uint32_t index;
        if (!m_free.empty())
        {
            index = m_free.back();
            m_free.pop_back();
        }
        else
        {
            if (m_entries.size() > kIndexMask)
                return kInvalidHandle;
            m_entries.emplace_back();
            index = static_cast<uint32_t>(m_entries.size() - 1);
        }

        Entry& e = m_entries[index];
        e.serial = (e.serial + 1) & kSerialMask;
        if (e.serial == 0)
            e.serial = 1;
        e.object = new Object{ nType, pObject, 1 };
        e.owner = nOwner;
        e.order = ++m_order;
        return Encode(index);
    }

    HandleSystem::Entry* HandleSystem::Lookup(cell_t nHandle, HandleError* pError) const
    {
        auto fail = [pError](HandleError e) -> Entry*
        {
            if (pError)
                *pError = e;
            return nullptr;
        };

        if (nHandle <= 0)
            return fail(HandleError::Index);

        const uint32_t index = static_cast<uint32_t>(nHandle) & kIndexMask;
        const uint32_t serial = (static_cast<uint32_t>(nHandle) >> kIndexBits) & kSerialMask;
        if (index == 0 || index >= m_entries.size())
            return fail(HandleError::Index);

        Entry& e = m_entries[index];
        if (!e.object)
            return fail(HandleError::Freed);
        if (e.serial != serial)
            return fail(HandleError::Changed);

        if (pError)
            *pError = HandleError::None;
        return &e;
    }

    bool HandleSystem::TypeMatches(HandleType nGiven, HandleType nWanted) const
    {
        if (nWanted == 0)
            return true;
        for (HandleType t = nGiven; t != 0 && t < m_types.size(); t = m_types[t].parent)
            if (t == nWanted)
                return true;
        return false;
    }

    void* HandleSystem::Read(cell_t nHandle, HandleType nType, HandleError* pError) const
    {
        Entry* e = Lookup(nHandle, pError);
        if (!e)
            return nullptr;
        if (!TypeMatches(e->object->type, nType))
        {
            if (pError)
                *pError = HandleError::Type;
            return nullptr;
        }
        return e->object->ptr;
    }

    HandleType HandleSystem::TypeOf(cell_t nHandle) const
    {
        Entry* e = Lookup(nHandle, nullptr);
        return e ? e->object->type : 0;
    }

    bool HandleSystem::OwnerOf(cell_t nHandle, PluginId* pOwner) const
    {
        Entry* e = Lookup(nHandle, nullptr);
        if (!e)
            return false;
        *pOwner = e->owner;
        return true;
    }

    HandleError HandleSystem::Free(cell_t nHandle, PluginId nBy, bool bForce)
    {
        HandleError error;
        Entry* e = Lookup(nHandle, &error);
        if (!e)
            return error;

        if (!bForce)
        {
            const HandleTypeInfo& info = m_types[e->object->type];
            if (!info.closable || e->owner != nBy)
                return HandleError::Access;
        }

        // The slot is free before the destructor runs: it may free other
        // handles (a timer's data pack) or this one again (a timer that is
        // told to stop while it closes), and must find this one gone.
        Object* object = e->object;
        const uint32_t index = static_cast<uint32_t>(nHandle) & kIndexMask;
        e->object = nullptr;
        e->owner = 0;
        m_free.push_back(index);

        if (--object->refs == 0)
        {
            // A copy: the destructor may register a type and move m_types.
            const auto destroy = m_types[object->type].destroy;
            if (destroy && object->ptr)
                destroy(object->ptr);
            delete object;
        }
        return HandleError::None;
    }

    cell_t HandleSystem::Clone(cell_t nHandle, PluginId nNewOwner, HandleError* pError)
    {
        Entry* e = Lookup(nHandle, pError);
        if (!e)
            return kInvalidHandle;

        if (!m_types[e->object->type].closable)
        {
            if (pError)
                *pError = HandleError::Access;
            return kInvalidHandle;
        }

        Object* object = e->object;
        const cell_t clone = Create(object->type, nullptr, nNewOwner);
        if (clone == kInvalidHandle)
        {
            if (pError)
                *pError = HandleError::Limit;
            return kInvalidHandle;
        }

        // Create() made a fresh object; point the slot at the shared one.
        Entry& c = m_entries[static_cast<uint32_t>(clone) & kIndexMask];
        delete c.object;
        c.object = object;
        object->refs++;
        return clone;
    }

    void HandleSystem::RemoveAllForPlugin(PluginId nOwner)
    {
        // Types whose destructor lives in this plugin's code take every handle
        // of theirs along, whoever holds them.
        std::vector<HandleType> dying;
        for (size_t t = 1; t < m_types.size(); t++)
            if (m_types[t].alive && nOwner != 0 && m_types[t].owner == nOwner)
                dying.push_back(static_cast<HandleType>(t));

        // Newest first, as SourceMod does: what was made later may hold what
        // was made earlier (a timer with a data pack), not the other way round.
        std::vector<std::pair<uint64_t, cell_t>> doomed;
        for (uint32_t i = 1; i < m_entries.size(); i++)
        {
            const Entry& e = m_entries[i];
            if (!e.object)
                continue;
            const bool ofDyingType = std::find(dying.begin(), dying.end(), e.object->type) != dying.end();
            if (e.owner == nOwner || ofDyingType)
                doomed.emplace_back(e.order, Encode(i));
        }
        std::sort(doomed.begin(), doomed.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

        for (const auto& [order, handle] : doomed)
            Free(handle, nOwner, true);

        for (HandleType t : dying)
        {
            m_types[t].alive = false;
            m_types[t].destroy = nullptr;
        }
    }

    size_t HandleSystem::CountOwned(PluginId nOwner) const
    {
        size_t n = 0;
        for (size_t i = 1; i < m_entries.size(); i++)
            if (m_entries[i].object && m_entries[i].owner == nOwner)
                n++;
        return n;
    }

    cell_t ReportHandleError(IPluginContext* pCtx, cell_t nHandle, HandleError eError)
    {
        if (eError == HandleError::Access)
            return pCtx->ThrowNativeError("Handle %x cannot be closed or cloned by this plugin (error %d)", nHandle, static_cast<int>(eError));
        return pCtx->ThrowNativeError("Invalid Handle %x (error %d)", nHandle, static_cast<int>(eError));
    }

    void* ReadHandle(IPluginContext* pCtx, cell_t nHandle, HandleType nType, HandleError* pError)
    {
        HandleError err;
        void* object = Handles().Read(nHandle, nType, &err);
        if (pError)
            *pError = err;
        if (!object)
            ReportHandleError(pCtx, nHandle, err == HandleError::None ? HandleError::Parameter : err);
        return object;
    }

    const CoreHandleTypes& Types()
    {
        static CoreHandleTypes s_types = []
        {
            HandleSystem& hs = Handles();
            auto owned = [](void* p) { delete static_cast<HandleObject*>(p); };

            CoreHandleTypes t{};
            t.plugin = hs.CreateType("Plugin", nullptr, 0, false);
            t.timer = hs.CreateType("Timer", owned);
            t.event = hs.CreateType("Event", nullptr, 0, false);
            t.arrayList = hs.CreateType("ArrayList", owned);
            t.arrayStack = hs.CreateType("ArrayStack", owned);
            t.stringMap = hs.CreateType("StringMap", owned);
            t.snapshot = hs.CreateType("StringMapSnapshot", owned);
            t.dataPack = hs.CreateType("DataPack", owned);
            t.conVar = hs.CreateType("ConVar", nullptr, 0, false);
            t.forward = hs.CreateType("Forward", owned);
            // Kept by the core and handed out again for the same object.
            t.schemaObject = hs.CreateType("SchemaObject", owned, 0, false);
            return t;
        }();
        return s_types;
    }
}
