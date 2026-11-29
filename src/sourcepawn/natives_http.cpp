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
 * SourcePawn natives for source2mod/http.inc on the core's HTTP manager
 * (core/http.cpp). Requests are made in the calling script's name, so the core
 * drops them when it unloads.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"
#include "natives_json.h"

#include "core/net/http.h"
#include "core/data/sqlite.h"

#include <sp_callable.h>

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

        IPluginFunction* Function(IPluginContext* pCtx, cell_t nId)
        {
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(nId));
            if (!fn)
                pCtx->ThrowNativeError("Invalid function id (%X)", nId);
            return fn;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t nAddr, cell_t nMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(nAddr, nMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        HandleType FrameType(const char* pszName)
        {
            return Handles().CreateType(pszName, nullptr, 0, false);
        }

        // ---- HTTP ---------------------------------------------------------------------

        struct Headers : HandleObject
        {
            std::vector<Source2ModHTTPHeader> list;
        };

        HandleType HeadersType()
        {
            static const HandleType t = Handles().CreateType("Source2ModHTTPHeaders", [](void* p) { delete static_cast<Headers*>(p); });
            return t;
        }

        Headers* HeadersOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<Headers*>(ReadHandle(pCtx, nHandle, HeadersType()));
        }

        struct ResponseFrame
        {
            const Source2ModHTTPResponse* response;
            JsonValues json;
        };

        HandleType ResponseType()
        {
            static const HandleType t = FrameType("Source2ModHTTPResponse");
            return t;
        }

        ResponseFrame* ResponseOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<ResponseFrame*>(ReadHandle(pCtx, nHandle, ResponseType()));
        }

        cell_t N_HeadersNew(IPluginContext* pCtx, const cell_t*)
        {
            auto* h = new Headers();
            const cell_t handle = Handles().Create(HeadersType(), h, CallerId(pCtx));
            if (!handle)
                delete h;
            return handle;
        }

        cell_t N_HeadersAdd(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Headers* h = HeadersOf(pCtx, pParams[1]))
                h->list.emplace_back(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]));
            return 0;
        }

        cell_t N_HeadersCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            Headers* h = HeadersOf(pCtx, pParams[1]);
            return h ? static_cast<cell_t>(h->list.size()) : 0;
        }

        cell_t N_HeadersClear(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Headers* h = HeadersOf(pCtx, pParams[1]))
                h->list.clear();
            return 0;
        }

        cell_t N_ResponseSuccess(IPluginContext* pCtx, const cell_t* pParams)
        {
            ResponseFrame* r = ResponseOf(pCtx, pParams[1]);
            return r && r->response->m_bSuccess;
        }

        cell_t N_ResponseStatusCode(IPluginContext* pCtx, const cell_t* pParams)
        {
            ResponseFrame* r = ResponseOf(pCtx, pParams[1]);
            return r ? r->response->m_nStatusCode : 0;
        }

        cell_t N_ResponseGetBody(IPluginContext* pCtx, const cell_t* pParams)
        {
            ResponseFrame* r = ResponseOf(pCtx, pParams[1]);
            return r ? ToBuffer(pCtx, pParams[2], pParams[3], r->response->m_sBody.c_str()) : 0;
        }

        cell_t N_ResponseBodyLength(IPluginContext* pCtx, const cell_t* pParams)
        {
            ResponseFrame* r = ResponseOf(pCtx, pParams[1]);
            return r ? static_cast<cell_t>(r->response->m_sBody.size()) : 0;
        }

        cell_t N_ResponseJson(IPluginContext* pCtx, const cell_t* pParams)
        {
            ResponseFrame* r = ResponseOf(pCtx, pParams[1]);
            return r ? r->json.For(r->response->m_pJson) : 0;
        }

        Source2ModHTTPCallback HttpCallback(IPluginFunction* pFn, cell_t nData, PluginId nOwner)
        {
            return Source2ModHTTPCallback([pFn, nData, nOwner](const Source2ModHTTPResponse& response)
            {
                ResponseFrame frame{ &response, {} };
                frame.json.owner = nOwner;
                const cell_t handle = Handles().Create(ResponseType(), &frame, nOwner);
                sp::CallArgs args;
                args.PushCell(handle);
                args.PushCell(nData);
                Invoke(pFn, args);
                frame.json.FreeAll();
                Handles().Free(handle, 0, true);
            });
        }

        /// The headers argument (null allowed); false after a script error.
        bool HeadersArg(IPluginContext* pCtx, cell_t nHandle, const std::vector<Source2ModHTTPHeader>** ppOut)
        {
            *ppOut = nullptr;
            if (!nHandle)
                return true;
            Headers* h = HeadersOf(pCtx, nHandle);
            if (!h)
                return false;
            *ppOut = &h->list;
            return true;
        }

        const char* BodyArg(IPluginContext* pCtx, cell_t nAddr)
        {
            const char* body = LocalString(pCtx, nAddr);
            return *body ? body : nullptr;
        }

        // Request(method, url, body, callback, data, headers)
        cell_t N_HttpRequest(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (pParams[1] < static_cast<cell_t>(ESource2ModHTTPMethod::Get) || pParams[1] > static_cast<cell_t>(ESource2ModHTTPMethod::Head))
                return pCtx->ThrowNativeError("Invalid HTTP method %d", pParams[1]);
            IPluginFunction* fn = Function(pCtx, pParams[4]);
            const std::vector<Source2ModHTTPHeader>* headers;
            if (!fn || !HeadersArg(pCtx, pParams[6], &headers))
                return 0;
            const PluginId owner = CallerId(pCtx);
            http::httpManager.Request(owner, static_cast<ESource2ModHTTPMethod>(pParams[1]), LocalString(pCtx, pParams[2]), BodyArg(pCtx, pParams[3]),
                                      HttpCallback(fn, pParams[5], owner), headers);
            return 0;
        }

        // Get(url, callback, data, headers)
        cell_t N_HttpGet(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = Function(pCtx, pParams[2]);
            const std::vector<Source2ModHTTPHeader>* headers;
            if (!fn || !HeadersArg(pCtx, pParams[4], &headers))
                return 0;
            const PluginId owner = CallerId(pCtx);
            http::httpManager.Get(owner, LocalString(pCtx, pParams[1]), HttpCallback(fn, pParams[3], owner), headers);
            return 0;
        }

