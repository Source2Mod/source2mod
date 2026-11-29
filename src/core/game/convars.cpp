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
#include "core/game/convars.h"
#include "core/game/clients.h"
#include "core/game/commands.h"

#include "core/hooks/hookid.h"
#include "core/plugins/pluginapi.h"
#include "core/data/coreconfig.h"
#include "core/runtime/shared.h"
#include "utils/log.h"

#include <algorithm>

// ---- Flag setter compatible with various SDKs ----
template <typename T>
concept HasAddClear = requires(T* t, uint64_t f)
{
    t->AddFlags(f);
    t->ClearFlags(f);
};

template <typename T>
concept HasAddRemove = requires(T* t, uint64_t f)
{
    t->AddFlags(f);
    t->RemoveFlags(f);
};

template <typename T>
concept HasSetFlagBit = requires(T* t, uint64_t f)
{
    t->SetFlag(f, true);
    t->SetFlag(f, false);
};

template <typename T>
void SetAllFlagsCompat(T* pData, uint64_t uDesired)
{
    uint64_t cur = pData->GetFlags();
    uint64_t add = uDesired & ~cur;
    uint64_t rem = cur & ~uDesired;

    if constexpr (HasAddClear<T>)
    {
        if (add) pData->AddFlags(add);
        if (rem) pData->ClearFlags(rem);
    }
    else if constexpr (HasAddRemove<T>)
    {
        if (add) pData->AddFlags(add);
        if (rem) pData->RemoveFlags(rem);
    }
    else if constexpr (HasSetFlagBit<T>)
    {
        // Fallback: set/clear bitwise
        for (int i = 0; i < 64; i++)
        {
            uint64_t bit = (1ULL << i);
            bool want = (uDesired & bit) != 0;
            pData->SetFlag(bit, want);
        }
    }
    else
    {
        static_assert(sizeof(T) == 0, "ConVarData hat keine passende Flags-API (Add/Clear/Remove/SetFlag).");
    }
}

#define CHECK_REF_RET(ref, ret) \
    if (!ref.IsValidRef()) { \
        FP_ERROR("Invalid convar access index."); \
        return ret; \
    }

#define CHECK_DATA_RET(ref, idx, ret) \
    if (!ref.IsConVarDataValid()) { \
        FP_ERROR("Convar data invalid for {}", idx); \
        return ret; \
    }

#define CHECK_REF(ref) \
    if (!ref.IsValidRef()) { \
        FP_ERROR("Invalid convar access index."); \
        return; \
    }

#define CHECK_DATA(ref, idx) \
    if (!ref.IsConVarDataValid()) { \
        FP_ERROR("Convar data invalid for {}", idx); \
        return; \
    }

// min/max are only read when their flag is set: callers pass nullptr for a
// bound they do not want, and CConVar ignores the value in that case anyway.
#define CREATE_CVAR(type) \
{ \
    auto created = new CConVar<type>(name, flags, help, *(const type*)def, \
        hasMin, hasMin ? *(const type*)min : type{}, \
        hasMax, hasMax ? *(const type*)max : type{}); \
    return created->GetAccessIndex(); \
}

namespace convars
{
    ConVarsManager convarsManager;

    uint16 ConVarsManager::GetConvarAccessIndexByName(const char* pszName)
    {
        ConVarRef ref(pszName);
        // 0 is a real ConVar, so "not found" has to be the engine's own sentinel.
        return ref.IsValidRef() ? ref.GetAccessIndex() : SOURCE2MOD_INVALID_CONVAR_INDEX;
    }

    ConVarRefAbstract ConVarsManager::GetConvarRef(uint16 uAccessIndex)
    {
        return ConVarRefAbstract(uAccessIndex);
    }

