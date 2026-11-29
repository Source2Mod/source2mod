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
 * Calling game functions from SourcePawn (source2mod/gameconfig.inc):
 * Source2ModFunction on the core's functions (core/functions.cpp) -- a
 * function found by gamedata entry, signature, symbol or vtable slot, with its
 * parameters described at runtime.
 *
 * The call itself goes through one function pointer type per calling
 * convention that covers every register a call of this shape can use: on
 * SysV x86-64 six integer and eight SSE registers, assigned per class in
 * order, then eight stack slots for what overflows either class (in argument
 * order, as the ABI puts them); on Windows x64 four positions that are either
 * integer or SSE, then stack slots. A float travels as the low half of an SSE
 * register (or stack slot), which is what the callee reads. More arguments
 * than that are refused.
 *
 * CallOriginal (and BypassHooks) call past every hook on the function, as
 * C++'s SOURCE2MOD_ORIGINAL / HookChain::Bypass: KHook::FindOriginal on the
 * address, after KHook::FindOriginalVirtual for a vtable slot.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/functions.h"
#include "core/data/gameconfig.h"
#include "core/game/module.h"
#include "core/runtime/shared.h"

#include <source2mod/sdk/schema/classes/CBaseEntity.h>

#include <tier0/buffer_string.h>

#include <khook.hpp>
#include <sp_callable.h>

