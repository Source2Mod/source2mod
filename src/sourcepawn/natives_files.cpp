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
 * SourcePawn natives for files (source2mod/files.inc): Source2ModFiles,
 * Source2ModFile, Source2ModKeyValues (a tree with a cursor) and
 * Source2ModKvParser (the streaming reader), on ISource2ModFiles.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/data/files.h"

#include <filesystem/ifilesystem.h>
#include <interfaces/interfaces.h>
#include <sp_callable.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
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

        files::FilesManager& Files()
        {
            return files::filesManager;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t iAddr, cell_t iMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        /// Cells an ArrayList block needs for strings up to `longest` bytes.
        cell_t BlockFor(size_t uLongest)
        {
            return static_cast<cell_t>((uLongest + 1 + sizeof(cell_t) - 1) / sizeof(cell_t));
        }

        // ---- Source2ModFiles ------------------------------------------------------------

        cell_t N_ResolvePath(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], Files().ResolvePath(LocalString(pCtx, pParams[1])).c_str());
        }

        cell_t N_FileExists(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Files().FileExists(LocalString(pCtx, pParams[1]));
        }

        cell_t N_DirExists(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Files().DirExists(LocalString(pCtx, pParams[1]));
        }

        cell_t N_FileSize(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(Files().FileSize(LocalString(pCtx, pParams[1])));
        }

        cell_t N_FileTime(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(Files().FileTime(LocalString(pCtx, pParams[1])));
        }

        cell_t N_ReadFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string contents;
            if (!Files().ReadFile(LocalString(pCtx, pParams[1]), contents))
                return -1;
            return ToBuffer(pCtx, pParams[2], pParams[3], contents.c_str());
        }

        cell_t N_WriteFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* text = LocalString(pCtx, pParams[2]);
            return Files().WriteFile(LocalString(pCtx, pParams[1]), text, std::strlen(text), pParams[0] >= 3 && pParams[3]);
        }

        cell_t N_DeleteFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Files().DeleteFile(LocalString(pCtx, pParams[1]));
        }

        cell_t N_RenameFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Files().RenameFile(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
        }

        cell_t N_CreateDirectory(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Files().CreateDirectory(LocalString(pCtx, pParams[1]));
        }

        cell_t N_RemoveDirectory(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Files().RemoveDirectory(LocalString(pCtx, pParams[1]));
        }

        cell_t N_ListDirectory(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<std::string> entries;
            size_t longest = 0;
            const bool ok = Files().ListDirectory(LocalString(pCtx, pParams[1]), [&](const char* pszName, bool bDirectory)
            {
                entries.emplace_back(std::string(pszName) + (bDirectory ? "/" : ""));
                longest = std::max(longest, entries.back().size());
                return true;
            });
            if (!ok)
                return 0;
            return FillStringList(pCtx, 0, entries, false, BlockFor(longest), CallerId(pCtx));
        }

        // ---- Source2ModFile -------------------------------------------------------------

        struct FileObj : HandleObject
        {
            FILE* file = nullptr;
            ~FileObj() override
            {
                if (file)
                    std::fclose(file);
            }
        };

        HandleType FileType()
        {
            static const HandleType t = Handles().CreateType("Source2ModFile", [](void* p) { delete static_cast<FileObj*>(p); });
            return t;
        }

        FileObj* FileOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<FileObj*>(ReadHandle(pCtx, iHandle, FileType()));
        }

        // Open(path, mode)
        cell_t N_FileOpen(IPluginContext* pCtx, const cell_t* pParams)
        {
            const std::string path = Files().ResolvePath(LocalString(pCtx, pParams[1]));
            const char* mode = LocalString(pCtx, pParams[2]);
            if (std::strchr(mode, 'w') || std::strchr(mode, 'a'))
            {
                std::error_code ec;
                std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
            }
            FILE* file = std::fopen(path.c_str(), mode);
            if (!file)
                return 0;
            auto* obj = new FileObj();
            obj->file = file;
            const cell_t h = Handles().Create(FileType(), obj, CallerId(pCtx));
            if (!h)
                delete obj;
            return h;
        }

        // ReadLine(buffer, maxlen)
        cell_t N_FileReadLine(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            if (!f)
                return 0;
            std::string line;
            char chunk[512];
            bool any = false;
            while (std::fgets(chunk, sizeof(chunk), f->file))
            {
                any = true;
                line += chunk;
                if (!line.empty() && line.back() == '\n')
                    break;
            }
            if (!any)
                return 0;
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
                line.pop_back();
            ToBuffer(pCtx, pParams[2], pParams[3], line.c_str());
            return 1;
        }

        cell_t N_FileWriteString(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            if (!f)
                return 0;
            const char* text = LocalString(pCtx, pParams[2]);
            const size_t len = std::strlen(text);
            return std::fwrite(text, 1, len, f->file) == len;
        }

        // WriteLine(format, ...)
        cell_t N_FileWriteLine(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            if (!f)
                return 0;
            std::vector<char> buffer(8192);
            size_t written = 0;
            if (!FormatParams(pCtx, pParams, 2, buffer.data(), buffer.size(), &written))
                return 0;
            return std::fwrite(buffer.data(), 1, written, f->file) == written && std::fputc('\n', f->file) != EOF;
        }

        cell_t N_FileEndOfFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            if (!f)
                return 1;
            const int c = std::fgetc(f->file);
            if (c == EOF)
                return 1;
            std::ungetc(c, f->file);
            return 0;
        }

        cell_t N_FileSeek(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            if (!f)
                return 0;
            const int whence = pParams[0] >= 3 ? pParams[3] : 0;
            return std::fseek(f->file, pParams[2], whence == 1 ? SEEK_CUR : whence == 2 ? SEEK_END : SEEK_SET) == 0;
        }

        cell_t N_FilePosition(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            return f ? static_cast<cell_t>(std::ftell(f->file)) : -1;
        }

        cell_t N_FileFlush(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            return f && std::fflush(f->file) == 0;
        }

        // ---- binary access: items of 1, 2 or 4 bytes, little-endian, one per cell.
        // 1- and 2-byte items read as unsigned (SourceMod's File.Read does the
        // same); a write keeps the low bytes of each cell.

        bool ValidItemSize(cell_t iSize)
        {
            return iSize == 1 || iSize == 2 || iSize == 4;
        }

        bool ReadItem(FILE* pFile, cell_t iSize, cell_t& iOut)
        {
            uint8_t bytes[4] = {};
            if (std::fread(bytes, 1, static_cast<size_t>(iSize), pFile) != static_cast<size_t>(iSize))
                return false;
            uint32_t value = 0;
            for (cell_t i = 0; i < iSize; ++i)
                value |= static_cast<uint32_t>(bytes[i]) << (8 * i);
            iOut = static_cast<cell_t>(value);
            return true;
        }

        bool WriteItem(FILE* pFile, cell_t iSize, cell_t iValue)
        {
            uint8_t bytes[4];
            const auto v = static_cast<uint32_t>(iValue);
            for (cell_t i = 0; i < iSize; ++i)
                bytes[i] = static_cast<uint8_t>(v >> (8 * i));
            return std::fwrite(bytes, 1, static_cast<size_t>(iSize), pFile) == static_cast<size_t>(iSize);
        }

        // Read(any[] items, int count, int size) -> items read, -1 on a bad handle
        cell_t N_FileRead(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            if (!f)
                return -1;
            const cell_t count = pParams[3], size = pParams[4];
            if (!ValidItemSize(size))
                return pCtx->ThrowNativeError("Invalid item size %d (1, 2 or 4)", size);
            if (count < 0)
                return pCtx->ThrowNativeError("Invalid item count %d", count);
            cell_t* items = nullptr;
            if (pCtx->LocalToPhysAddr(pParams[2], &items) != SP_ERROR_NONE)
                return -1;
            cell_t read = 0;
            while (read < count && ReadItem(f->file, size, items[read]))
                ++read;
            return read;
        }

        // Write(const any[] items, int count, int size)
        cell_t N_FileWrite(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            if (!f)
                return 0;
            const cell_t count = pParams[3], size = pParams[4];
            if (!ValidItemSize(size))
                return pCtx->ThrowNativeError("Invalid item size %d (1, 2 or 4)", size);
            if (count < 0)
                return pCtx->ThrowNativeError("Invalid item count %d", count);
            cell_t* items = nullptr;
            if (pCtx->LocalToPhysAddr(pParams[2], &items) != SP_ERROR_NONE)
                return 0;
            for (cell_t i = 0; i < count; ++i)
                if (!WriteItem(f->file, size, items[i]))
                    return 0;
            return 1;
        }

        // ReadInt8/16/32(int &value): the size is the native's own.
        template <cell_t Size>
        cell_t N_FileReadInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            cell_t* out = nullptr;
            if (!f || pCtx->LocalToPhysAddr(pParams[2], &out) != SP_ERROR_NONE)
                return 0;
            cell_t value = 0;
            if (!ReadItem(f->file, Size, value))
                return 0;
            if (pParams[0] >= 3 && pParams[3] && Size < 4)  // signed
                value = Size == 1 ? static_cast<int8_t>(value) : static_cast<int16_t>(value);
            *out = value;
            return 1;
        }

        template <cell_t Size>
        cell_t N_FileWriteInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            FileObj* f = FileOf(pCtx, pParams[1]);
            return f && WriteItem(f->file, Size, pParams[2]);
        }

        // ---- Source2ModKeyValues ---------------------------------------------------------

        /// The tree and a cursor into it: the nodes from the root down. Only
        /// this handle edits its tree, and every edit is under the cursor or
        /// of the cursor's own key, so the nodes on the stack stay valid.
        struct KvObj : HandleObject
        {
            std::unique_ptr<files::KeyValues> root;
            std::vector<files::KeyValues*> stack;

            files::KeyValues* Cur() { return stack.empty() ? root.get() : stack.back(); }
        };

        HandleType KvType()
        {
            static const HandleType t = Handles().CreateType("Source2ModKeyValues", [](void* p) { delete static_cast<KvObj*>(p); });
            return t;
        }

        KvObj* KvOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<KvObj*>(ReadHandle(pCtx, iHandle, KvType()));
        }

        cell_t NewKv(IPluginContext* pCtx, files::KeyValues* pTree)
        {
            auto* obj = new KvObj();
            obj->root.reset(pTree);
            const cell_t h = Handles().Create(KvType(), obj, CallerId(pCtx));
            if (!h)
                delete obj;
            return h;
        }

        files::KeyValues* CurOf(IPluginContext* pCtx, cell_t iHandle)
        {
            KvObj* kv = KvOf(pCtx, iHandle);
            return kv ? kv->Cur() : nullptr;
        }

        cell_t N_KvNew(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* tree = new files::KeyValues();
            tree->SetName(LocalString(pCtx, pParams[1]));
            return NewKv(pCtx, tree);
        }

        cell_t N_KvLoadFromFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            KvObj* kv = KvOf(pCtx, pParams[1]);
            if (!kv)
                return 0;
            kv->stack.clear();
            return kv->root->LoadFromFile(LocalString(pCtx, pParams[2]), pParams[0] >= 3 && pParams[3]);
        }

        cell_t N_KvLoadFromString(IPluginContext* pCtx, const cell_t* pParams)
        {
            KvObj* kv = KvOf(pCtx, pParams[1]);
            if (!kv)
                return 0;
            kv->stack.clear();
            return kv->root->LoadFromString(LocalString(pCtx, pParams[2]), pParams[0] >= 3 && pParams[3]);
        }

        cell_t N_KvSaveToFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            return cur && cur->SaveToFile(LocalString(pCtx, pParams[2]), pParams[0] >= 3 && pParams[3]);
        }

        cell_t N_KvSaveToString(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            if (!cur)
                return 0;
            const std::string text = cur->ToText(pParams[0] >= 4 && pParams[4]);
            ToBuffer(pCtx, pParams[2], pParams[3], text.c_str());
            return static_cast<cell_t>(text.size());
        }

        cell_t N_KvGetSectionName(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            if (cur)
                ToBuffer(pCtx, pParams[2], pParams[3], cur->GetName());
            return 0;
        }

        cell_t N_KvSetSectionName(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (files::KeyValues* cur = CurOf(pCtx, pParams[1]))
                cur->SetName(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_KvJumpToKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            KvObj* kv = KvOf(pCtx, pParams[1]);
            if (!kv)
                return 0;
            const char* key = LocalString(pCtx, pParams[2]);
            const bool create = pParams[0] >= 3 && pParams[3];

            // Every key of the path goes on the stack, so GoBack walks it back.
            files::KeyValues* node = kv->Cur();
            std::vector<files::KeyValues*> path;
            std::string rest = key;
            while (!rest.empty())
            {
                const size_t slash = rest.find('/');
                const std::string part = rest.substr(0, slash);
                files::KeyValues* next = node->Child(part);
                if (!next)
                {
                    if (!create)
                        return 0;
                    next = node->AddChild(part);
                }
                path.push_back(node = next);
                rest = slash == std::string::npos ? std::string() : rest.substr(slash + 1);
            }
            kv->stack.insert(kv->stack.end(), path.begin(), path.end());
            return 1;
        }

        cell_t N_KvGotoFirstSubKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            KvObj* kv = KvOf(pCtx, pParams[1]);
            if (!kv)
                return 0;
            const bool keysOnly = pParams[0] < 2 || pParams[2];
            auto* next = static_cast<files::KeyValues*>(keysOnly ? kv->Cur()->GetFirstTrueSubKey() : kv->Cur()->GetFirstSubKey());
            if (!next)
                return 0;
            kv->stack.push_back(next);
            return 1;
        }

        cell_t N_KvGotoNextKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            KvObj* kv = KvOf(pCtx, pParams[1]);
            if (!kv || kv->stack.empty())
                return 0;
            const bool keysOnly = pParams[0] < 2 || pParams[2];
            auto* next = static_cast<files::KeyValues*>(keysOnly ? kv->Cur()->GetNextTrueSubKey() : kv->Cur()->GetNextKey());
            if (!next)
                return 0;
            kv->stack.back() = next;
            return 1;
        }

        cell_t N_KvGoBack(IPluginContext* pCtx, const cell_t* pParams)
        {
            KvObj* kv = KvOf(pCtx, pParams[1]);
            if (!kv || kv->stack.empty())
                return 0;
            kv->stack.pop_back();
            return 1;
        }

        cell_t N_KvRewind(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (KvObj* kv = KvOf(pCtx, pParams[1]))
                kv->stack.clear();
            return 0;
        }

        cell_t N_KvNodesInStack(IPluginContext* pCtx, const cell_t* pParams)
        {
            KvObj* kv = KvOf(pCtx, pParams[1]);
            return kv ? static_cast<cell_t>(kv->stack.size()) : 0;
        }

        cell_t N_KvGetDataType(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            return cur ? cur->GetDataType(LocalString(pCtx, pParams[2])) : 0;
        }

        // GetString(key, buffer, maxlen, defvalue)
        cell_t N_KvGetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            if (!cur)
                return 0;
            const std::string def = pParams[0] >= 5 ? LocalString(pCtx, pParams[5]) : "";
            return ToBuffer(pCtx, pParams[3], pParams[4], cur->GetString(LocalString(pCtx, pParams[2]), def.c_str()));
        }

        cell_t N_KvGetNum(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            return cur ? cur->GetInt(LocalString(pCtx, pParams[2]), pParams[0] >= 3 ? pParams[3] : 0) : 0;
        }

        cell_t N_KvGetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            const float def = pParams[0] >= 3 ? sp_ctof(pParams[3]) : 0.0f;
            return sp_ftoc(cur ? cur->GetFloat(LocalString(pCtx, pParams[2]), def) : def);
        }

        // GetUInt64(key, buffer, maxlen, defvalue)
        cell_t N_KvGetUInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            if (!cur)
                return 0;
            const uint64_t def = pParams[0] >= 5 ? std::strtoull(LocalString(pCtx, pParams[5]), nullptr, 10) : 0;
            const std::string text = std::to_string(cur->GetUint64(LocalString(pCtx, pParams[2]), def));
            return ToBuffer(pCtx, pParams[3], pParams[4], text.c_str());
        }

        cell_t N_KvGetColor(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            if (!cur)
                return 0;
            const uint32_t rgba = cur->GetColor(LocalString(pCtx, pParams[2]), 0);
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[3], &out);
            for (int i = 0; i < 4; i++)
                out[i] = static_cast<cell_t>((rgba >> (8 * i)) & 0xFF);
            return 0;
        }

        cell_t N_KvSetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (files::KeyValues* cur = CurOf(pCtx, pParams[1]))
                cur->SetString(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]));
            return 0;
        }

        cell_t N_KvSetNum(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (files::KeyValues* cur = CurOf(pCtx, pParams[1]))
                cur->SetInt(LocalString(pCtx, pParams[2]), pParams[3]);
            return 0;
        }

        cell_t N_KvSetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (files::KeyValues* cur = CurOf(pCtx, pParams[1]))
                cur->SetFloat(LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]));
            return 0;
        }

        cell_t N_KvSetUInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (files::KeyValues* cur = CurOf(pCtx, pParams[1]))
                cur->SetUint64(LocalString(pCtx, pParams[2]), std::strtoull(LocalString(pCtx, pParams[3]), nullptr, 10));
            return 0;
        }

        cell_t N_KvSetColor(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            if (!cur)
                return 0;
            cell_t* in;
            pCtx->LocalToPhysAddr(pParams[3], &in);
            uint32_t rgba = 0;
            for (int i = 0; i < 4; i++)
                rgba |= static_cast<uint32_t>(in[i] & 0xFF) << (8 * i);
            cur->SetColor(LocalString(pCtx, pParams[2]), rgba);
            return 0;
        }

        cell_t N_KvDeleteKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            const char* key = LocalString(pCtx, pParams[2]);
            // "" would be the cursor itself: that is DeleteThis.
            return cur && *key && cur->RemoveKey(key);
        }

        cell_t N_KvDeleteThis(IPluginContext* pCtx, const cell_t* pParams)
        {
            KvObj* kv = KvOf(pCtx, pParams[1]);
            if (!kv || kv->stack.empty())
                return 0;
            files::KeyValues* node = kv->stack.back();
            kv->stack.pop_back();
            return kv->Cur()->RemoveChild(node);
        }

        cell_t N_KvImport(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            files::KeyValues* from = cur ? CurOf(pCtx, pParams[2]) : nullptr;
            if (from && from != cur)
            {
                // Through a copy: from may be under cur in the same tree.
                files::KeyValues copy;
                copy.CopyFrom(*from);
                cur->CopyFrom(copy);
            }
            return 0;
        }

        cell_t N_KvMerge(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            files::KeyValues* from = cur ? CurOf(pCtx, pParams[2]) : nullptr;
            if (from && from != cur)
            {
                files::KeyValues copy;
                copy.CopyFrom(*from);
                cur->Merge(&copy);
            }
            return 0;
        }

        cell_t N_KvClone(IPluginContext* pCtx, const cell_t* pParams)
        {
            files::KeyValues* cur = CurOf(pCtx, pParams[1]);
            return cur ? NewKv(pCtx, static_cast<files::KeyValues*>(cur->Clone())) : 0;
        }

        // ---- Source2ModKvParser ---------------------------------------------------------

        struct ParserObj : HandleObject
        {
            IPluginFunction* onStart = nullptr;
            IPluginFunction* onEnter = nullptr;
            IPluginFunction* onKeyValue = nullptr;
            IPluginFunction* onLeave = nullptr;
            IPluginFunction* onRawLine = nullptr;
            IPluginFunction* onEnd = nullptr;
        };

        HandleType ParserType()
        {
            static const HandleType t = Handles().CreateType("Source2ModKvParser", [](void* p) { delete static_cast<ParserObj*>(p); });
            return t;
        }

        ParserObj* ParserOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<ParserObj*>(ReadHandle(pCtx, iHandle, ParserType()));
        }

        /// Calls the script's callbacks; a failed call stops the read like HALT_FAIL.
        class ScriptListener final : public ISource2ModKvListener
        {
        public:
            ScriptListener(ParserObj* pParser, cell_t iHandle) : m_parser(pParser), m_handle(iHandle) {}

            void OnStart() override
            {
                if (!m_parser->onStart)
                    return;
                sp::CallArgs args;
                args.PushCell(m_handle);
                Invoke(m_parser->onStart, args);
            }

            ESource2ModKvParseResult OnEnterSection(const char* pszName, bool bQuoted) override
            {
                if (!m_parser->onEnter)
                    return SOURCE2MOD_KVPARSE_CONTINUE;
                sp::CallArgs args;
                args.PushCell(m_handle);
                args.PushString(pszName);
                args.PushCell(bQuoted);
                return Call(m_parser->onEnter, args);
            }

            ESource2ModKvParseResult OnKeyValue(const char* pszKey, const char* pszValue, bool bKeyQuoted, bool bValueQuoted) override
            {
                if (!m_parser->onKeyValue)
                    return SOURCE2MOD_KVPARSE_CONTINUE;
                sp::CallArgs args;
                args.PushCell(m_handle);
                args.PushString(pszKey);
                args.PushString(pszValue);
                args.PushCell(bKeyQuoted);
                args.PushCell(bValueQuoted);
                return Call(m_parser->onKeyValue, args);
            }

            ESource2ModKvParseResult OnLeaveSection() override
            {
                if (!m_parser->onLeave)
                    return SOURCE2MOD_KVPARSE_CONTINUE;
                sp::CallArgs args;
                args.PushCell(m_handle);
                return Call(m_parser->onLeave, args);
            }

            ESource2ModKvParseResult OnRawLine(const char* pszLine, int iLineNumber) override
            {
                if (!m_parser->onRawLine)
                    return SOURCE2MOD_KVPARSE_CONTINUE;
                sp::CallArgs args;
                args.PushCell(m_handle);
                args.PushString(pszLine);
                args.PushCell(iLineNumber);
                return Call(m_parser->onRawLine, args);
            }

            void OnEnd(bool bHalted, bool bFailed) override
            {
                if (!m_parser->onEnd)
                    return;
                sp::CallArgs args;
                args.PushCell(m_handle);
                args.PushCell(bHalted);
                args.PushCell(bFailed);
                Invoke(m_parser->onEnd, args);
            }

        private:
            static ESource2ModKvParseResult Call(IPluginFunction* pFn, const sp::CallArgs& args)
            {
                cell_t result = SOURCE2MOD_KVPARSE_CONTINUE;
                if (!Invoke(pFn, args, &result))
                    return SOURCE2MOD_KVPARSE_HALT_FAIL;
                return static_cast<ESource2ModKvParseResult>(result);
            }

            ParserObj* m_parser;
            cell_t m_handle;
        };

        cell_t N_ParserNew(IPluginContext* pCtx, const cell_t*)
        {
            auto* obj = new ParserObj();
            const cell_t h = Handles().Create(ParserType(), obj, CallerId(pCtx));
            if (!h)
                delete obj;
            return h;
        }

        IPluginFunction* FunctionOrNull(IPluginContext* pCtx, cell_t iId)
        {
            // An unset typedef'd function is -1 (INVALID_FUNCTION) or 0.
            return (iId == -1 || iId == 0) ? nullptr : pCtx->GetFunctionById(static_cast<funcid_t>(iId));
        }

        template <IPluginFunction* ParserObj::*Field>
        cell_t N_ParserSet(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ParserObj* p = ParserOf(pCtx, pParams[1]))
                p->*Field = FunctionOrNull(pCtx, pParams[2]);
            return 0;
        }

        cell_t ParseWith(IPluginContext* pCtx, const cell_t* pParams, bool bFile)
        {
            ParserObj* p = ParserOf(pCtx, pParams[1]);
            if (!p)
                return SOURCE2MOD_KVERROR_STREAM_ERROR;
            ScriptListener listener(p, pParams[1]);
            int line = 0, col = 0;
            const bool escapes = pParams[0] < 5 || pParams[5];
            const char* source = LocalString(pCtx, pParams[2]);
            // The text is copied: a callback may change the script's buffer.
            const std::string text = source;
            const ESource2ModKvError err = bFile ? Files().ParseKeyValuesFile(text.c_str(), &listener, &line, &col, escapes)
                                                : Files().ParseKeyValues(text.c_str(), &listener, &line, &col, escapes);
            cell_t* out;
            if (pParams[0] >= 3 && pCtx->LocalToPhysAddr(pParams[3], &out) == SP_ERROR_NONE)
                *out = line;
            if (pParams[0] >= 4 && pCtx->LocalToPhysAddr(pParams[4], &out) == SP_ERROR_NONE)
                *out = col;
            return err;
        }

        cell_t N_ParserParseFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ParseWith(pCtx, pParams, true);
        }

        cell_t N_ParserParseString(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ParseWith(pCtx, pParams, false);
        }

        cell_t N_ParserGetErrorString(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], Files().KvErrorString(static_cast<ESource2ModKvError>(pParams[1])));
        }

        // ExistsInGame(path, pathId): through the engine's file system, VPKs and search paths included.
        cell_t N_ExistsInGame(IPluginContext* pCtx, const cell_t* pParams)
        {
            return g_pFullFileSystem && g_pFullFileSystem->FileExists(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
        }

        const sp_nativeinfo_t g_fileNatives[] = {
            { "Source2ModFiles.ResolvePath", N_ResolvePath },
            { "Source2ModFiles.FileExists", N_FileExists },
            { "Source2ModFiles.ExistsInGame", N_ExistsInGame },
            { "Source2ModFiles.DirExists", N_DirExists },
            { "Source2ModFiles.FileSize", N_FileSize },
            { "Source2ModFiles.FileTime", N_FileTime },
            { "Source2ModFiles.ReadFile", N_ReadFile },
            { "Source2ModFiles.WriteFile", N_WriteFile },
            { "Source2ModFiles.DeleteFile", N_DeleteFile },
            { "Source2ModFiles.RenameFile", N_RenameFile },
            { "Source2ModFiles.CreateDirectory", N_CreateDirectory },
            { "Source2ModFiles.RemoveDirectory", N_RemoveDirectory },
            { "Source2ModFiles.ListDirectory", N_ListDirectory },
            { "Source2ModFile.Open", N_FileOpen },
            { "Source2ModFile.ReadLine", N_FileReadLine },
            { "Source2ModFile.WriteString", N_FileWriteString },
            { "Source2ModFile.WriteLine", N_FileWriteLine },
            { "Source2ModFile.EndOfFile", N_FileEndOfFile },
            { "Source2ModFile.Seek", N_FileSeek },
            { "Source2ModFile.Position", N_FilePosition },
            { "Source2ModFile.Flush", N_FileFlush },
            { "Source2ModFile.Read", N_FileRead },
            { "Source2ModFile.Write", N_FileWrite },
            { "Source2ModFile.ReadInt8", N_FileReadInt<1> },
            { "Source2ModFile.ReadInt16", N_FileReadInt<2> },
            { "Source2ModFile.ReadInt32", N_FileReadInt<4> },
            { "Source2ModFile.WriteInt8", N_FileWriteInt<1> },
            { "Source2ModFile.WriteInt16", N_FileWriteInt<2> },
            { "Source2ModFile.WriteInt32", N_FileWriteInt<4> },
            { "Source2ModKeyValues.Source2ModKeyValues", N_KvNew },
            { "Source2ModKeyValues.LoadFromFile", N_KvLoadFromFile },
            { "Source2ModKeyValues.LoadFromString", N_KvLoadFromString },
            { "Source2ModKeyValues.SaveToFile", N_KvSaveToFile },
            { "Source2ModKeyValues.SaveToString", N_KvSaveToString },
            { "Source2ModKeyValues.GetSectionName", N_KvGetSectionName },
            { "Source2ModKeyValues.SetSectionName", N_KvSetSectionName },
            { "Source2ModKeyValues.JumpToKey", N_KvJumpToKey },
            { "Source2ModKeyValues.GotoFirstSubKey", N_KvGotoFirstSubKey },
            { "Source2ModKeyValues.GotoNextKey", N_KvGotoNextKey },
            { "Source2ModKeyValues.GoBack", N_KvGoBack },
            { "Source2ModKeyValues.Rewind", N_KvRewind },
            { "Source2ModKeyValues.NodesInStack", N_KvNodesInStack },
            { "Source2ModKeyValues.GetDataType", N_KvGetDataType },
            { "Source2ModKeyValues.GetString", N_KvGetString },
            { "Source2ModKeyValues.GetNum", N_KvGetNum },
            { "Source2ModKeyValues.GetFloat", N_KvGetFloat },
            { "Source2ModKeyValues.GetUInt64", N_KvGetUInt64 },
            { "Source2ModKeyValues.GetColor", N_KvGetColor },
            { "Source2ModKeyValues.SetString", N_KvSetString },
            { "Source2ModKeyValues.SetNum", N_KvSetNum },
            { "Source2ModKeyValues.SetFloat", N_KvSetFloat },
            { "Source2ModKeyValues.SetUInt64", N_KvSetUInt64 },
            { "Source2ModKeyValues.SetColor", N_KvSetColor },
            { "Source2ModKeyValues.DeleteKey", N_KvDeleteKey },
            { "Source2ModKeyValues.DeleteThis", N_KvDeleteThis },
            { "Source2ModKeyValues.Import", N_KvImport },
            { "Source2ModKeyValues.Merge", N_KvMerge },
            { "Source2ModKeyValues.Clone", N_KvClone },
            { "Source2ModKvParser.Source2ModKvParser", N_ParserNew },
            { "Source2ModKvParser.OnStart.set", N_ParserSet<&ParserObj::onStart> },
            { "Source2ModKvParser.OnEnterSection.set", N_ParserSet<&ParserObj::onEnter> },
            { "Source2ModKvParser.OnKeyValue.set", N_ParserSet<&ParserObj::onKeyValue> },
            { "Source2ModKvParser.OnLeaveSection.set", N_ParserSet<&ParserObj::onLeave> },
            { "Source2ModKvParser.OnRawLine.set", N_ParserSet<&ParserObj::onRawLine> },
            { "Source2ModKvParser.OnEnd.set", N_ParserSet<&ParserObj::onEnd> },
            { "Source2ModKvParser.ParseFile", N_ParserParseFile },
            { "Source2ModKvParser.ParseString", N_ParserParseString },
            { "Source2ModKvParser.GetErrorString", N_ParserGetErrorString },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetFileNatives()
    {
        return g_fileNatives;
    }
}
