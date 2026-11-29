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
 * SourcePawn natives for source2mod/utils.inc: Source2ModUtils (text, time,
 * sorting, logging), Source2ModRegex and Source2ModProfiler, on the core's
 * utils (core/utils.cpp). IntMap lives with the other containers in
 * natives_adt.cpp.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/runtime/utils.h"

#include <sp_callable.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>
#include <string>
#include <vector>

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

        utils::UtilsManager& Utils()
        {
            return utils::utilsManager;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t iAddr, cell_t iMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        constexpr cell_t kSortAscending = 0;
        constexpr cell_t kSortDescending = 1;
        constexpr cell_t kSortRandom = 2;

        std::mt19937& Rng()
        {
            static std::mt19937 rng{ std::random_device{}() };
            return rng;
        }

        // ---- text -----------------------------------------------------------------------

        // Explode(text, separator, maxlen, maxParts)
        cell_t N_Explode(IPluginContext* pCtx, const cell_t* pParams)
        {
            const cell_t maxlen = pParams[0] >= 3 ? pParams[3] : 256;
            if (maxlen < 1)
                return pCtx->ThrowNativeError("Invalid maxlen %d", maxlen);
            std::vector<std::string> parts = Utils().Explode(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), pParams[0] >= 4 ? pParams[4] : 0);
            const cell_t block = static_cast<cell_t>((maxlen + sizeof(cell_t) - 1) / sizeof(cell_t));
            return FillStringList(pCtx, 0, parts, false, block, CallerId(pCtx));
        }

        // Implode(parts, separator, buffer, maxlen)
        cell_t N_Implode(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<std::string> parts;
            if (!ReadStringList(pCtx, pParams[1], parts))
                return 0;
            return ToBuffer(pCtx, pParams[3], pParams[4], Utils().Implode(parts, LocalString(pCtx, pParams[2])).c_str());
        }

        // Replace(text, maxlen, search, replace, caseSensitive)
        cell_t N_Replace(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string text = LocalString(pCtx, pParams[1]);
            const int count = Utils().Replace(text, LocalString(pCtx, pParams[3]), LocalString(pCtx, pParams[4]), pParams[0] < 5 || pParams[5]);
            ToBuffer(pCtx, pParams[1], pParams[2], text.c_str());
            return count;
        }

        cell_t N_Trim(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], Utils().Trim(LocalString(pCtx, pParams[1])).c_str());
        }

        cell_t N_Find(IPluginContext* pCtx, const cell_t* pParams)
        {
            const std::string text = LocalString(pCtx, pParams[1]);
            return Utils().Find(text.c_str(), LocalString(pCtx, pParams[2]), pParams[0] < 3 || pParams[3]);
        }

        cell_t N_Equal(IPluginContext* pCtx, const cell_t* pParams)
        {
            const std::string a = LocalString(pCtx, pParams[1]);
            return Utils().StrEqual(a.c_str(), LocalString(pCtx, pParams[2]), pParams[0] < 3 || pParams[3]);
        }

        // ---- time -----------------------------------------------------------------------

        cell_t N_GetTime(IPluginContext*, const cell_t*)
        {
            return static_cast<cell_t>(Utils().GetTime());
        }

        // FormatTime(buffer, maxlen, format, stamp)
        cell_t N_FormatTime(IPluginContext* pCtx, const cell_t* pParams)
        {
            const int64_t stamp = pParams[0] >= 4 ? pParams[4] : -1;
            return ToBuffer(pCtx, pParams[1], pParams[2], Utils().FormatTime(LocalString(pCtx, pParams[3]), stamp).c_str());
        }

        cell_t N_ParseTime(IPluginContext* pCtx, const cell_t* pParams)
        {
            const std::string text = LocalString(pCtx, pParams[1]);
            return static_cast<cell_t>(Utils().ParseTime(text.c_str(), LocalString(pCtx, pParams[2])));
        }

        cell_t N_GetTickCount(IPluginContext*, const cell_t*)
        {
            return static_cast<cell_t>(Utils().GetTickCount());
        }

        // LogToFile(path, format, ...)
        cell_t N_LogToFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<char> message(8192);
            if (!FormatParams(pCtx, pParams, 2, message.data(), message.size()))
                return 0;
            return Utils().LogToFile(CallerId(pCtx), LocalString(pCtx, pParams[1]), message.data());
        }

        // ---- sorting --------------------------------------------------------------------

        template <typename Less>
        void SortCells(cell_t* pArray, cell_t iSize, cell_t iOrder, Less less)
        {
            if (iOrder == kSortRandom)
                std::shuffle(pArray, pArray + iSize, Rng());
            else if (iOrder == kSortDescending)
                std::stable_sort(pArray, pArray + iSize, [&](cell_t a, cell_t b) { return less(b, a); });
            else
                std::stable_sort(pArray, pArray + iSize, less);
        }

        // SortInts(array, size, order)
        cell_t N_SortInts(IPluginContext* pCtx, const cell_t* pParams)
        {
            cell_t* array;
            pCtx->LocalToPhysAddr(pParams[1], &array);
            if (pParams[2] < 0)
                return pCtx->ThrowNativeError("Invalid array size %d", pParams[2]);
            SortCells(array, pParams[2], pParams[0] >= 3 ? pParams[3] : kSortAscending, [](cell_t a, cell_t b) { return a < b; });
            return 0;
        }

        cell_t N_SortFloats(IPluginContext* pCtx, const cell_t* pParams)
        {
            cell_t* array;
            pCtx->LocalToPhysAddr(pParams[1], &array);
            if (pParams[2] < 0)
                return pCtx->ThrowNativeError("Invalid array size %d", pParams[2]);
            SortCells(array, pParams[2], pParams[0] >= 3 ? pParams[3] : kSortAscending, [](cell_t a, cell_t b) { return sp_ctof(a) < sp_ctof(b); });
            return 0;
        }

        // SortStrings(array, count, order): reorders the rows, not their text.
        cell_t N_SortStrings(IPluginContext* pCtx, const cell_t* pParams)
        {
            const cell_t count = pParams[2];
            if (count < 0)
                return pCtx->ThrowNativeError("Invalid array size %d", count);
            cell_t* iv;
            pCtx->LocalToPhysAddr(pParams[1], &iv);
            const bool direct = pCtx->GetRuntime()->UsesDirectArrays();

            // Each row's address: absolute with direct arrays, else relative
            // to its own slot in the indirection vector.
            std::vector<cell_t> rows(count);
            for (cell_t i = 0; i < count; i++)
                rows[i] = direct ? iv[i] : pParams[1] + i * static_cast<cell_t>(sizeof(cell_t)) + iv[i];

            auto less = [pCtx](cell_t a, cell_t b) { return std::strcmp(LocalString(pCtx, a), LocalString(pCtx, b)) < 0; };
            SortCells(rows.data(), count, pParams[0] >= 3 ? pParams[3] : kSortAscending, less);

            for (cell_t i = 0; i < count; i++)
                iv[i] = direct ? rows[i] : rows[i] - (pParams[1] + i * static_cast<cell_t>(sizeof(cell_t)));
            return 0;
        }

        // SortCustom(array, size, func, data): func(a, b, array, data)
        cell_t N_SortCustom(IPluginContext* pCtx, const cell_t* pParams)
        {
            const cell_t size = pParams[2];
            if (size < 0)
                return pCtx->ThrowNativeError("Invalid array size %d", size);
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(pParams[3]));
            if (!fn)
                return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[3]);
            cell_t* array;
            pCtx->LocalToPhysAddr(pParams[1], &array);
            const cell_t data = pParams[0] >= 4 ? pParams[4] : 0;

            // The callback sees the array as it was; the sorted copy goes back after.
            std::vector<cell_t> values(array, array + size);
            bool failed = false;
            std::stable_sort(values.begin(), values.end(), [&](cell_t a, cell_t b)
            {
                if (failed)
                    return false;
                sp::CallArgs args;
                args.PushCell(a);
                args.PushCell(b);
                args.PushArray(array, static_cast<unsigned int>(size));
                args.PushCell(data);
                cell_t result = 0;
                if (!Invoke(fn, args, &result))
                {
                    failed = true;
                    return false;
                }
                return result < 0;
            });
            if (!failed)
                std::copy(values.begin(), values.end(), array);
            return 0;
        }

        // ---- Source2ModRegex ------------------------------------------------------------

        struct RegexObj : HandleObject
        {
            ISource2ModRegex* re = nullptr;
            ~RegexObj() override
            {
                if (re)
                    re->Release();
            }
        };

        HandleType RegexType()
        {
            static const HandleType t = Handles().CreateType("Source2ModRegex", [](void* p) { delete static_cast<RegexObj*>(p); });
            return t;
        }

        ISource2ModRegex* RegexOf(IPluginContext* pCtx, cell_t iHandle)
        {
            auto* obj = static_cast<RegexObj*>(ReadHandle(pCtx, iHandle, RegexType()));
            return obj ? obj->re : nullptr;
        }

        // Compile(pattern, flags, error, maxlen)
        cell_t N_RegexCompile(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string error;
            ISource2ModRegex* re = Utils().CompileRegex(LocalString(pCtx, pParams[1]), pParams[0] >= 2 ? pParams[2] : 0, &error);
            if (!re)
            {
                if (pParams[0] >= 4)
                    ToBuffer(pCtx, pParams[3], pParams[4], error.c_str());
                return 0;
            }
            auto* obj = new RegexObj();
            obj->re = re;
            const cell_t h = Handles().Create(RegexType(), obj, CallerId(pCtx));
            if (!h)
                delete obj;
            return h;
        }

        cell_t N_RegexMatch(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModRegex* re = RegexOf(pCtx, pParams[1]);
            if (!re)
                return 0;
            const std::string text = LocalString(pCtx, pParams[2]);
            const cell_t offset = pParams[0] >= 3 ? pParams[3] : 0;
            if (offset < 0 || static_cast<size_t>(offset) > text.size())
                return pCtx->ThrowNativeError("Offset %d is outside the text", offset);
            return re->Match(text.c_str(), static_cast<size_t>(offset));
        }

        cell_t N_RegexMatchAll(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModRegex* re = RegexOf(pCtx, pParams[1]);
            return re ? re->MatchAll(LocalString(pCtx, pParams[2])) : 0;
        }

        cell_t N_RegexMatchCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModRegex* re = RegexOf(pCtx, pParams[1]);
            return re ? re->MatchCount() : 0;
        }

        cell_t N_RegexCaptureCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModRegex* re = RegexOf(pCtx, pParams[1]);
            return re ? re->CaptureCount(pParams[0] >= 2 ? pParams[2] : 0) : 0;
        }

        // GetSubString(index, buffer, maxlen, match)
        cell_t N_RegexGetSubString(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModRegex* re = RegexOf(pCtx, pParams[1]);
            if (!re)
                return 0;
            const char* sub = re->GetSubString(pParams[2], pParams[0] >= 5 ? pParams[5] : 0);
            if (!sub)
                return 0;
            ToBuffer(pCtx, pParams[3], pParams[4], sub);
            return 1;
        }

        cell_t N_RegexMatchEnd(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModRegex* re = RegexOf(pCtx, pParams[1]);
            return re ? static_cast<cell_t>(re->MatchEnd(pParams[0] >= 2 ? pParams[2] : 0)) : 0;
        }

        // ---- Source2ModProfiler ---------------------------------------------------------

        struct ProfilerObj : HandleObject
        {
            using Clock = std::chrono::steady_clock;
            Clock::time_point start{};
            Clock::time_point stop{};
            bool running = false;
        };

        HandleType ProfilerType()
        {
            static const HandleType t = Handles().CreateType("Source2ModProfiler", [](void* p) { delete static_cast<ProfilerObj*>(p); });
            return t;
        }

        ProfilerObj* ProfilerOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<ProfilerObj*>(ReadHandle(pCtx, iHandle, ProfilerType()));
        }

        cell_t N_ProfilerNew(IPluginContext* pCtx, const cell_t*)
        {
            auto* obj = new ProfilerObj();
            const cell_t h = Handles().Create(ProfilerType(), obj, CallerId(pCtx));
            if (!h)
                delete obj;
            return h;
        }

        cell_t N_ProfilerStart(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ProfilerObj* p = ProfilerOf(pCtx, pParams[1]))
            {
                p->start = ProfilerObj::Clock::now();
                p->running = true;
            }
            return 0;
        }

        cell_t N_ProfilerStop(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ProfilerObj* p = ProfilerOf(pCtx, pParams[1]))
            {
                p->stop = ProfilerObj::Clock::now();
                p->running = false;
            }
            return 0;
        }

        cell_t N_ProfilerTime(IPluginContext* pCtx, const cell_t* pParams)
        {
            ProfilerObj* p = ProfilerOf(pCtx, pParams[1]);
            if (!p)
                return sp_ftoc(0.0f);
            const auto end = p->running ? ProfilerObj::Clock::now() : p->stop;
            return sp_ftoc(std::chrono::duration<float>(end - p->start).count());
        }

        const sp_nativeinfo_t g_utilNatives[] = {
            { "Source2ModUtils.Explode", N_Explode },
            { "Source2ModUtils.Implode", N_Implode },
            { "Source2ModUtils.Replace", N_Replace },
            { "Source2ModUtils.Trim", N_Trim },
            { "Source2ModUtils.Find", N_Find },
            { "Source2ModUtils.Equal", N_Equal },
            { "Source2ModUtils.GetTime", N_GetTime },
            { "Source2ModUtils.FormatTime", N_FormatTime },
            { "Source2ModUtils.ParseTime", N_ParseTime },
            { "Source2ModUtils.GetTickCount", N_GetTickCount },
            { "Source2ModUtils.LogToFile", N_LogToFile },
            { "Source2ModUtils.SortInts", N_SortInts },
            { "Source2ModUtils.SortFloats", N_SortFloats },
            { "Source2ModUtils.SortStrings", N_SortStrings },
            { "Source2ModUtils.SortCustom", N_SortCustom },
            { "Source2ModRegex.Compile", N_RegexCompile },
            { "Source2ModRegex.Match", N_RegexMatch },
            { "Source2ModRegex.MatchAll", N_RegexMatchAll },
            { "Source2ModRegex.MatchCount", N_RegexMatchCount },
            { "Source2ModRegex.CaptureCount", N_RegexCaptureCount },
            { "Source2ModRegex.GetSubString", N_RegexGetSubString },
            { "Source2ModRegex.MatchEnd", N_RegexMatchEnd },
            { "Source2ModProfiler.Source2ModProfiler", N_ProfilerNew },
            { "Source2ModProfiler.Start", N_ProfilerStart },
            { "Source2ModProfiler.Stop", N_ProfilerStop },
            { "Source2ModProfiler.Time.get", N_ProfilerTime },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetUtilNatives()
    {
        return g_utilNatives;
    }
}