    const char* ConVarsManager::GetName(uint16 uAccessIndex)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, "");

        return ref.GetName();
    }

    const char* ConVarsManager::GetHelpText(uint16 uAccessIndex)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, "");

        return ref.GetHelpText();
    }

    EConVarType ConVarsManager::GetType(uint16 uAccessIndex)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, EConVarType_Int32);

        return ref.GetType();
    }

    uint64 ConVarsManager::GetFlags(uint16 uAccessIndex)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, 0);

        return ref.GetFlags();
    }

    void ConVarsManager::SetFlags(uint16 uAccessIndex, uint64 uFlags)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        SetAllFlagsCompat(ref.GetConVarData(), uFlags);
    }

    void* ConVarsManager::GetValueAddress(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, nullptr);
        CHECK_DATA_RET(ref, uAccessIndex, nullptr);

        return ref.GetConVarData()->ValueOrDefault(slot);
    }

    const char* ConVarsManager::GetString(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, "");
        CHECK_DATA_RET(ref, uAccessIndex, "");

        thread_local static std::string buffer;

        CBufferString buf;
        ref.GetValueAsString(buf, slot);
        buffer = buf.Get();

        return buffer.c_str();
    }

    void ConVarsManager::SetString(uint16 uAccessIndex, const char* pszValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetString(pszValue, slot);
    }

    bool ConVarsManager::GetBool(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, false);
        CHECK_DATA_RET(ref, uAccessIndex, false);

        return ref.GetAs<bool>(slot);
    }

    int32 ConVarsManager::GetInt(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, 0);
        CHECK_DATA_RET(ref, uAccessIndex, 0);

        return ref.GetAs<int32>(slot);
    }

    float ConVarsManager::GetFloat(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, 0);
        CHECK_DATA_RET(ref, uAccessIndex, 0);

        return ref.GetAs<float>(slot);
    }

    double ConVarsManager::GetDouble(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, 0);
        CHECK_DATA_RET(ref, uAccessIndex, 0);

        return ref.GetAs<double>(slot);
    }

    void ConVarsManager::SetBool(uint16 uAccessIndex, bool bValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<bool>(bValue, slot);
    }

    void ConVarsManager::SetInt(uint16 uAccessIndex, int32 iValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<int32>(iValue, slot);
    }

    void ConVarsManager::SetFloat(uint16 uAccessIndex, float flValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<float>(flValue, slot);
    }

    void ConVarsManager::SetDouble(uint16 uAccessIndex, double flValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<double>(flValue, slot);
    }

    Vector2D ConVarsManager::GetVector2(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, Vector2D{});
        CHECK_DATA_RET(ref, uAccessIndex, Vector2D{});

        return ref.GetAs<Vector2D>(slot);
    }

    Vector ConVarsManager::GetVector3(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, Vector{});
        CHECK_DATA_RET(ref, uAccessIndex, Vector{});

        return ref.GetAs<Vector>(slot);
    }

    Vector4D ConVarsManager::GetVector4(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, Vector4D{});
        CHECK_DATA_RET(ref, uAccessIndex, Vector4D{});

        return ref.GetAs<Vector4D>(slot);
    }

    QAngle ConVarsManager::GetQAngle(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, QAngle{});
        CHECK_DATA_RET(ref, uAccessIndex, QAngle{});

        return ref.GetAs<QAngle>(slot);
    }

    Color ConVarsManager::GetColor(uint16 uAccessIndex, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF_RET(ref, Color{});
        CHECK_DATA_RET(ref, uAccessIndex, Color{});

        return ref.GetAs<Color>(slot);
    }

    void ConVarsManager::SetVector2(uint16 uAccessIndex, const Vector2D& vecValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<Vector2D>(vecValue, slot);
    }

    void ConVarsManager::SetVector3(uint16 uAccessIndex, const Vector& vecValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<Vector>(vecValue, slot);
    }

    void ConVarsManager::SetVector4(uint16 uAccessIndex, const Vector4D& vecValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<Vector4D>(vecValue, slot);
    }

    void ConVarsManager::SetQAngle(uint16 uAccessIndex, const QAngle& angValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<QAngle>(angValue, slot);
    }

    void ConVarsManager::SetColor(uint16 uAccessIndex, const Color& clrValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        ref.SetAs<Color>(clrValue, slot);
    }

    void ConVarsManager::GetValue(uint16 uAccessIndex, void* pOutValue, CSplitScreenSlot slot)
    {
        if (!pOutValue)
        {
            FP_ERROR("GetValue: outValue is null");
            return;
        }

        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        auto addr = ref.GetConVarData()->ValueOrDefault(slot);
        if (!addr)
        {
            FP_ERROR("GetValue: value address null for {}", uAccessIndex);
            return;
        }

        std::memcpy(pOutValue, addr, sizeof(CVValue_t));
    }

    void ConVarsManager::SetValue(uint16 uAccessIndex, const void* pValue, CSplitScreenSlot slot)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);
        CHECK_DATA(ref, uAccessIndex);

        switch (ref.GetType())
        {
        case EConVarType_Int16:   ref.SetAs<int16>(*(int16*)pValue, slot); break;
        case EConVarType_UInt16:  ref.SetAs<uint16>(*(uint16*)pValue, slot); break;
        case EConVarType_UInt32:  ref.SetAs<uint32>(*(uint32*)pValue, slot); break;
        case EConVarType_Int32:   ref.SetAs<int32>(*(int32*)pValue, slot); break;
        case EConVarType_UInt64:  ref.SetAs<uint64>(*(uint64*)pValue, slot); break;
        case EConVarType_Int64:   ref.SetAs<int64>(*(int64*)pValue, slot); break;
        case EConVarType_Bool:    ref.SetAs<bool>(*(bool*)pValue, slot); break;
        case EConVarType_Float32: ref.SetAs<float>(*(float*)pValue, slot); break;
        case EConVarType_Float64: ref.SetAs<double>(*(double*)pValue, slot); break;

        case EConVarType_String:
            ref.SetString((const char*)pValue, slot);
            break;

        case EConVarType_Vector2:
            ref.SetAs<Vector2D>(*(Vector2D*)pValue, slot);
            break;

        case EConVarType_Vector3:
            ref.SetAs<Vector>(*(Vector*)pValue, slot);
            break;

        case EConVarType_Vector4:
            ref.SetAs<Vector4D>(*(Vector4D*)pValue, slot);
            break;

        case EConVarType_Qangle:
            ref.SetAs<QAngle>(*(QAngle*)pValue, slot);
            break;

        default:
            FP_ERROR("Unsupported convar type: {}", (int)ref.GetType());
            break;
        }
    }

    uint16 ConVarsManager::CreateConVar(const char* name, EConVarType eType, const char* help,
                                        uint64 flags, bool hasMin, bool hasMax,
                                        void* def, const void* min, const void* max)
    {
        ConVarRef ref(name);
        if (ref.IsValidRef())
        {
            FP_ERROR("ConVar '{}' already exists", name);
            return ref.GetAccessIndex();
        }

        if (!name || (!def && eType != EConVarType_String) || (hasMin && !min) || (hasMax && !max))
        {
            FP_ERROR("CreateConVar '{}': missing name, default or an enabled min/max value", name ? name : "");
            return SOURCE2MOD_INVALID_CONVAR_INDEX;
        }

        switch (eType)
        {
        case EConVarType_Int16: CREATE_CVAR(int16);
        case EConVarType_UInt16: CREATE_CVAR(uint16);
        case EConVarType_UInt32: CREATE_CVAR(uint32);
        case EConVarType_Int32: CREATE_CVAR(int32);
        case EConVarType_UInt64: CREATE_CVAR(uint64);
        case EConVarType_Int64: CREATE_CVAR(int64);
        case EConVarType_Bool: CREATE_CVAR(bool);
        case EConVarType_Float32: CREATE_CVAR(float);
        case EConVarType_Float64: CREATE_CVAR(double);

        case EConVarType_String:
            {
                auto created = new CConVar<CUtlString>(
                    name, flags, help,
                    (const char*)def,
                    hasMin, (const char*)min,
                    hasMax, (const char*)max
                );
                return created->GetAccessIndex();
            }

        case EConVarType_Vector2: CREATE_CVAR(Vector2D);
        case EConVarType_Vector3: CREATE_CVAR(Vector);
        case EConVarType_Vector4: CREATE_CVAR(Vector4D);
        case EConVarType_Qangle: CREATE_CVAR(QAngle);
        case EConVarType_Color: CREATE_CVAR(Color);

        default:
            FP_ERROR("Unsupported convar type: {}", (int)eType);
            return SOURCE2MOD_INVALID_CONVAR_INDEX;
        }
    }

    void ConVarsManager::DeleteConVar(uint16 uAccessIndex)
    {
        auto ref = GetRef(uAccessIndex);
        CHECK_REF(ref);

        auto data = ref.GetConVarData();
        if (!data)
        {
            FP_ERROR("Convar data null for {}", uAccessIndex);
            return;
        }

        data->Invalidate();
    }

    void ConVarsManager::UnlockConVars()
    {
        if (coreconfig::coreConfig.UnlockConVars)
        {
            for (ConVarRefAbstract ref(ConVarRef((uint16)0)); ref.IsValidRef(); ref = ConVarRefAbstract(ConVarRef(ref.GetAccessIndex() + 1)))
            {
                if (!ref.IsFlagSet(FCVAR_HIDDEN | FCVAR_DEVELOPMENTONLY)) continue;
                ref.RemoveFlags(FCVAR_HIDDEN | FCVAR_DEVELOPMENTONLY);
            }
        }
    }

    /* =========================
    Change callbacks
    ========================= */

    // ICvar only takes a plain function pointer, and keeps one list of them for
    // the whole process. So the manager installs exactly one -- this -- and fans
    // out from there, which is what lets a plugin register a capturing lambda.
    // The last parameter is void* in older hl2sdk and ConVarUserInfoSet_t* since
    // 5fc47fd; a template lets FnChangeCallbackGlobal_t pick whichever it is.
    template <typename TUserInfo>
    static void OnGlobalConVarChanged(ConVarRefAbstract* pRef, CSplitScreenSlot nSlot,
                                      const char* pszNewValue, const char* pszOldValue, TUserInfo /*userinfo*/)
    {
        convarsManager.DispatchConVarChange(pRef, nSlot, pszNewValue, pszOldValue);
    }

    void ConVarsManager::EnsureGlobalCallbackInstalled()
    {
        if (m_bGlobalCallbackInstalled || !g_pCVar)
            return;

        g_pCVar->InstallGlobalChangeCallback(OnGlobalConVarChanged);
        m_bGlobalCallbackInstalled = true;
    }

    void ConVarsManager::RemoveGlobalCallbackIfIdle()
    {
        // Nothing left to fan out to -- stop paying for the callback.
        if (!m_bGlobalCallbackInstalled || !m_changeHandlers.empty() || !g_pCVar)
            return;

        g_pCVar->RemoveGlobalChangeCallback(OnGlobalConVarChanged);
        m_bGlobalCallbackInstalled = false;
    }

    Source2ModConVarHookId ConVarsManager::HookConVarChange(PluginId iOwner, ConVarChangeHandler handler)
    {
        if (!handler)
            return 0;

        const Source2ModHookId id = hookid::Next();
        m_changeHandlers.push_back({ iOwner, std::move(handler), id });
        EnsureGlobalCallbackInstalled();
        return id;
    }

    bool ConVarsManager::UnhookConVarChange(PluginId iOwner, const ConVarChangeHandler& handler)
    {
        if (!handler.HasIdentity())
            return false;

        const bool found = std::erase_if(m_changeHandlers, [iOwner, &handler](const ConVarChangeEntry& e)
        {
            return e.owner == iOwner && handler.SameAs(e.handler);
        }) > 0;

        RemoveGlobalCallbackIfIdle();
        return found;
    }

    bool ConVarsManager::UnhookConVarChangeId(Source2ModHookId iId)
    {
        const bool found = std::erase_if(m_changeHandlers, [iId](const ConVarChangeEntry& e) { return e.id == iId; }) > 0;
        RemoveGlobalCallbackIfIdle();
        return found;
    }

    void ConVarsManager::DispatchConVarChange(ConVarRefAbstract* pRef, CSplitScreenSlot slot,
                                              const char* pszNewValue, const char* pszOldValue)
    {
        if (m_changeHandlers.empty())
            return;

        // Copied first: a handler is free to register or drop one, either of which
        // would move the vector out from under an iterator.
        const std::vector<ConVarChangeEntry> handlers = m_changeHandlers;

        for (const auto& entry : handlers)
            entry.handler(pRef, slot, pszNewValue, pszOldValue);
    }

    void ConVarsManager::TrackConVar(PluginId iOwner, ConVarRefAbstract* pRef)
    {
        if (pRef && pRef->IsValidRef())
            m_pluginConVars.push_back({ iOwner, *pRef, pRef });
    }

    void ConVarsManager::TrackConCommand(PluginId iOwner, ConCommandRef* pRef)
    {
        if (pRef && pRef->IsValidRef())
            m_pluginConCommands.push_back({ iOwner, *pRef, pRef });
    }

    int ConVarsManager::QueryClientConVar(CPlayerSlot slot, const char* pszName, ClientConVarQueryCallback callback)
    {
        return clients::clientsManager.QueryClientConVar(slot, pszName, std::move(callback));
    }

    bool ConVarsManager::ReplicateConVar(CPlayerSlot slot, const char* pszName, const char* pszValue)
    {
        return clients::clientsManager.ReplicateConVar(slot, pszName, pszValue);
    }

    void ConVarsManager::RemoveAllForPlugin(PluginId iId)
    {
        std::erase_if(m_changeHandlers, [iId](const ConVarChangeEntry& e)
        {
            return e.owner == iId;
        });

        RemoveGlobalCallbackIfIdle();

        // The engine has no real unregister, so a plugin's ConVar / ConCommand
        // is taken out by hand: callbacks off (and a ConVar's data invalidated,
        // as Metamod's META_CONVAR_REGISTER does), then out of CCvar's name table
        // and its list, so the plugin loading again registers it anew and
        // find/cvarlist do not meet the old entry. Metamod's way alone (hide,
        // keep the entry) leaves a reloaded command dead: the hidden one keeps
        // the name. Where CCvar's table does not look as expected the entry is
        // only hidden. The slot is free afterwards, so the plugin's own ref is
        // invalidated too -- its destructor at dlclose would unregister it again.
        std::erase_if(m_pluginConVars, [iId](PluginConVar& entry)
        {
            if (entry.owner != iId)
                return false;
            if (g_pCVar && entry.copy.IsValidRef())
            {
                const std::string name = entry.copy.GetName();
                g_pCVar->UnregisterConVarCallbacks(entry.copy);
                if (ConVarData* data = entry.copy.GetConVarData())
                    data->Invalidate();
                // The plugin's ref only while it still names this slot: a ConVar it
                // destroyed itself already invalidated its own.
                const uint16 index = entry.copy.GetAccessIndex();
                if (ReleaseConVarName(name.c_str(), index) && entry.plugin && entry.plugin->GetAccessIndex() == index)
                    entry.plugin->InvalidateRef();
            }
            return true;
        });

        std::erase_if(m_pluginConCommands, [iId](PluginConCommand& entry)
        {
            if (entry.owner != iId)
                return false;
            if (g_pCVar && entry.copy.IsValidRef())
            {
                const std::string name = entry.copy.GetName();
                g_pCVar->UnregisterConCommandCallbacks(entry.copy);
                const uint16 index = entry.copy.GetAccessIndex();
                if (commands::ReleaseConCommandName(name.c_str(), index))
                {
                    if (entry.plugin && entry.plugin->GetAccessIndex() == index)
                        entry.plugin->InvalidateRef();
                }
                else
                    entry.copy.AddFlags(FCVAR_DEFENSIVE | FCVAR_HIDDEN | FCVAR_DEVELOPMENTONLY);
            }
            return true;
        });
    }

    bool ConVarsManager::ReleaseConVarName(const char* pszName, uint16 uAccessIndex)
    {
        // As commands::ReleaseConCommandName: CCvar's layout is reverse
        // engineered, so the name is only dropped from m_ConVarHashes when the
        // table and FindConVar agree on the access index.
        if (!g_pCVar || !pszName || !*pszName)
            return false;

        auto& hashes = static_cast<CCvar*>(g_pCVar)->m_ConVarHashes;
        const CUtlStringToken token(pszName);
        const auto handle = hashes.Find(token, token.GetHashCode());

        if (handle == hashes.InvalidHandle() || hashes.Element(handle) != uAccessIndex)
        {
            FP_WARN("Could not release ConVar '{}': CCvar's table does not look the way this build expects", pszName);
            return false;
        }

        // The name and the list entry both, so find/cvarlist do not meet the old
        // one next to the next registration of the name.
        if (!hashes.Remove(token, token.GetHashCode()))
            return false;
        auto* pCvar = static_cast<CCvar*>(g_pCVar);
        pCvar->m_ConVarList.Remove(uAccessIndex);
        --pCvar->m_ConVarCount;
        return true;
    }

    void ConVarsManager::Shutdown()
    {
        m_changeHandlers.clear();
        RemoveGlobalCallbackIfIdle();
    }
}
