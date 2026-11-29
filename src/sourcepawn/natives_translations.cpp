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
 * SourcePawn natives for translations (source2mod/translations.inc):
 * Source2ModTranslations on ISource2ModTranslations, the calling script's
 * phrases. Format's %t / %T are in natives.cpp (TranslateInto).
 */
#include "natives.h"
#include "scriptplugin.h"

#include "core/game/translations.h"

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

        translations::TranslationsManager& Tr()
        {
            return translations::translationsManager;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t nAddr, cell_t nMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(nAddr, nMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_GetLanguageCount(IPluginContext*, const cell_t*)
        {
            return Tr().GetLanguageCount();
        }

        // GetLanguageInfo(language, code, codeLen, name, nameLen)
        cell_t N_GetLanguageInfo(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* code = nullptr;
            const char* name = nullptr;
            if (!Tr().GetLanguageInfo(pParams[1], &code, &name))
                return 0;
            ToBuffer(pCtx, pParams[2], pParams[3], code);
            if (pParams[0] >= 5)
                ToBuffer(pCtx, pParams[4], pParams[5], name);
            return 1;
        }

        cell_t N_FindLanguage(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Tr().FindLanguage(LocalString(pCtx, pParams[1]));
        }

        cell_t N_AddLanguage(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Tr().AddLanguage(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
        }

        cell_t N_GetServerLanguage(IPluginContext*, const cell_t*)
        {
            return Tr().GetServerLanguage();
        }

        cell_t N_GetPlayerLanguage(IPluginContext*, const cell_t* pParams)
        {
            return Tr().GetPlayerLanguage(CPlayerSlot(pParams[1]));
        }

        cell_t N_SetPlayerLanguage(IPluginContext*, const cell_t* pParams)
        {
            Tr().SetPlayerLanguage(CPlayerSlot(pParams[1]), pParams[2]);
            return 0;
        }

        // LoadPhraseFile(file, error, maxlen) / LoadPhrasesJson(json, error, maxlen)
        template <bool kJson>
        cell_t LoadPhrases(IPluginContext* pCtx, const cell_t* pParams)
        {
            char error[256] = "";
            const bool ok = kJson ? Tr().LoadPhrasesJson(CallerId(pCtx), LocalString(pCtx, pParams[1]), error, sizeof(error))
                                  : Tr().LoadPhraseFile(CallerId(pCtx), LocalString(pCtx, pParams[1]), error, sizeof(error));
            if (pParams[0] >= 3)
                ToBuffer(pCtx, pParams[2], pParams[3], error);
            return ok;
        }

        // AddPhrase(phrase, language, text, format)
        cell_t N_AddPhrase(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* format = pParams[0] >= 4 ? LocalString(pCtx, pParams[4]) : "";
            Tr().AddPhrase(CallerId(pCtx), LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]),
                           *format ? format : nullptr);
            return 0;
        }

        cell_t N_RemovePhrase(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Tr().RemovePhrase(CallerId(pCtx), LocalString(pCtx, pParams[1]), pParams[0] >= 2 ? LocalString(pCtx, pParams[2]) : "");
        }

        cell_t N_ClearPhrases(IPluginContext* pCtx, const cell_t*)
        {
            Tr().ClearPhrases(CallerId(pCtx));
            return 0;
        }

        cell_t N_PhraseExists(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Tr().PhraseExists(CallerId(pCtx), LocalString(pCtx, pParams[1]));
        }

        cell_t N_IsTranslatedFor(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Tr().IsTranslatedFor(CallerId(pCtx), LocalString(pCtx, pParams[1]), pParams[2]);
        }

        // Translate(phrase, target, buffer, maxlen)
        cell_t N_Translate(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<char> buf(std::max<cell_t>(pParams[4], 1));
            Tr().Translate(CallerId(pCtx), LocalString(pCtx, pParams[1]), CPlayerSlot(pParams[2]), buf.data(), buf.size());
            return ToBuffer(pCtx, pParams[3], pParams[4], buf.data());
        }

        // TranslateLanguage(phrase, language, buffer, maxlen)
        cell_t N_TranslateLanguage(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<char> buf(std::max<cell_t>(pParams[4], 1));
            Tr().TranslateLanguage(CallerId(pCtx), LocalString(pCtx, pParams[1]), pParams[2], buf.data(), buf.size());
            return ToBuffer(pCtx, pParams[3], pParams[4], buf.data());
        }

        // FormatPhrase(buffer, maxlen, target, phrase, any ...)
        cell_t N_FormatPhrase(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string out;
            int arg = 5;
            if (!TranslateInto(pCtx, pParams, arg, pParams[3], LocalString(pCtx, pParams[4]), out))
                return 0;
            return ToBuffer(pCtx, pParams[1], pParams[2], out.c_str());
        }

        cell_t N_SetFormatTarget(IPluginContext*, const cell_t* pParams)
        {
            SetFormatTarget(pParams[1]);
            return 0;
        }

        const sp_nativeinfo_t g_translationNatives[] = {
            { "Source2ModTranslations.GetLanguageCount", N_GetLanguageCount },
            { "Source2ModTranslations.GetLanguageInfo", N_GetLanguageInfo },
            { "Source2ModTranslations.FindLanguage", N_FindLanguage },
            { "Source2ModTranslations.AddLanguage", N_AddLanguage },
            { "Source2ModTranslations.GetServerLanguage", N_GetServerLanguage },
            { "Source2ModTranslations.GetPlayerLanguage", N_GetPlayerLanguage },
            { "Source2ModTranslations.SetPlayerLanguage", N_SetPlayerLanguage },
            { "Source2ModTranslations.LoadPhraseFile", LoadPhrases<false> },
            { "Source2ModTranslations.LoadPhrasesJson", LoadPhrases<true> },
            { "Source2ModTranslations.AddPhrase", N_AddPhrase },
            { "Source2ModTranslations.RemovePhrase", N_RemovePhrase },
            { "Source2ModTranslations.ClearPhrases", N_ClearPhrases },
            { "Source2ModTranslations.PhraseExists", N_PhraseExists },
            { "Source2ModTranslations.IsTranslatedFor", N_IsTranslatedFor },
            { "Source2ModTranslations.Translate", N_Translate },
            { "Source2ModTranslations.TranslateLanguage", N_TranslateLanguage },
            { "Source2ModTranslations.FormatPhrase", N_FormatPhrase },
            { "Source2ModTranslations.SetFormatTarget", N_SetFormatTarget },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetTranslationNatives()
    {
        return g_translationNatives;
    }
}