#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        // enum Source2ModType (gameconfig.inc)
        enum Type : cell_t
        {
            T_Void = 0,
            T_Bool,
            T_Int8,
            T_Int16,
            T_Int32,
            T_Int64,
            T_Float,
            T_Double,
            T_Entity,
            T_Object,
            T_String,
            T_Vector,
            T_VectorValue,
            T_Pointer,
            T_BufferString,
            T_Command,
            T_IntRef,
            T_BoolRef,
            T_FloatRef,
        };

        PluginId CallerId(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }

        // An optional string argument at params[n]: "" when the script was
        // compiled against an include without it.
        const char* OptionalString(IPluginContext* pCtx, const cell_t* pParams, int n)
        {
            return pParams[0] >= n ? LocalString(pCtx, pParams[n]) : "";
        }

        // A signature in a module, optionally only in one section (".text").
        uintptr_t FindSignature(const char* pszModuleName, const char* pszSignature, const char* pszSection)
        {
            Source2ModModule module(pszModuleName);
            if (!pszSection || !*pszSection)
                return module.FindPattern(pszSignature).GetAddr();
            if (!module.GetSectionByName(pszSection).IsValid())
                return 0;
            return module.FindPatternInSection(pszSignature, pszSection).GetAddr();
        }

        // ---- Source2ModFunction -----------------------------------------------------

        struct Function : HandleObject
        {
            void* address = nullptr;        // null for a virtual: read off the vtable
            void** vtable = nullptr;        // FromVirtualTable; null for FromVirtual (the first argument's)
            int vtableIndex = -1;
            Type returnType = T_Void;
            std::vector<Type> params;
            bool bypass = false;            // BypassHooks: every Call* goes past the hooks
            // The same function for the core (ISource2ModFunctions): what
            // Source2ModHooks.HookFunction hooks. Owned unless it came from Find.
            ISource2ModFunction* described = nullptr;
            bool owned = false;
        };

        HandleType FunctionType()
        {
            static const HandleType t = Handles().CreateType("Source2ModFunction", [](void* p)
            {
                auto* fn = static_cast<Function*>(p);
                if (fn->owned && fn->described)
                    functions::functionsManager.Destroy(fn->described);
                delete fn;
            });
            return t;
        }

        bool IsRef(cell_t t)
        {
            return t == T_IntRef || t == T_BoolRef || t == T_FloatRef;
        }

        // A parameter type a call can pass.
        // Command is for hooks only (FunctionContext.GetCommandArgs): a call
        // with one is refused when it is made.
        bool ValidParam(cell_t t)
        {
            return t > T_Void && t <= T_FloatRef;
        }

        Function* FnOf(IPluginContext* pCtx, cell_t iHandle);

        cell_t NewFunction(IPluginContext* pCtx, void* pAddress, void** ppVtable, int iVtableIndex, cell_t iReturnType)
        {
            if (iReturnType < T_Void || iReturnType > T_Pointer)
                return pCtx->ThrowNativeError("Unsupported return type %d", iReturnType);
            auto* fn = new Function();
            fn->address = pAddress;
            fn->vtable = ppVtable;
            fn->vtableIndex = iVtableIndex;
            fn->returnType = static_cast<Type>(iReturnType);
            fn->described = functions::functionsManager.Create(CallerId(pCtx), pAddress, ppVtable, iVtableIndex, iVtableIndex >= 0,
                                                               static_cast<Source2ModType>(iReturnType), nullptr, 0);
            fn->owned = fn->described != nullptr;
            const cell_t h = Handles().Create(FunctionType(), fn, CallerId(pCtx));
            if (!h)
                delete fn;
            return h;
        }

        // FromGameConfig(const char[] name, Source2ModType returnType)
        cell_t N_FnFromGameConfig(IPluginContext* pCtx, const cell_t* pParams)
        {
            const uintptr_t addr = gameconfig::gameConfig.ResolveSignature(LocalString(pCtx, pParams[1])).GetAddr();
            return addr ? NewFunction(pCtx, reinterpret_cast<void*>(addr), nullptr, -1, pParams[2]) : 0;
        }

        // Find(const char[] name): a function described in gamedata (ISource2ModFunctions,
        // shared with C++), its parameters and return type from the "function" object.
        // Source2ModType_* and Source2ModType have the same values.
        cell_t N_FnFind(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModFunction* described = functions::functionsManager.Find(LocalString(pCtx, pParams[1]));
            if (!described)
                return 0;
            auto* src = static_cast<functions::CFunction*>(described);
            const cell_t h = NewFunction(pCtx, src->address, src->vtable, src->vtableIndex, static_cast<cell_t>(src->returnType));
            if (Function* fn = h ? FnOf(pCtx, h) : nullptr)
            {
                for (Source2ModType t : src->params)
                    fn->params.push_back(static_cast<Type>(t));
                if (fn->owned)
                    functions::functionsManager.Destroy(fn->described);
                fn->described = described;
                fn->owned = false;
            }
            return h;
        }

        // FromSignature(const char[] module, const char[] signature, Source2ModType returnType, const char[] section = "")
        cell_t N_FnFromSignature(IPluginContext* pCtx, const cell_t* pParams)
        {
            const uintptr_t addr = FindSignature(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), OptionalString(pCtx, pParams, 4));
            return addr ? NewFunction(pCtx, reinterpret_cast<void*>(addr), nullptr, -1, pParams[3]) : 0;
        }

        // FromSignatureRelative(module, signature, returnType, int offset = 1, int nextInstructionOffset = 5, const char[] section = "")
        // The signature matches a call/jmp/lea; the function is its rel32 target
        // (ISource2ModMemory::ResolveRelativeAddress / FollowNearCall).
        cell_t N_FnFromSignatureRelative(IPluginContext* pCtx, const cell_t* pParams)
        {
            const uintptr_t match = FindSignature(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), OptionalString(pCtx, pParams, 6));
            if (!match)
                return 0;
            const uintptr_t addr = ISource2ModMemory(match).ResolveRelativeAddress(pParams[4], pParams[5]).GetAddr();
            return addr ? NewFunction(pCtx, reinterpret_cast<void*>(addr), nullptr, -1, pParams[3]) : 0;
        }

        // FromSymbol(const char[] module, const char[] symbol, Source2ModType returnType)
        cell_t N_FnFromSymbol(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule module(LocalString(pCtx, pParams[1]));
            const uintptr_t addr = module.GetFunctionByName(LocalString(pCtx, pParams[2])).GetAddr();
            return addr ? NewFunction(pCtx, reinterpret_cast<void*>(addr), nullptr, -1, pParams[3]) : 0;
        }

        // FromDatamap(const char[] className, const char[] functionName, Source2ModType returnType)
        cell_t N_FnFromDatamap(IPluginContext* pCtx, const cell_t* pParams)
        {
            void* addr = functions::FunctionsManager::FindDatamapFunction(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return addr ? NewFunction(pCtx, addr, nullptr, -1, pParams[3]) : 0;
        }

        // FromVirtual(int vtableIndex, Source2ModType returnType)
        cell_t N_FnFromVirtual(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (pParams[1] < 0)
                return pCtx->ThrowNativeError("Invalid vtable index %d", pParams[1]);
            return NewFunction(pCtx, nullptr, nullptr, pParams[1], pParams[2]);
        }

        // FromVirtualTable(const char[] module, const char[] vtableName, int vtableIndex, Source2ModType returnType, const char[] baseName = "")
        cell_t N_FnFromVirtualTable(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (pParams[3] < 0)
                return pCtx->ThrowNativeError("Invalid vtable index %d", pParams[3]);
            Source2ModModule module(LocalString(pCtx, pParams[1]));
            const char* base = OptionalString(pCtx, pParams, 5);
            const char* name = LocalString(pCtx, pParams[2]);
            auto** vtable = reinterpret_cast<void**>((*base ? module.GetVirtualTableByBase(name, base) : module.GetVirtualTableByName(name)).GetAddr());
            return vtable ? NewFunction(pCtx, nullptr, vtable, pParams[3], pParams[4]) : 0;
        }

        // FromPointer(address, returnType)
        cell_t N_FnFromPointer(IPluginContext* pCtx, const cell_t* pParams)
        {
            void* addr = SchemaObjectPointer(pCtx, pParams[1]);
            return addr ? NewFunction(pCtx, addr, nullptr, -1, pParams[2]) : 0;
        }

        Function* FnOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<Function*>(ReadHandle(pCtx, iHandle, FunctionType()));
        }

        // A virtual has none of its own: null.
        cell_t N_FnAddress(IPluginContext* pCtx, const cell_t* pParams)
        {
            Function* fn = FnOf(pCtx, pParams[1]);
            return fn ? SchemaObjectForPointer(fn->address) : 0;
        }

        cell_t N_FnAddParam(IPluginContext* pCtx, const cell_t* pParams)
        {
            Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            if (!ValidParam(pParams[2]))
                return pCtx->ThrowNativeError("Invalid parameter type %d", pParams[2]);
            if (!fn->owned)
                return pCtx->ThrowNativeError("The function's parameters come from its gamedata entry");
            fn->params.push_back(static_cast<Type>(pParams[2]));
            if (auto* cf = static_cast<functions::CFunction*>(fn->described))
                cf->params.push_back(static_cast<Source2ModType>(pParams[2]));
            return 0;
        }

        // The first word of a declaration ("int32 receiver" -> "int32"), trimmed.
        std::string TypeWord(const std::string& strText)
        {
            const size_t begin = strText.find_first_not_of(" \t");
            if (begin == std::string::npos)
                return {};
            const size_t end = strText.find_first_of(" \t", begin);
            return strText.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
        }

        // SetTypes(const char[] signature): "bool (pointer this, int32, int32, bool)" --
        // the return type and every parameter (`this` first for a member) in the
        // gamedata's type names, replacing what the function had.
        cell_t N_FnSetTypes(IPluginContext* pCtx, const cell_t* pParams)
        {
            Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            if (!fn->owned)
                return pCtx->ThrowNativeError("The function's types come from its gamedata entry");

            const std::string text = LocalString(pCtx, pParams[2]);
            const size_t open = text.find('(');
            const size_t close = text.rfind(')');
            if (open == std::string::npos || close == std::string::npos || close < open)
                return pCtx->ThrowNativeError("\"%s\": expected \"return (param, ...)\"", text.c_str());

            Source2ModType ret;
            const std::string retName = TypeWord(text.substr(0, open));
            if (!functions::FunctionsManager::ParseType(retName, ret) || static_cast<cell_t>(ret) > T_Pointer)
                return pCtx->ThrowNativeError("\"%s\": unsupported return type \"%s\"", text.c_str(), retName.c_str());

            std::vector<Source2ModType> types;
            const std::string list = text.substr(open + 1, close - open - 1);
            if (list.find_first_not_of(" \t") != std::string::npos)
            {
                size_t pos = 0;
                while (pos <= list.size())
                {
                    const size_t comma = list.find(',', pos);
                    const std::string name = TypeWord(list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos));
                    Source2ModType t;
                    if (!functions::FunctionsManager::ParseType(name, t) || !ValidParam(static_cast<cell_t>(t)))
                        return pCtx->ThrowNativeError("\"%s\": unsupported parameter type \"%s\"", text.c_str(), name.c_str());
                    types.push_back(t);
                    if (comma == std::string::npos)
                        break;
                    pos = comma + 1;
                }
            }

            fn->returnType = static_cast<Type>(ret);
            fn->params.clear();
            for (Source2ModType t : types)
                fn->params.push_back(static_cast<Type>(t));
            if (auto* cf = static_cast<functions::CFunction*>(fn->described))
            {
                cf->returnType = ret;
                cf->params = types;
            }
            return 1;
        }

        // ---- what the function is (ISource2ModFunction's introspection) ---------
        // The core's description when there is one (it is what Find hands out,
        // with the gamedata's own types); the script's shape otherwise.

        cell_t N_FnGetReturnType(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            return fn->described ? static_cast<cell_t>(fn->described->GetReturnType()) : static_cast<cell_t>(fn->returnType);
        }

        cell_t N_FnGetParamCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            return fn->described ? fn->described->GetParamCount() : static_cast<cell_t>(fn->params.size());
        }

        // GetParamType(index)
        cell_t N_FnGetParamType(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            const int count = fn->described ? fn->described->GetParamCount() : static_cast<int>(fn->params.size());
            if (pParams[2] < 0 || pParams[2] >= count)
                return pCtx->ThrowNativeError("Parameter %d out of range (%d parameters)", pParams[2], count);
            return fn->described ? static_cast<cell_t>(fn->described->GetParamType(pParams[2])) : static_cast<cell_t>(fn->params[pParams[2]]);
        }

        cell_t N_FnIsVirtual(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            return fn->described ? fn->described->IsVirtual() : fn->vtableIndex >= 0;
        }

        cell_t N_FnIsMember(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            return fn->described ? fn->described->IsMember() : fn->vtableIndex >= 0;
        }

        // CheckCall(returnType, const Source2ModType[] params, count): whether a
        // call of this shape matches. The core's description reports a mismatch
        // on the console (once per function and shape); a function the script
        // built is compared with its own types, quietly.
        cell_t N_FnCheckCall(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            const cell_t count = pParams[4];
            if (count < 0 || count > 32)
                return pCtx->ThrowNativeError("Invalid parameter count %d", count);
            cell_t* list = nullptr;
            pCtx->LocalToPhysAddr(pParams[3], &list);

            std::vector<Source2ModType> types(static_cast<size_t>(count));
            for (cell_t i = 0; i < count; ++i)
                types[i] = static_cast<Source2ModType>(list[i]);
            const auto ret = static_cast<Source2ModType>(pParams[2]);

            if (fn->described)
                return fn->described->CheckCall(ret, types.data(), static_cast<int>(count));

            if (static_cast<Source2ModType>(fn->returnType) != ret || fn->params.size() != types.size())
                return 0;
            for (size_t i = 0; i < types.size(); ++i)
                if (static_cast<Source2ModType>(fn->params[i]) != types[i])
                    return 0;
            return 1;
        }

        // GetName(buffer, maxlen): the gamedata name, "" for one the script built.
        cell_t N_FnGetName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Function* fn = FnOf(pCtx, pParams[1]);
            const char* name = fn && fn->described ? fn->described->GetName() : "";
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], name ? name : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_FnGetBypassHooks(IPluginContext* pCtx, const cell_t* pParams)
        {
            Function* fn = FnOf(pCtx, pParams[1]);
            return fn && fn->bypass;
        }

        cell_t N_FnSetBypassHooks(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Function* fn = FnOf(pCtx, pParams[1]))
                fn->bypass = pParams[2] != 0;
            return 0;
        }

        // One argument in machine form: an integer-class value, or SSE bits.
        struct Arg
        {
            bool sse = false;
            bool pairHead = false;      // a Vector by value (SysV): this and the next go together
            uint64_t bits = 0;
        };

        uint64_t FloatBits(float f)
        {
            uint32_t u;
            memcpy(&u, &f, sizeof(u));
            return u;
        }

        uint64_t DoubleBits(double d)
        {
            uint64_t u;
            memcpy(&u, &d, sizeof(u));
            return u;
        }

        double BitsToDouble(uint64_t u)
        {
            double d;
            memcpy(&d, &u, sizeof(d));
            return d;
        }

        float BitsToFloat(uint64_t u)
        {
            float f;
            const uint32_t low = static_cast<uint32_t>(u);
            memcpy(&f, &low, sizeof(f));
            return f;
        }

        void* EntityPointer(IPluginContext* pCtx, cell_t iEntity, bool* pOk)
        {
            return OptionalEntityArg(pCtx, iEntity, pOk);
        }

        // XMM0 and XMM1 as a SysV function returning a two-eightbyte SSE struct
        // (a Vector by value) leaves them.
        struct SsePair
        {
            double lo;
            double hi;
        };

