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
 * Authors:
 *   - Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
 *
 * Project: Source2Mod
 */

/*
 * SourcePawn natives for source2mod/configs.inc on the core's configs
 * (core/configs.cpp). A Source2ModConfig handle is the script's config; the
 * JSON values Root() / Find() give out are lent handles of the current
 * document, freed whenever a new one goes live (a reload, a Set*), so a
 * script never reads a document the core already let go of.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"
#include "natives_json.h"

#include "core/data/configs.h"
#include "core/plugins/pluginmanager.h"
#include "utils/format.h"

#include <sp_callable.h>

#include <cerrno>
#include <cstdlib>
#include <string>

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

        cell_t ToBuffer(IPluginContext* pCtx, cell_t nAddr, cell_t nMaxlen, const char* pszValue)
        {
            if (nMaxlen <= 0)
                return 0;
            size_t written = 0;
            pCtx->StringToLocalUTF8(nAddr, nMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        /// An unset function argument: INVALID_FUNCTION compiles to 0 with this spcomp, -1 with others.
        bool IsUnset(cell_t nId)
        {
            return nId == -1 || nId == 0;
        }

        ISource2ModPlugin* PluginOf(PluginId nId)
        {
            for (auto& p : pluginManager.m_plugins)
            {
                if (p && p->id == nId)
                    return p->api;
            }
            return nullptr;
        }

        /// The script's config: the core's handle, its callback, and the
        /// value handles lent out of the current document.
        struct Config final : HandleObject, ISource2ModConfigListener
        {
            ISource2ModConfig* config = nullptr;
            PluginId owner = 0;
            std::string name;
            IPluginFunction* callback = nullptr;
            IPluginFunction* validator = nullptr;
            cell_t handle = 0;
            JsonValues values;

            ~Config() override
            {
                values.FreeAll();
                // Gone already when the plugin unloaded: the core drops its
                // configs before its handles. Looked up by owner and name
                // rather than trusting the pointer, which may be reused by then.
                if (config && configs::configsManager.Get(owner, name.c_str()) == config)
                    configs::configsManager.Unregister(config);
            }

            bool OnConfigValidate(ISource2ModConfig* pChanged, const ISource2ModJSONValue* pRoot, char* pszError, size_t nMaxlen) override
            {
                if (!validator || !handle)
                    return true;
                JsonValues lent;
                lent.owner = owner;
                char reason[256] = "";
                sp::CallArgs args;
                args.PushCell(handle);
                args.PushCell(lent.For(pRoot));
                args.PushString(reason, sizeof(reason), SM_PARAM_STRING_UTF8 | SM_PARAM_STRING_COPY | SM_PARAM_COPYBACK);
                args.PushCell(sizeof(reason));
                cell_t ok = 1;
                const bool ran = Invoke(validator, args, &ok);
                lent.FreeAll();
                if (ran && ok)
                    return true;
                if (pszError && nMaxlen)
                    utils::Format(pszError, nMaxlen, "%s", ran ? reason : "the script's validator raised an error");
                return false;
            }

            void OnConfigChanged(ISource2ModConfig* pChanged, ConfigChange eReason) override
            {
                config = pChanged;
                values.FreeAll();
                if (!callback || !handle)
                    return;
                sp::CallArgs args;
                args.PushCell(handle);
                args.PushCell(static_cast<cell_t>(eReason));
                Invoke(callback, args);
            }
        };

        HandleType ConfigType()
        {
            static const HandleType t = Handles().CreateType("Source2ModConfig", [](void* p) { delete static_cast<Config*>(p); });
            return t;
        }

        Config* ConfigOf(IPluginContext* pCtx, cell_t nHandle)
        {
            auto* c = static_cast<Config*>(ReadHandle(pCtx, nHandle, ConfigType()));
            return c && c->config ? c : nullptr;
        }

        /// What Source2ModConfig.Register and Source2ModConfigDefaults.Register share.
        cell_t RegisterConfig(IPluginContext* pCtx, const char* pszName, const char* pszDefaults, cell_t nCallback, cell_t nFlags, cell_t nValidator = 0)
        {
            const PluginId owner = CallerId(pCtx);
            ISource2ModPlugin* plugin = PluginOf(owner);
            if (!plugin)
                return pCtx->ThrowNativeError("Source2ModConfig.Register: the calling plugin is not loaded");

            IPluginFunction* fn = nullptr;
            if (!IsUnset(nCallback))
            {
                fn = pCtx->GetFunctionById(static_cast<funcid_t>(nCallback));
                if (!fn)
                    return pCtx->ThrowNativeError("Invalid function id (%X)", nCallback);
            }

            auto* c = new Config();
            c->owner = owner;
            c->name = pszName;
            c->callback = fn;
            c->validator = IsUnset(nValidator) ? nullptr : pCtx->GetFunctionById(static_cast<funcid_t>(nValidator));
            c->values.owner = owner;
            c->handle = Handles().Create(ConfigType(), c, owner);
            if (!c->handle)
            {
                delete c;
                return 0;
            }

            char error[512] = "";
            ISource2ModConfig* config = configs::configsManager.RegisterFor(owner, pszName, pszDefaults, static_cast<uint32_t>(nFlags), c, error, sizeof(error));
            if (!config)
            {
                Handles().Free(c->handle, 0, true);
                return pCtx->ThrowNativeError("Source2ModConfig.Register: %s", error);
            }

            c->config = config;
            return c->handle;
        }

        // Register(name, defaults, callback, flags)
        cell_t N_ConfigRegister(IPluginContext* pCtx, const cell_t* pParams)
        {
            return RegisterConfig(pCtx, LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), pParams[3], pParams[4], pParams[0] >= 5 ? pParams[5] : 0);
        }

        // ---- Source2ModConfigDefaults: the SDK's builder behind a handle ----------------

        struct Defaults final : HandleObject
        {
            Source2ModConfigDefaults builder;
        };

        HandleType DefaultsType()
        {
            static const HandleType t = Handles().CreateType("Source2ModConfigDefaults", [](void* p) { delete static_cast<Defaults*>(p); });
            return t;
        }

        Defaults* DefaultsOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<Defaults*>(ReadHandle(pCtx, nHandle, DefaultsType()));
        }

        /// The optional comment argument; null when it is "" or absent.
        const char* CommentArg(IPluginContext* pCtx, const cell_t* pParams, int nIndex)
        {
            if (pParams[0] < nIndex)
                return nullptr;
            const char* comment = LocalString(pCtx, pParams[nIndex]);
            return *comment ? comment : nullptr;
        }

        cell_t N_DefaultsCreate(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* d = new Defaults();
            const cell_t h = Handles().Create(DefaultsType(), d, CallerId(pCtx));
            if (!h)
                delete d;
            return h;
        }

        // AddString(key, value, comment)
        cell_t N_DefaultsAddString(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Defaults* d = DefaultsOf(pCtx, pParams[1]))
                d->builder.Add(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]), CommentArg(pCtx, pParams, 4));
            return 0;
        }

        cell_t N_DefaultsAddInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Defaults* d = DefaultsOf(pCtx, pParams[1]))
                d->builder.Add(LocalString(pCtx, pParams[2]), static_cast<int>(pParams[3]), CommentArg(pCtx, pParams, 4));
            return 0;
        }

        cell_t N_DefaultsAddFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Defaults* d = DefaultsOf(pCtx, pParams[1]))
                d->builder.Add(LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]), CommentArg(pCtx, pParams, 4));
            return 0;
        }

        cell_t N_DefaultsAddBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Defaults* d = DefaultsOf(pCtx, pParams[1]))
                d->builder.Add(LocalString(pCtx, pParams[2]), pParams[3] != 0, CommentArg(pCtx, pParams, 4));
            return 0;
        }

        cell_t N_DefaultsAddJSON(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Defaults* d = DefaultsOf(pCtx, pParams[1]))
                d->builder.AddJSON(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]), CommentArg(pCtx, pParams, 4));
            return 0;
        }

        // ToString(buffer, maxlen)
        cell_t N_DefaultsToString(IPluginContext* pCtx, const cell_t* pParams)
        {
            Defaults* d = DefaultsOf(pCtx, pParams[1]);
            return d ? ToBuffer(pCtx, pParams[2], pParams[3], d->builder.Json()) : 0;
        }

        // Register(name, callback, flags)
        cell_t N_DefaultsRegister(IPluginContext* pCtx, const cell_t* pParams)
        {
            Defaults* d = DefaultsOf(pCtx, pParams[1]);
            if (!d)
                return 0;
            const std::string text = d->builder.Json();
            return RegisterConfig(pCtx, LocalString(pCtx, pParams[2]), text.c_str(), pParams[3], pParams[4], pParams[0] >= 5 ? pParams[5] : 0);
        }

        cell_t N_ConfigRoot(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            return c ? c->values.For(c->config->Root()) : 0;
        }

        cell_t N_ConfigDefaults(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            return c ? c->values.For(c->config->Defaults()) : 0;
        }

        cell_t N_ConfigFind(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            return c ? c->values.For(c->config->Find(LocalString(pCtx, pParams[2]))) : 0;
        }

        cell_t N_ConfigGetName(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            return c ? ToBuffer(pCtx, pParams[2], pParams[3], c->config->GetName()) : 0;
        }

        cell_t N_ConfigGetPath(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            return c ? ToBuffer(pCtx, pParams[2], pParams[3], c->config->GetPath()) : 0;
        }

        cell_t N_ConfigGetLastError(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            return c ? ToBuffer(pCtx, pParams[2], pParams[3], c->config->GetLastError()) : 0;
        }

        cell_t N_ConfigGeneration(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            return c ? static_cast<cell_t>(c->config->GetGeneration()) : 0;
        }

        // A Set* makes a new document: the lent values of the old one go.
        template <typename Fn>
        cell_t Set(IPluginContext* pCtx, const cell_t* pParams, Fn&& set)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            if (!c)
                return 0;
            const bool ok = set(c->config, LocalString(pCtx, pParams[2]));
            if (ok)
                c->values.FreeAll();
            return ok;
        }

        cell_t N_ConfigSetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Set(pCtx, pParams, [&](ISource2ModConfig* c, const char* p) { return c->SetString(p, LocalString(pCtx, pParams[3])); });
        }

        cell_t N_ConfigSetInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Set(pCtx, pParams, [&](ISource2ModConfig* c, const char* p) { return c->SetInt64(p, pParams[3]); });
        }

        cell_t N_ConfigSetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Set(pCtx, pParams, [&](ISource2ModConfig* c, const char* p) { return c->SetDouble(p, sp_ctof(pParams[3])); });
        }

        // SetInt64(pointer, value) / SetDouble(pointer, value): the value as
        // decimal text, for numbers a cell cannot hold (64-bit ids, doubles
        // past float precision). Text that is not one whole number fails.
        cell_t N_ConfigSetInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* text = LocalString(pCtx, pParams[3]);
            char* end = nullptr;
            errno = 0;
            const long long value = strtoll(text, &end, 10);
            if (!*text || *end || errno == ERANGE)
                return 0;
            return Set(pCtx, pParams, [&](ISource2ModConfig* c, const char* p) { return c->SetInt64(p, static_cast<int64_t>(value)); });
        }

        cell_t N_ConfigSetDouble(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* text = LocalString(pCtx, pParams[3]);
            char* end = nullptr;
            errno = 0;
            const double value = strtod(text, &end);
            if (!*text || *end || errno == ERANGE)
                return 0;
            return Set(pCtx, pParams, [&](ISource2ModConfig* c, const char* p) { return c->SetDouble(p, value); });
        }

        cell_t N_ConfigSetBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Set(pCtx, pParams, [&](ISource2ModConfig* c, const char* p) { return c->SetBool(p, pParams[3] != 0); });
        }

        cell_t N_ConfigSetJSON(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Set(pCtx, pParams, [&](ISource2ModConfig* c, const char* p) { return c->SetJSON(p, LocalString(pCtx, pParams[3])); });
        }

        cell_t N_ConfigRemove(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Set(pCtx, pParams, [](ISource2ModConfig* c, const char* p) { return c->Remove(p); });
        }

        // Save(error, maxlen)
        cell_t N_ConfigSave(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            if (!c)
                return 0;
            char error[512] = "";
            const bool ok = c->config->Save(error, sizeof(error));
            if (!ok)
                ToBuffer(pCtx, pParams[2], pParams[3], error);
            return ok;
        }

        // Reload(error, maxlen); OnConfigChanged frees the lent values.
        cell_t N_ConfigReload(IPluginContext* pCtx, const cell_t* pParams)
        {
            Config* c = ConfigOf(pCtx, pParams[1]);
            if (!c)
                return 0;
            char error[512] = "";
            const bool ok = c->config->Reload(error, sizeof(error));
            if (!ok)
                ToBuffer(pCtx, pParams[2], pParams[3], error);
            return ok;
        }

        const sp_nativeinfo_t g_configNatives[] = {
            { "Source2ModConfig.Register", N_ConfigRegister },
            { "Source2ModConfig.Root", N_ConfigRoot },
            { "Source2ModConfig.Defaults", N_ConfigDefaults },
            { "Source2ModConfig.Find", N_ConfigFind },
            { "Source2ModConfig.GetName", N_ConfigGetName },
            { "Source2ModConfig.GetPath", N_ConfigGetPath },
            { "Source2ModConfig.GetLastError", N_ConfigGetLastError },
            { "Source2ModConfig.Generation.get", N_ConfigGeneration },
            { "Source2ModConfig.SetString", N_ConfigSetString },
            { "Source2ModConfig.SetInt", N_ConfigSetInt },
            { "Source2ModConfig.SetFloat", N_ConfigSetFloat },
            { "Source2ModConfig.SetInt64", N_ConfigSetInt64 },
            { "Source2ModConfig.SetDouble", N_ConfigSetDouble },
            { "Source2ModConfig.SetBool", N_ConfigSetBool },
            { "Source2ModConfig.SetJSON", N_ConfigSetJSON },
            { "Source2ModConfig.Remove", N_ConfigRemove },
            { "Source2ModConfig.Save", N_ConfigSave },
            { "Source2ModConfig.Reload", N_ConfigReload },
            { "Source2ModConfigDefaults.Source2ModConfigDefaults", N_DefaultsCreate },
            { "Source2ModConfigDefaults.AddString", N_DefaultsAddString },
            { "Source2ModConfigDefaults.AddInt", N_DefaultsAddInt },
            { "Source2ModConfigDefaults.AddFloat", N_DefaultsAddFloat },
            { "Source2ModConfigDefaults.AddBool", N_DefaultsAddBool },
            { "Source2ModConfigDefaults.AddJSON", N_DefaultsAddJSON },
            { "Source2ModConfigDefaults.ToString", N_DefaultsToString },
            { "Source2ModConfigDefaults.Register", N_DefaultsRegister },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetConfigNatives()
    {
        return g_configNatives;
    }
}