#define S2M_HTTP_WITH_BODY(name)                                                                                   \
        cell_t N_Http##name(IPluginContext* ctx, const cell_t* params)                                            \
        {                                                                                                         \
            IPluginFunction* fn = Function(ctx, params[3]);                                                       \
            const std::vector<Source2ModHTTPHeader>* headers;                                                     \
            if (!fn || !HeadersArg(ctx, params[5], &headers))                                                     \
                return 0;                                                                                         \
            const PluginId owner = CallerId(ctx);                                                                 \
            http::httpManager.name(owner, LocalString(ctx, params[1]), BodyArg(ctx, params[2]),                    \
                                   HttpCallback(fn, params[4], owner), headers);                                  \
            return 0;                                                                                             \
        }
        S2M_HTTP_WITH_BODY(Post)
        S2M_HTTP_WITH_BODY(Put)
        S2M_HTTP_WITH_BODY(Patch)
        S2M_HTTP_WITH_BODY(Delete)
#undef S2M_HTTP_WITH_BODY

        cell_t N_HttpIsAvailable(IPluginContext*, const cell_t*)
        {
            return http::httpManager.IsAvailable();
        }

        cell_t N_HttpPendingCount(IPluginContext*, const cell_t*)
        {
            return http::httpManager.PendingCount();
        }

        const sp_nativeinfo_t g_httpNatives[] = {
            { "Source2ModHTTPHeaders.Source2ModHTTPHeaders", N_HeadersNew },
            { "Source2ModHTTPHeaders.Add", N_HeadersAdd },
            { "Source2ModHTTPHeaders.Count", N_HeadersCount },
            { "Source2ModHTTPHeaders.Clear", N_HeadersClear },
            { "Source2ModHTTPResponse.Success", N_ResponseSuccess },
            { "Source2ModHTTPResponse.StatusCode", N_ResponseStatusCode },
            { "Source2ModHTTPResponse.GetBody", N_ResponseGetBody },
            { "Source2ModHTTPResponse.BodyLength", N_ResponseBodyLength },
            { "Source2ModHTTPResponse.Json", N_ResponseJson },
            { "Source2ModHTTP.IsAvailable", N_HttpIsAvailable },
            { "Source2ModHTTP.PendingCount", N_HttpPendingCount },
            { "Source2ModHTTP.Request", N_HttpRequest },
            { "Source2ModHTTP.Get", N_HttpGet },
            { "Source2ModHTTP.Post", N_HttpPost },
            { "Source2ModHTTP.Put", N_HttpPut },
            { "Source2ModHTTP.Patch", N_HttpPatch },
            { "Source2ModHTTP.Delete", N_HttpDelete },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetHttpNatives()
    {
        return g_httpNatives;
    }

    bool HttpHeadersArg(IPluginContext* pCtx, cell_t nHandle, const std::vector<Source2ModHTTPHeader>** ppOut)
    {
        return HeadersArg(pCtx, nHandle, ppOut);
    }
}