#if defined(_WIN32)
        // Windows x64: four positions, each integer or SSE, then stack slots.
        constexpr size_t kMaxArgs = 14;

        template <bool F>
        using Pos = std::conditional_t<F, double, uint64_t>;

        template <bool F>
        Pos<F> At(const Arg* a)
        {
            if constexpr (F)
                return BitsToDouble(a->bits);
            else
                return a->bits;
        }

        template <typename R, bool F0, bool F1, bool F2, bool F3>
        R CallWin(void* fn, const Arg* a)
        {
            using Fn = R (*)(Pos<F0>, Pos<F1>, Pos<F2>, Pos<F3>, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
            return reinterpret_cast<Fn>(fn)(At<F0>(&a[0]), At<F1>(&a[1]), At<F2>(&a[2]), At<F3>(&a[3]),
                                            a[4].bits, a[5].bits, a[6].bits, a[7].bits, a[8].bits, a[9].bits, a[10].bits, a[11].bits, a[12].bits, a[13].bits);
        }

        template <typename R>
        R Dispatch(void* fn, const std::vector<Arg>& args, const char** error)
        {
            if (args.size() > kMaxArgs)
            {
                *error = "too many parameters (at most 14)";
                return R{};
            }
            Arg a[kMaxArgs]{};
            for (size_t i = 0; i < args.size(); i++)
                a[i] = args[i];
            const int mask = (a[0].sse ? 1 : 0) | (a[1].sse ? 2 : 0) | (a[2].sse ? 4 : 0) | (a[3].sse ? 8 : 0);
            switch (mask)
            {
#define S2M_CASE(m) case m: return CallWin<R, (m & 1) != 0, (m & 2) != 0, (m & 4) != 0, (m & 8) != 0>(fn, a);
                S2M_CASE(0) S2M_CASE(1) S2M_CASE(2) S2M_CASE(3) S2M_CASE(4) S2M_CASE(5) S2M_CASE(6) S2M_CASE(7)
                S2M_CASE(8) S2M_CASE(9) S2M_CASE(10) S2M_CASE(11) S2M_CASE(12) S2M_CASE(13) S2M_CASE(14) S2M_CASE(15)
#undef S2M_CASE
            }
            return R{};
        }
#else
        // SysV x86-64: integer-class arguments take six registers in order,
        // SSE-class ones eight, each class independently; what does not fit
        // goes on the stack in argument order, eight bytes each. A Vector by
        // value takes two SSE registers or, when two are not left, two stack
        // slots (the whole struct goes to memory).
        constexpr size_t kStackSlots = 8;

        template <typename R>
        R Dispatch(void* pFn, const std::vector<Arg>& args, const char** ppszError)
        {
            uint64_t i[6]{};
            double f[8]{};
            uint64_t s[kStackSlots]{};
            size_t ni = 0, nf = 0, ns = 0;
            auto toStack = [&](uint64_t uBits)
            {
                if (ns == kStackSlots)
                    return false;
                s[ns++] = uBits;
                return true;
            };
            for (size_t k = 0; k < args.size(); k++)
            {
                const Arg& a = args[k];
                bool ok = true;
                if (a.pairHead && k + 1 < args.size())
                {
                    const Arg& b = args[++k];
                    if (nf + 2 <= 8)
                    {
                        f[nf++] = BitsToDouble(a.bits);
                        f[nf++] = BitsToDouble(b.bits);
                    }
                    else
                        ok = toStack(a.bits) && toStack(b.bits);
                }
                else if (a.sse)
                {
                    if (nf < 8)
                        f[nf++] = BitsToDouble(a.bits);
                    else
                        ok = toStack(a.bits);
                }
                else
                {
                    if (ni < 6)
                        i[ni++] = a.bits;
                    else
                        ok = toStack(a.bits);
                }
                if (!ok)
                {
                    *ppszError = "too many parameters (6 integer and 8 floating-point in registers, then 8 on the stack)";
                    return R{};
                }
            }
            using Fn = R (*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double, double, double, double, double,
                             uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
            return reinterpret_cast<Fn>(pFn)(i[0], i[1], i[2], i[3], i[4], i[5], f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7],
                                            s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]);
        }
