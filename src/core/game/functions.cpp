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

/*
 * ISource2ModFunctions: game functions described in gamedata ("function"
 * objects, see ISource2ModFunctions.h), shared by C++ (Call<Sig>) and
 * SourcePawn (Source2ModFunction.Find, natives_gameconfig.cpp).
 */
#include "core/game/functions.h"

#include "core/hooks/dynamichooks.h"
#include "core/data/gameconfig.h"
#include "core/game/module.h"
#include "core/plugins/pluginapi.h"
#include "core/runtime/shared.h"
#include "utils/log.h"

#include <entity2/entityclass.h>
#include <entity2/entitysystem.h>
#include <khook.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace functions
{
    FunctionsManager functionsManager;

    namespace
    {
        struct TypeEntry
        {
            const char* name;
            Source2ModType type;
        };

        constexpr TypeEntry kTypes[] = {
            { "void", Source2ModType::Void },
            { "bool", Source2ModType::Bool },
            { "int8", Source2ModType::Int8 },
            { "int16", Source2ModType::Int16 },
            { "int32", Source2ModType::Int32 },
            { "int64", Source2ModType::Int64 },
            { "float", Source2ModType::Float },
            { "double", Source2ModType::Double },
            { "entity", Source2ModType::Entity },
            { "object", Source2ModType::Object },
            { "string", Source2ModType::String },
            { "vector", Source2ModType::Vector },
            { "vector_value", Source2ModType::VectorValue },
            { "pointer", Source2ModType::Pointer },
            { "buffer_string", Source2ModType::BufferString },
            { "command", Source2ModType::Command },
            { "int_ref", Source2ModType::IntRef },
            { "bool_ref", Source2ModType::BoolRef },
            { "float_ref", Source2ModType::FloatRef },
            // Aliases: what the C++ type is called.
            { "uint8", Source2ModType::Int8 },
            { "uint16", Source2ModType::Int16 },
            { "uint32", Source2ModType::Int32 },
            { "uint64", Source2ModType::Int64 },
            { "int", Source2ModType::Int32 },
            { "enum", Source2ModType::Int32 },
            { "qangle", Source2ModType::Vector },
        };

        bool IsPointerLike(Source2ModType t)
        {
            return t == Source2ModType::Entity || t == Source2ModType::Object || t == Source2ModType::Pointer;
        }

        // Whether what the C++ call says (`cpp`, from Call<Sig>) fits what the
        // gamedata says (`desc`). Any C++ pointer fits an entity / object /
        // pointer, and a pointer in the gamedata takes any C++ pointer: the
        // ABI passes them all alike.
        bool Fits(Source2ModType eCpp, Source2ModType eDesc)
        {
            if (eCpp == eDesc)
                return true;
            if (eCpp == Source2ModType::Pointer)
                return IsPointerLike(eDesc) || eDesc == Source2ModType::String || eDesc == Source2ModType::BufferString
                    || eDesc == Source2ModType::IntRef || eDesc == Source2ModType::BoolRef || eDesc == Source2ModType::FloatRef
                    || eDesc == Source2ModType::Vector || eDesc == Source2ModType::Command;
            if (eDesc == Source2ModType::Pointer)
                return eCpp != Source2ModType::Void && eCpp != Source2ModType::VectorValue && eCpp != Source2ModType::Float
                    && eCpp != Source2ModType::Double && eCpp != Source2ModType::Bool && eCpp != Source2ModType::Int8
                    && eCpp != Source2ModType::Int16 && eCpp != Source2ModType::Int32 && eCpp != Source2ModType::Int64;
            return false;
        }

        bool ParseList(const nlohmann::json& list, std::vector<Source2ModType>& out, std::string& strError)
        {
            if (!list.is_array())
            {
                strError = "\"params\" is not a list";
                return false;
            }
            for (const auto& item : list)
            {
                Source2ModType t;
                if (!item.is_string() || !FunctionsManager::ParseType(item.get<std::string>(), t) || t == Source2ModType::Void)
                {
                    strError = "unknown parameter type " + item.dump();
                    return false;
                }
                out.push_back(t);
            }
            return true;
        }

        // A "function" object into `fn` (member, return, params).
        bool ParseDescriptor(const nlohmann::json& d, CFunction& fn, std::string& strError)
        {
#if defined(_WIN32)
            constexpr const char* platform = "windows";
#else
            constexpr const char* platform = "linux";
#endif
            if (auto it = d.find("this"); it != d.end())
            {
                Source2ModType t;
                if (!it->is_string() || !FunctionsManager::ParseType(it->get<std::string>(), t) || !IsPointerLike(t))
                {
                    strError = "\"this\" must be entity, object or pointer";
                    return false;
                }
                fn.member = true;
                fn.params.push_back(t);
            }

            fn.returnType = Source2ModType::Void;
            if (auto it = d.find("return"); it != d.end())
            {
                if (!it->is_string() || !FunctionsManager::ParseType(it->get<std::string>(), fn.returnType))
                {
                    strError = "unknown return type " + it->dump();
                    return false;
                }
            }

            if (auto it = d.find("params"); it != d.end())
            {
                if (it->is_object())
                {
                    auto p = it->find(platform);
                    if (p == it->end())
                    {
                        strError = std::string("\"params\" has no ") + platform + " list";
                        return false;
                    }
                    return ParseList(*p, fn.params, strError);
                }
                return ParseList(*it, fn.params, strError);
            }
            return true;
        }
    }

    // ---- CFunction ------------------------------------------------------------------

    Source2ModType CFunction::GetParamType(int nIndex) const
    {
        return nIndex >= 0 && nIndex < static_cast<int>(params.size()) ? params[nIndex] : Source2ModType::Void;
    }

    void* CFunction::GetAddress(void* pThis, bool bBypassHooks) const
    {
        if (vtableIndex >= 0)
        {
            void** table = vtable;
            if (!table)
            {
                if (!pThis)
                    return nullptr;
                table = *static_cast<void***>(pThis);
            }
            return bBypassHooks ? KHook::FindOriginal(KHook::FindOriginalVirtual(table, vtableIndex)) : table[vtableIndex];
        }
        if (!address)
            return nullptr;
        return bBypassHooks ? KHook::FindOriginal(address) : address;
    }

    bool CFunction::CheckCall(Source2ModType eRet, const Source2ModType* pTypes, int nCount) const
    {
        std::string problem;
        if (nCount != static_cast<int>(params.size()))
            problem = "takes " + std::to_string(params.size()) + " parameter(s), the call passes " + std::to_string(nCount);
        else
        {
            for (int i = 0; i < nCount && problem.empty(); i++)
                if (!Fits(pTypes[i], params[i]))
                    problem = "parameter " + std::to_string(i + 1) + " is " + FunctionsManager::TypeName(params[i]) + ", the call passes "
                        + FunctionsManager::TypeName(pTypes[i]);
            // Ignoring a result is fine, except a struct returned by value:
            // where it goes depends on the caller knowing about it.
            const bool ignored = eRet == Source2ModType::Void && returnType != Source2ModType::VectorValue;
            if (problem.empty() && !ignored && !Fits(eRet, returnType))
                problem = std::string("returns ") + FunctionsManager::TypeName(returnType) + ", the call expects " + FunctionsManager::TypeName(eRet);
        }
        if (problem.empty())
            return true;

        std::string shape = std::to_string(static_cast<int>(eRet));
        for (int i = 0; i < nCount; i++)
            shape += "," + std::to_string(static_cast<int>(pTypes[i]));
        if (reported_.insert(shape).second)
            FP_ERROR("Function {}: {}; not called", name.empty() ? "(created)" : name, problem);
        return false;
    }

    // ---- FunctionsManager -----------------------------------------------------------

    bool FunctionsManager::ParseType(const std::string& strText, Source2ModType& eOut)
    {
        std::string lower = strText;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
        for (const auto& t : kTypes)
        {
            if (lower == t.name)
            {
                eOut = t.type;
                return true;
            }
        }
        return false;
    }

    const char* FunctionsManager::TypeName(Source2ModType eType)
    {
        for (const auto& t : kTypes)
            if (t.type == eType)
                return t.name;
        return "?";
    }

    ISource2ModFunction* FunctionsManager::Find(const char* name)
    {
        if (!name || !*name)
            return nullptr;
        if (auto it = byName_.find(name); it != byName_.end())
            return it->second.get();

        auto& slot = byName_[name];
        gameconfig::GameConfig* config = &gameconfig::gameConfig;
        const nlohmann::json* d = config ? config->GetFunction(name) : nullptr;
        if (!d)
        {
            FP_WARN("Function {}: no gamedata entry with a \"function\" object", name);
            return nullptr;
        }

        auto fn = std::make_unique<CFunction>();
        fn->name = name;
        std::string error;
        if (!ParseDescriptor(*d, *fn, error))
        {
            FP_ERROR("Function {}: {}", name, error);
            return nullptr;
        }

        if (config->HasSignature(name))
        {
            fn->address = reinterpret_cast<void*>(config->ResolveSignature(name).GetAddr());
            if (!fn->address)
            {
                FP_ERROR("Function {}: the signature does not match the running game", name);
                return nullptr;
            }
        }
        else
        {
            const int offset = config->GetOffset(name);
            if (offset < 0)
            {
                FP_ERROR("Function {}: the entry has neither a signature nor an offset for this platform", name);
                return nullptr;
            }
            if (!fn->member)
            {
                FP_ERROR("Function {}: a virtual (\"offsets\") needs \"this\"", name);
                return nullptr;
            }
            fn->vtableIndex = offset;

            // One class's slot, so it can be hooked for every object of it.
            if (auto it = d->find("vtable"); it != d->end())
            {
                const std::string moduleName = it->value("module", "");
                const std::string className = it->value("class", "");
                const std::string baseName = it->value("base", "");
                // No module named: the common ones.
                if (moduleName.empty())
                    fn->vtable = modules::modulesManager.FindVirtualTable(className.c_str(), baseName.c_str());
                else if (Source2ModModule* m = modules::modulesManager.Get(moduleName.c_str()))
                    fn->vtable = reinterpret_cast<void**>((baseName.empty() ? m->GetVirtualTableByName(className.c_str())
                                                                            : m->GetVirtualTableByBase(className.c_str(), baseName.c_str())).GetAddr());
                if (!fn->vtable)
                {
                    FP_ERROR("Function {}: no vtable of {} in {}", name, className, moduleName.empty() ? "the common modules" : moduleName);
                    return nullptr;
                }
            }
        }

        slot = std::move(fn);
        return slot.get();
    }

    ISource2ModFunction* FunctionsManager::Create(PluginId nOwner, void* pAddress, void** ppVtable, int nVtableIndex, bool bIsMember,
                                                  Source2ModType eReturnType, const Source2ModType* pParams, int nCount)
    {
        if (!pAddress && nVtableIndex < 0)
            return nullptr;
        auto fn = std::make_unique<CFunction>();
        fn->owner = nOwner;
        fn->address = nVtableIndex >= 0 ? nullptr : pAddress;
        fn->vtable = ppVtable;
        fn->vtableIndex = nVtableIndex;
        fn->member = bIsMember || nVtableIndex >= 0;
        fn->returnType = eReturnType;
        if (pParams && nCount > 0)
            fn->params.assign(pParams, pParams + nCount);
        created_.push_back(std::move(fn));
        return created_.back().get();
    }

    uintptr_t FunctionsManager::FindSignature(ISource2ModModule* pModule, const char* pszSignature, const char* pszSection)
    {
        if (!pModule || !pszSignature)
            return 0;
        if (!pszSection || !*pszSection)
            return pModule->FindPattern(pszSignature).GetAddr();
        if (!pModule->GetSectionByName(pszSection).IsValid())
            return 0;
        return pModule->FindPatternInSection(pszSignature, pszSection).GetAddr();
    }

    namespace
    {
        ISource2ModFunction* CreateWith(FunctionsManager& m, PluginId nOwner, void* pAddress, void** ppVtable, int nIndex, const FunctionTypes& t)
        {
            return m.Create(nOwner, pAddress, ppVtable, nIndex, t.isMember || nIndex >= 0, t.returnType, t.params, t.count);
        }
    }

    ISource2ModFunction* FunctionsManager::FromGameConfig(PluginId nOwner, const char* pszName, const FunctionTypes& types)
    {
        gameconfig::GameConfig* config = &gameconfig::gameConfig;
        if (!config || !pszName)
            return nullptr;
        if (config->HasSignature(pszName))
        {
            void* address = reinterpret_cast<void*>(config->ResolveSignature(pszName).GetAddr());
            return address ? CreateWith(*this, nOwner, address, nullptr, -1, types) : nullptr;
        }
        const int offset = config->GetOffset(pszName);
        return offset >= 0 ? CreateWith(*this, nOwner, nullptr, nullptr, offset, types) : nullptr;
    }

    ISource2ModFunction* FunctionsManager::FromSignature(PluginId nOwner, ISource2ModModule* pModule, const char* pszSignature,
                                                         const FunctionTypes& types, const char* pszSection)
    {
        const uintptr_t address = FindSignature(pModule, pszSignature, pszSection);
        return address ? CreateWith(*this, nOwner, reinterpret_cast<void*>(address), nullptr, -1, types) : nullptr;
    }

    ISource2ModFunction* FunctionsManager::FromSignatureRelative(PluginId nOwner, ISource2ModModule* pModule, const char* pszSignature, int nOffset,
                                                                 int nNextInstructionOffset, const FunctionTypes& types, const char* pszSection)
    {
        const uintptr_t match = FindSignature(pModule, pszSignature, pszSection);
        if (!match)
            return nullptr;
        const uintptr_t address = ISource2ModMemory(match).ResolveRelativeAddress(nOffset, nNextInstructionOffset).GetAddr();
        return address ? CreateWith(*this, nOwner, reinterpret_cast<void*>(address), nullptr, -1, types) : nullptr;
    }

    ISource2ModFunction* FunctionsManager::FromSymbol(PluginId nOwner, ISource2ModModule* pModule, const char* pszSymbol, const FunctionTypes& types)
    {
        if (!pModule || !pszSymbol)
            return nullptr;
        const uintptr_t address = pModule->GetFunctionByName(pszSymbol).GetAddr();
        return address ? CreateWith(*this, nOwner, reinterpret_cast<void*>(address), nullptr, -1, types) : nullptr;
    }

    ISource2ModFunction* FunctionsManager::FromVirtualTable(PluginId nOwner, ISource2ModModule* pModule, const char* pszClassName, int nIndex,
                                                            const FunctionTypes& types, const char* pszBaseName)
    {
        if (!pModule || !pszClassName || nIndex < 0)
            return nullptr;
        const uintptr_t vtable = (pszBaseName && *pszBaseName ? pModule->GetVirtualTableByBase(pszClassName, pszBaseName) : pModule->GetVirtualTableByName(pszClassName)).GetAddr();
        return vtable ? CreateWith(*this, nOwner, nullptr, reinterpret_cast<void**>(vtable), nIndex, types) : nullptr;
    }

    void* FunctionsManager::FindDatamapFunction(const char* pszClassName, const char* pszFunctionName)
    {
        CGameEntitySystem* entitySystem = pluginApi.GetEntitySystem();
        if (!entitySystem || !pszClassName || !pszFunctionName)
            return nullptr;

        const auto index = entitySystem->m_entClassesByCPPClassname.Find(pszClassName);
        if (!entitySystem->m_entClassesByCPPClassname.IsValidIndex(index))
            return nullptr;

        CEntityClass* entityClass = entitySystem->m_entClassesByCPPClassname[index];
        if (!entityClass->m_NameToThinkFunc)
            return nullptr;

        // On Linux a member function pointer is the code address and an adjustment;
        // odd means a virtual, which has no address of its own.
        const BASEPTR function = entityClass->m_NameToThinkFunc(pszFunctionName);
        uintptr_t code = 0;
        std::memcpy(&code, &function, sizeof(code));
#if !defined(_WIN32)
        if (code & 1)
            return nullptr;
#endif
        return reinterpret_cast<void*>(code);
    }

    ISource2ModFunction* FunctionsManager::FromDatamap(PluginId nOwner, const char* pszClassName, const char* pszFunctionName, const FunctionTypes& types)
    {
        void* address = FindDatamapFunction(pszClassName, pszFunctionName);
        return address ? CreateWith(*this, nOwner, address, nullptr, -1, types) : nullptr;
    }

    ISource2ModFunction* FunctionsManager::FromVirtual(PluginId nOwner, int nIndex, const FunctionTypes& types)
    {
        return nIndex >= 0 ? CreateWith(*this, nOwner, nullptr, nullptr, nIndex, types) : nullptr;
    }

    void FunctionsManager::Destroy(ISource2ModFunction* pFunction)
    {
        dynamichooks::dynamicHooksManager.ForgetFunction(pFunction);
        created_.erase(std::remove_if(created_.begin(), created_.end(),
                                      [pFunction](const std::unique_ptr<CFunction>& f) { return f.get() == pFunction; }),
                       created_.end());
    }

    void FunctionsManager::RemoveAllForPlugin(PluginId nId)
    {
        for (const auto& f : created_)
            if (f->owner == nId)
                dynamichooks::dynamicHooksManager.ForgetFunction(f.get());
        created_.erase(std::remove_if(created_.begin(), created_.end(),
                                      [nId](const std::unique_ptr<CFunction>& f) { return f->owner == nId; }),
                       created_.end());
    }
}