#endif

        // What a call returned, in every form a Call* native may want.
        struct Result
        {
            uint64_t bits = 0;      // integer class (RAX)
            double sse = 0;         // XMM0
            Vector vec;             // Vector / VectorValue returns
        };

        // A call of `fn` with the script's arguments from params[first] on.
        // false: a script error was thrown.
        bool DoCall(IPluginContext* pCtx, const cell_t* pParams, int iFirst, Function* pFn, bool bBypass, Result* pOut)
        {
            const size_t given = pParams[0] >= iFirst - 1 ? static_cast<size_t>(pParams[0] - (iFirst - 1)) : 0;
            if (given != pFn->params.size())
            {
                pCtx->ThrowNativeError("Expected %d arguments, got %d", static_cast<int>(pFn->params.size()), static_cast<int>(given));
                return false;
            }

            const size_t n = pFn->params.size();
            std::vector<Arg> args;
            std::vector<std::string> strings;
            std::vector<Vector> vectors(n);
            std::vector<int32_t> ints(n);
            std::unique_ptr<bool[]> bools(new bool[n ? n : 1]());
            std::vector<float> floats(n);
            std::vector<std::unique_ptr<CBufferString>> buffers;
            std::vector<std::pair<size_t, cell_t>> copyback;     // out parameter -> script variable
            strings.reserve(n);

            for (size_t p = 0; p < n; p++)
            {
                cell_t* addr;
                if (pCtx->LocalToPhysAddr(pParams[iFirst + p], &addr) != SP_ERROR_NONE)
                    return false;
                const cell_t v = *addr;
                Arg a;
                switch (pFn->params[p])
                {
                case T_Bool:
                    a.bits = v ? 1 : 0;
                    break;
                case T_Int8:
                case T_Int16:
                case T_Int32:
                    a.bits = static_cast<uint64_t>(static_cast<int64_t>(v));
                    break;
                case T_Int64:
                    a.bits = static_cast<uint64_t>(strtoll(LocalString(pCtx, pParams[iFirst + p]), nullptr, 10));
                    break;
                case T_Float:
                    a.sse = true;
                    a.bits = FloatBits(sp_ctof(v));
                    break;
                case T_Double:
                    a.sse = true;
                    a.bits = DoubleBits(sp_ctof(v));
                    break;
                case T_Entity:
                {
                    bool ok;
                    a.bits = reinterpret_cast<uintptr_t>(EntityPointer(pCtx, v, &ok));
                    if (!ok)
                        return false;
                    break;
                }
                case T_Object:
                case T_Pointer:
                {
                    void* ptr = v == 0 ? nullptr : SchemaObjectPointer(pCtx, v);
                    if (v != 0 && !ptr)
                        return false;
                    a.bits = reinterpret_cast<uintptr_t>(ptr);
                    break;
                }
                case T_String:
                    strings.emplace_back(LocalString(pCtx, pParams[iFirst + p]));
                    a.bits = reinterpret_cast<uintptr_t>(strings.back().c_str());
                    break;
                case T_Command:
                    pCtx->ThrowNativeError("Parameter %d is a Command: a function with one can be hooked, not called", static_cast<int>(p));
                    return false;
                case T_BufferString:
                    buffers.push_back(std::make_unique<CBufferString>(LocalString(pCtx, pParams[iFirst + p])));
                    a.bits = reinterpret_cast<uintptr_t>(buffers.back().get());
                    break;
                case T_Vector:
                    vectors[p] = Vector(sp_ctof(addr[0]), sp_ctof(addr[1]), sp_ctof(addr[2]));
                    a.bits = reinterpret_cast<uintptr_t>(&vectors[p]);
                    copyback.emplace_back(p, pParams[iFirst + p]);
                    break;
                case T_IntRef:
                    ints[p] = v;
                    a.bits = reinterpret_cast<uintptr_t>(&ints[p]);
                    copyback.emplace_back(p, pParams[iFirst + p]);
                    break;
                case T_BoolRef:
                    bools[p] = v != 0;
                    a.bits = reinterpret_cast<uintptr_t>(&bools[p]);
                    copyback.emplace_back(p, pParams[iFirst + p]);
                    break;
                case T_FloatRef:
                    floats[p] = sp_ctof(v);
                    a.bits = reinterpret_cast<uintptr_t>(&floats[p]);
                    copyback.emplace_back(p, pParams[iFirst + p]);
                    break;
                case T_VectorValue:
                {
                    vectors[p] = Vector(sp_ctof(addr[0]), sp_ctof(addr[1]), sp_ctof(addr[2]));
#if defined(_WIN32)
                    // A 12-byte struct goes by hidden reference on Windows x64.
                    a.bits = reinterpret_cast<uintptr_t>(&vectors[p]);
#else
                    // Two SSE eightbytes on SysV: x and y packed, then z.
                    Arg xy;
                    xy.sse = true;
                    xy.pairHead = true;
                    xy.bits = FloatBits(vectors[p].x) | (FloatBits(vectors[p].y) << 32);
                    args.push_back(xy);
                    a.sse = true;
                    a.bits = FloatBits(vectors[p].z);
#endif
                    break;
                }
                default:
                    break;
                }
                args.push_back(a);
            }

            void* target = pFn->address;
            if (pFn->vtableIndex >= 0)
            {
                void** vtable = pFn->vtable;
                if (!vtable)
                {
                    if (pFn->params.empty() || !args[0].bits || args[0].sse)
                    {
                        pCtx->ThrowNativeError("A virtual function needs its object as the first argument");
                        return false;
                    }
                    vtable = *reinterpret_cast<void***>(args[0].bits);
                }
                target = bBypass ? KHook::FindOriginal(KHook::FindOriginalVirtual(vtable, pFn->vtableIndex)) : vtable[pFn->vtableIndex];
            }
            else if (bBypass && target)
                target = KHook::FindOriginal(target);
            if (!target)
            {
                pCtx->ThrowNativeError("The function has no address");
                return false;
            }

            const char* error = nullptr;
            if (pFn->returnType == T_Float || pFn->returnType == T_Double)
                pOut->sse = Dispatch<double>(target, args, &error);
            else if (pFn->returnType == T_VectorValue)
            {
#if defined(_WIN32)
                // Returned through a hidden pointer: the first argument of a
                // free function, the second (after `this`) of a member one.
                Vector result;
                const bool member = pFn->vtableIndex >= 0 || (!pFn->params.empty() && (pFn->params[0] == T_Entity || pFn->params[0] == T_Object || pFn->params[0] == T_Pointer));
                Arg hidden;
                hidden.bits = reinterpret_cast<uintptr_t>(&result);
                args.insert(args.begin() + (member ? 1 : 0), hidden);
                Dispatch<uint64_t>(target, args, &error);
                pOut->vec = result;
#else
                const SsePair r = Dispatch<SsePair>(target, args, &error);
                const uint64_t xy = DoubleBits(r.lo);
                pOut->vec = Vector(BitsToFloat(xy), BitsToFloat(xy >> 32), BitsToFloat(DoubleBits(r.hi)));
#endif
            }
            else
            {
                pOut->bits = Dispatch<uint64_t>(target, args, &error);
                if (pFn->returnType == T_Vector && !error)
                    if (const auto* v = reinterpret_cast<const Vector*>(pOut->bits))
                        pOut->vec = *v;
            }
            if (error)
            {
                pCtx->ThrowNativeError("Source2ModFunction.Call: %s", error);
                return false;
            }

            for (const auto& [p, addrParam] : copyback)
            {
                cell_t* dst;
                if (pCtx->LocalToPhysAddr(addrParam, &dst) != SP_ERROR_NONE)
                    continue;
                switch (pFn->params[p])
                {
                case T_Vector:
                    dst[0] = sp_ftoc(vectors[p].x);
                    dst[1] = sp_ftoc(vectors[p].y);
                    dst[2] = sp_ftoc(vectors[p].z);
                    break;
                case T_IntRef:
                    dst[0] = ints[p];
                    break;
                case T_BoolRef:
                    dst[0] = bools[p] ? 1 : 0;
                    break;
                case T_FloatRef:
                    dst[0] = sp_ftoc(floats[p]);
                    break;
                default:
                    break;
                }
            }
            return true;
        }

        // The cell Call hands back for a scalar return type.
        cell_t ScalarResult(Type t, const Result& r)
        {
            switch (t)
            {
            case T_Float:
                return sp_ftoc(BitsToFloat(DoubleBits(r.sse)));
            case T_Double:
                return sp_ftoc(static_cast<float>(r.sse));
            case T_Bool:
                return (r.bits & 0xFF) != 0;
            case T_Int8:
                return static_cast<int8_t>(r.bits);
            case T_Int16:
                return static_cast<int16_t>(r.bits);
            case T_Int32:
            case T_Int64:
                return static_cast<cell_t>(r.bits);
            case T_Entity:
            {
                return EntityCell(reinterpret_cast<CEntityInstance*>(r.bits));
            }
            case T_Object:
            case T_Pointer:
                return SchemaObjectForPointer(reinterpret_cast<void*>(r.bits));
            default:
                return 0;
            }
        }

        cell_t CallScalar(IPluginContext* pCtx, const cell_t* pParams, bool bBypass)
        {
            Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            if (fn->returnType == T_String)
                return pCtx->ThrowNativeError("The function returns a string: use CallString");
            if (fn->returnType == T_Vector || fn->returnType == T_VectorValue)
                return pCtx->ThrowNativeError("The function returns a vector: use CallVector");
            Result r;
            if (!DoCall(pCtx, pParams, 2, fn, bBypass || fn->bypass, &r))
                return 0;
            return ScalarResult(fn->returnType, r);
        }

        // Call(any ...): the arguments come by reference, one per parameter.
        cell_t N_FnCall(IPluginContext* pCtx, const cell_t* pParams)
        {
            return CallScalar(pCtx, pParams, false);
        }

        // CallOriginal(any ...): the same past every hook on the function.
        cell_t N_FnCallOriginal(IPluginContext* pCtx, const cell_t* pParams)
        {
            return CallScalar(pCtx, pParams, true);
        }

        // CallInt64(char[] buffer, int maxlen, any ...): the integer return value as decimal text.
        cell_t N_FnCallInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            if (fn->returnType < T_Bool || fn->returnType > T_Int64)
                return pCtx->ThrowNativeError("The function does not return an integer");
            Result r;
            if (!DoCall(pCtx, pParams, 4, fn, fn->bypass, &r))
                return 0;
            const int64_t value = fn->returnType == T_Int64 ? static_cast<int64_t>(r.bits) : ScalarResult(fn->returnType, r);
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], std::to_string(value).c_str(), &written);
            return static_cast<cell_t>(written);
        }

        // CallString(char[] buffer, int maxlen, any ...): a const char* return value; "" for null.
        cell_t N_FnCallString(IPluginContext* pCtx, const cell_t* pParams)
        {
            Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            if (fn->returnType != T_String)
                return pCtx->ThrowNativeError("The function does not return a String");
            Result r;
            if (!DoCall(pCtx, pParams, 4, fn, fn->bypass, &r))
                return 0;
            const char* s = reinterpret_cast<const char*>(r.bits);
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], s ? s : "", &written);
            return static_cast<cell_t>(written);
        }

        // CallVector(float vec[3], any ...): a Vector / Vector* return value; 0,0,0 for null.
        cell_t N_FnCallVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            Function* fn = FnOf(pCtx, pParams[1]);
            if (!fn)
                return 0;
            if (fn->returnType != T_Vector && fn->returnType != T_VectorValue)
                return pCtx->ThrowNativeError("The function does not return a Vector");
            Result r;
            if (!DoCall(pCtx, pParams, 3, fn, fn->bypass, &r))
                return 0;
            cell_t* out;
            if (pCtx->LocalToPhysAddr(pParams[2], &out) == SP_ERROR_NONE)
            {
                out[0] = sp_ftoc(r.vec.x);
                out[1] = sp_ftoc(r.vec.y);
                out[2] = sp_ftoc(r.vec.z);
            }
            return 0;
        }

        const sp_nativeinfo_t g_functionNatives[] = {
            { "Source2ModFunction.Find", N_FnFind },
            { "Source2ModFunction.FromGameConfig", N_FnFromGameConfig },
            { "Source2ModFunction.FromSignature", N_FnFromSignature },
            { "Source2ModFunction.FromSignatureRelative", N_FnFromSignatureRelative },
            { "Source2ModFunction.FromSymbol", N_FnFromSymbol },
            { "Source2ModFunction.FromDatamap", N_FnFromDatamap },
            { "Source2ModFunction.FromVirtual", N_FnFromVirtual },
            { "Source2ModFunction.FromVirtualTable", N_FnFromVirtualTable },
            { "Source2ModFunction.FromPointer", N_FnFromPointer },
            { "Source2ModFunction.Address.get", N_FnAddress },
            { "Source2ModFunction.AddParam", N_FnAddParam },
            { "Source2ModFunction.SetTypes", N_FnSetTypes },
            { "Source2ModFunction.ReturnType.get", N_FnGetReturnType },
            { "Source2ModFunction.ParamCount.get", N_FnGetParamCount },
            { "Source2ModFunction.GetParamType", N_FnGetParamType },
            { "Source2ModFunction.IsVirtual.get", N_FnIsVirtual },
            { "Source2ModFunction.IsMember.get", N_FnIsMember },
            { "Source2ModFunction.CheckCall", N_FnCheckCall },
            { "Source2ModFunction.GetName", N_FnGetName },
            { "Source2ModFunction.BypassHooks.get", N_FnGetBypassHooks },
            { "Source2ModFunction.BypassHooks.set", N_FnSetBypassHooks },
            { "Source2ModFunction.Call", N_FnCall },
            { "Source2ModFunction.CallOriginal", N_FnCallOriginal },
            { "Source2ModFunction.CallInt64", N_FnCallInt64 },
            { "Source2ModFunction.CallString", N_FnCallString },
            { "Source2ModFunction.CallVector", N_FnCallVector },
            { nullptr, nullptr },
        };
    }

    ISource2ModFunction* DescribedFunction(IPluginContext* pCtx, cell_t iHandle)
    {
        Function* fn = FnOf(pCtx, iHandle);
        return fn ? fn->described : nullptr;
    }

    const sp_nativeinfo_t* GetFunctionNatives()
    {
        return g_functionNatives;
    }
}
