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
 * Files and KeyValues (see files.h).
 */
#include "core/data/files.h"

#include "core/data/paths.h"
#include "core/data/smc.h"
#include "utils/format.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

namespace fs = std::filesystem;

namespace files
{
    FilesManager filesManager;

    namespace
    {
        fs::path Resolve(const char* pszPath)
        {
            fs::path p(pszPath ? pszPath : "");
            if (p.is_absolute())
                return p;
            return fs::path(paths::pathsManager.GameDirectory()) / p;
        }

        std::string Quote(const std::string& s, bool bEscapes)
        {
            if (!bEscapes)
                return "\"" + s + "\"";
            std::string out = "\"";
            for (char c : s)
            {
                switch (c)
                {
                case '\n': out += "\\n"; break;
                case '\t': out += "\\t"; break;
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                default: out += c; break;
                }
            }
            return out + "\"";
        }

        /// SMC events into a tree: the first section becomes `target`.
        class TreeReader : public smc::Listener
        {
        public:
            explicit TreeReader(KeyValues* pTarget) : m_target(pTarget) {}

            smc::Result EnterSection(const char* pszName, bool) override
            {
                if (m_stack.empty())
                {
                    if (m_done)
                        return smc::Result::Continue;
                    m_target->SetName(pszName);
                    m_stack.push_back(m_target);
                    return smc::Result::Continue;
                }
                m_stack.push_back(m_stack.back()->AddChild(pszName));
                return smc::Result::Continue;
            }

            smc::Result KeyValue(const char* pszKey, const char* pszValue, bool, bool) override
            {
                if (!m_stack.empty())
                    m_stack.back()->AddChild(pszKey)->SetString(nullptr, pszValue);
                return smc::Result::Continue;
            }

            smc::Result LeaveSection() override
            {
                if (!m_stack.empty())
                {
                    m_stack.pop_back();
                    if (m_stack.empty())
                        m_done = true;
                }
                return smc::Result::Continue;
            }

            bool Found() const { return m_done; }

        private:
            KeyValues* m_target;
            std::vector<KeyValues*> m_stack;
            bool m_done = false;
        };

        /// ISource2ModKvListener behind the SMC reader.
        class ListenerBridge : public smc::Listener
        {
        public:
            explicit ListenerBridge(ISource2ModKvListener* l) : m_l(l) {}
            void Start() override { m_l->OnStart(); }
            smc::Result EnterSection(const char* pszName, bool bQuoted) override { return R(m_l->OnEnterSection(pszName, bQuoted)); }
            smc::Result KeyValue(const char* k, const char* v, bool bKq, bool bVq) override { return R(m_l->OnKeyValue(k, v, bKq, bVq)); }
            smc::Result LeaveSection() override { return R(m_l->OnLeaveSection()); }
            smc::Result RawLine(const char* pszLine, int n) override { return R(m_l->OnRawLine(pszLine, n)); }
            void End(bool bHalted, bool bFailed) override { m_l->OnEnd(bHalted, bFailed); }

        private:
            static smc::Result R(ESource2ModKvParseResult r) { return static_cast<smc::Result>(r); }
            ISource2ModKvListener* m_l;
        };
    }

    // ---- KeyValues ------------------------------------------------------------------

    KeyValues* KeyValues::Child(const std::string& strName) const
    {
        for (const auto& c : m_children)
            if (strcasecmp(c->m_name.c_str(), strName.c_str()) == 0)
                return c.get();
        return nullptr;
    }

    KeyValues* KeyValues::AddChild(const std::string& strName)
    {
        // A value that gets a subkey becomes a section.
        m_type = SOURCE2MOD_KV_NONE;
        m_children.push_back(std::make_unique<KeyValues>());
        KeyValues* c = m_children.back().get();
        c->m_name = strName;
        c->m_parent = this;
        return c;
    }

    bool KeyValues::RemoveChild(KeyValues* pChild)
    {
        for (auto it = m_children.begin(); it != m_children.end(); ++it)
        {
            if (it->get() == pChild)
            {
                m_children.erase(it);
                return true;
            }
        }
        return false;
    }

    ISource2ModKeyValues* KeyValues::FindKey(const char* pszKey, bool bCreate)
    {
        if (!pszKey || !*pszKey)
            return this;
        KeyValues* node = this;
        const char* p = pszKey;
        while (true)
        {
            const char* slash = std::strchr(p, '/');
            const std::string part = slash ? std::string(p, slash) : std::string(p);
            KeyValues* next = node->Child(part);
            if (!next)
            {
                if (!bCreate)
                    return nullptr;
                next = node->AddChild(part);
            }
            node = next;
            if (!slash)
                return node;
            p = slash + 1;
        }
    }

    KeyValues* KeyValues::First(bool bSections, bool bValues) const
    {
        for (const auto& c : m_children)
            if ((bSections && c->IsSection()) || (bValues && !c->IsSection()))
                return c.get();
        return nullptr;
    }

    KeyValues* KeyValues::Next(bool bSections, bool bValues) const
    {
        if (!m_parent)
            return nullptr;
        bool passed = false;
        for (const auto& c : m_parent->m_children)
        {
            if (!passed)
            {
                passed = c.get() == this;
                continue;
            }
            if ((bSections && c->IsSection()) || (bValues && !c->IsSection()))
                return c.get();
        }
        return nullptr;
    }

    ISource2ModKeyValues* KeyValues::GetFirstSubKey() { return First(true, true); }
    ISource2ModKeyValues* KeyValues::GetNextKey() { return Next(true, true); }
    ISource2ModKeyValues* KeyValues::GetFirstTrueSubKey() { return First(true, false); }
    ISource2ModKeyValues* KeyValues::GetNextTrueSubKey() { return Next(true, false); }
    ISource2ModKeyValues* KeyValues::GetFirstValue() { return First(false, true); }
    ISource2ModKeyValues* KeyValues::GetNextValue() { return Next(false, true); }

    ESource2ModKvType KeyValues::GetDataType(const char* pszKey)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey));
        return n ? n->m_type : SOURCE2MOD_KV_NONE;
    }

    const char* KeyValues::GetString(const char* pszKey, const char* pszDef)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey));
        if (!n || n->IsSection())
            return pszDef;
        char buf[64];
        switch (n->m_type)
        {
        case SOURCE2MOD_KV_STRING: return n->m_string.c_str();
        case SOURCE2MOD_KV_INT: utils::Format(buf, sizeof(buf), "%d", static_cast<int>(n->m_int)); break;
        case SOURCE2MOD_KV_FLOAT: utils::Format(buf, sizeof(buf), "%f", n->m_float); break;
        case SOURCE2MOD_KV_UINT64: utils::Format(buf, sizeof(buf), "%" PRIu64, static_cast<uint64_t>(n->m_int)); break;
        case SOURCE2MOD_KV_COLOR:
            utils::Format(buf, sizeof(buf), "%d %d %d %d", static_cast<int>(n->m_int & 0xFF), static_cast<int>((n->m_int >> 8) & 0xFF),
                     static_cast<int>((n->m_int >> 16) & 0xFF), static_cast<int>((n->m_int >> 24) & 0xFF));
            break;
        default: return pszDef;
        }
        n->m_text = buf;
        return n->m_text.c_str();
    }

    int KeyValues::GetInt(const char* pszKey, int nDef)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey));
        if (!n || n->IsSection())
            return nDef;
        switch (n->m_type)
        {
        case SOURCE2MOD_KV_STRING: return std::atoi(n->m_string.c_str());
        case SOURCE2MOD_KV_FLOAT: return static_cast<int>(n->m_float);
        default: return static_cast<int>(n->m_int);
        }
    }

    float KeyValues::GetFloat(const char* pszKey, float flDef)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey));
        if (!n || n->IsSection())
            return flDef;
        switch (n->m_type)
        {
        case SOURCE2MOD_KV_STRING: return static_cast<float>(std::atof(n->m_string.c_str()));
        case SOURCE2MOD_KV_FLOAT: return n->m_float;
        default: return static_cast<float>(n->m_int);
        }
    }

    uint64_t KeyValues::GetUint64(const char* pszKey, uint64_t nDef)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey));
        if (!n || n->IsSection())
            return nDef;
        switch (n->m_type)
        {
        case SOURCE2MOD_KV_STRING: return std::strtoull(n->m_string.c_str(), nullptr, 10);
        case SOURCE2MOD_KV_FLOAT: return static_cast<uint64_t>(n->m_float);
        default: return static_cast<uint64_t>(n->m_int);
        }
    }

    uint32_t KeyValues::GetColor(const char* pszKey, uint32_t nDef)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey));
        if (!n || n->IsSection())
            return nDef;
        if (n->m_type == SOURCE2MOD_KV_STRING)
        {
            int r = 0, g = 0, b = 0, a = 0;
            if (std::sscanf(n->m_string.c_str(), "%d %d %d %d", &r, &g, &b, &a) < 3)
                return nDef;
            return (r & 0xFF) | ((g & 0xFF) << 8) | ((b & 0xFF) << 16) | (static_cast<uint32_t>(a & 0xFF) << 24);
        }
        return static_cast<uint32_t>(n->m_int);
    }

    void KeyValues::SetValue(ESource2ModKvType eType)
    {
        m_children.clear();
        m_type = eType;
    }

    void KeyValues::SetString(const char* pszKey, const char* pszValue)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey, true));
        n->SetValue(SOURCE2MOD_KV_STRING);
        n->m_string = pszValue ? pszValue : "";
    }

    void KeyValues::SetInt(const char* pszKey, int nValue)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey, true));
        n->SetValue(SOURCE2MOD_KV_INT);
        n->m_int = nValue;
    }

    void KeyValues::SetFloat(const char* pszKey, float flValue)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey, true));
        n->SetValue(SOURCE2MOD_KV_FLOAT);
        n->m_float = flValue;
    }

    void KeyValues::SetUint64(const char* pszKey, uint64_t nValue)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey, true));
        n->SetValue(SOURCE2MOD_KV_UINT64);
        n->m_int = static_cast<int64_t>(nValue);
    }

    void KeyValues::SetColor(const char* pszKey, uint32_t nRgba)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey, true));
        n->SetValue(SOURCE2MOD_KV_COLOR);
        n->m_int = nRgba;
    }

    bool KeyValues::RemoveKey(const char* pszKey)
    {
        auto* n = static_cast<KeyValues*>(FindKey(pszKey));
        return n && n != this && n->m_parent && n->m_parent->RemoveChild(n);
    }

    void KeyValues::CopyFrom(const KeyValues& other)
    {
        m_type = other.m_type;
        m_string = other.m_string;
        m_int = other.m_int;
        m_float = other.m_float;
        m_children.clear();
        for (const auto& c : other.m_children)
        {
            auto copy = std::make_unique<KeyValues>();
            copy->m_name = c->m_name;
            copy->m_parent = this;
            copy->CopyFrom(*c);
            m_children.push_back(std::move(copy));
        }
    }

    void KeyValues::CopySubkeys(ISource2ModKeyValues* pFrom)
    {
        auto* src = static_cast<KeyValues*>(pFrom);
        if (!src || src == this)
            return;
        for (const auto& c : src->m_children)
            AddChild(c->m_name)->CopyFrom(*c);
    }

    void KeyValues::Merge(ISource2ModKeyValues* pFrom)
    {
        auto* src = static_cast<KeyValues*>(pFrom);
        if (!src || src == this)
            return;
        for (const auto& c : src->m_children)
        {
            KeyValues* slot = Child(c->m_name);
            if (!slot)
                slot = AddChild(c->m_name);
            slot->CopyFrom(*c);
        }
    }

    ISource2ModKeyValues* KeyValues::Clone()
    {
        auto* copy = new KeyValues();
        copy->m_name = m_name;
        copy->CopyFrom(*this);
        return copy;
    }

    bool KeyValues::LoadFromFile(const char* pszPath, bool bEscapes)
    {
        KeyValues loaded;
        TreeReader reader(&loaded);
        if (smc::ParseFile(Resolve(pszPath).string().c_str(), reader, nullptr, bEscapes) != smc::Error::Okay || !reader.Found())
            return false;
        m_name = loaded.m_name;
        CopyFrom(loaded);
        return true;
    }

    bool KeyValues::LoadFromString(const char* pszText, bool bEscapes)
    {
        KeyValues loaded;
        TreeReader reader(&loaded);
        if (smc::ParseString(pszText ? pszText : "", reader, nullptr, bEscapes) != smc::Error::Okay || !reader.Found())
            return false;
        m_name = loaded.m_name;
        CopyFrom(loaded);
        return true;
    }

    void KeyValues::Write(std::string& strOut, int nDepth, bool bEscapes) const
    {
        const std::string tabs(nDepth, '\t');
        if (IsSection())
        {
            strOut += tabs + Quote(m_name, bEscapes) + "\n" + tabs + "{\n";
            for (const auto& c : m_children)
                c->Write(strOut, nDepth + 1, bEscapes);
            strOut += tabs + "}\n";
        }
        else
            strOut += tabs + Quote(m_name, bEscapes) + "\t\t" + Quote(const_cast<KeyValues*>(this)->GetString(), bEscapes) + "\n";
    }

    std::string KeyValues::ToText(bool bEscapes) const
    {
        std::string out;
        Write(out, 0, bEscapes);
        return out;
    }

    bool KeyValues::SaveToFile(const char* pszPath, bool bEscapes)
    {
        const std::string text = ToText(bEscapes);
        return filesManager.WriteFile(pszPath, text.data(), text.size());
    }

    size_t KeyValues::SaveToString(char* pszBuffer, size_t nMaxlen, bool bEscapes)
    {
        const std::string text = ToText(bEscapes);
        if (pszBuffer && nMaxlen)
        {
            const size_t n = std::min(text.size(), nMaxlen - 1);
            std::memcpy(pszBuffer, text.data(), n);
            pszBuffer[n] = '\0';
        }
        return text.size();
    }

    void KeyValues::Release()
    {
        if (!m_parent)
            delete this;
    }

    // ---- files ----------------------------------------------------------------------

    std::string FilesManager::ResolvePath(const char* pszPath)
    {
        return Resolve(pszPath).string();
    }

    bool FilesManager::FileExists(const char* pszPath)
    {
        std::error_code ec;
        return fs::is_regular_file(Resolve(pszPath), ec);
    }

    bool FilesManager::DirExists(const char* pszPath)
    {
        std::error_code ec;
        return fs::is_directory(Resolve(pszPath), ec);
    }

    int64_t FilesManager::FileSize(const char* pszPath)
    {
        std::error_code ec;
        const auto size = fs::file_size(Resolve(pszPath), ec);
        return ec ? -1 : static_cast<int64_t>(size);
    }

    int64_t FilesManager::FileTime(const char* pszPath)
    {
        std::error_code ec;
        const auto t = fs::last_write_time(Resolve(pszPath), ec);
        if (ec)
            return -1;
        // file_clock -> system_clock (C++20 clock_cast is not everywhere yet).
        const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
        return std::chrono::duration_cast<std::chrono::seconds>(sys.time_since_epoch()).count();
    }

    bool FilesManager::ReadFile(const char* pszPath, std::string& strContents)
    {
        std::ifstream in(Resolve(pszPath), std::ios::binary);
        if (!in)
            return false;
        std::ostringstream ss;
        ss << in.rdbuf();
        strContents = ss.str();
        return true;
    }

    bool FilesManager::WriteFile(const char* pszPath, const void* pData, size_t nSize, bool bAppend)
    {
        const fs::path p = Resolve(pszPath);
        std::error_code ec;
        if (p.has_parent_path())
            fs::create_directories(p.parent_path(), ec);
        std::ofstream out(p, std::ios::binary | (bAppend ? std::ios::app : std::ios::trunc));
        if (!out)
            return false;
        out.write(static_cast<const char*>(pData), static_cast<std::streamsize>(nSize));
        return out.good();
    }

    bool FilesManager::DeleteFile(const char* pszPath)
    {
        std::error_code ec;
        const fs::path p = Resolve(pszPath);
        return fs::is_regular_file(p, ec) && fs::remove(p, ec);
    }

    bool FilesManager::RenameFile(const char* pszFrom, const char* pszTo)
    {
        std::error_code ec;
        fs::rename(Resolve(pszFrom), Resolve(pszTo), ec);
        return !ec;
    }

    bool FilesManager::CreateDirectory(const char* pszPath)
    {
        std::error_code ec;
        const fs::path p = Resolve(pszPath);
        fs::create_directories(p, ec);
        return fs::is_directory(p, ec);
    }

    bool FilesManager::RemoveDirectory(const char* pszPath)
    {
        std::error_code ec;
        const fs::path p = Resolve(pszPath);
        return fs::is_directory(p, ec) && fs::remove(p, ec);
    }

    bool FilesManager::ListDirectory(const char* pszPath, Source2ModDirCallback callback)
    {
        std::error_code ec;
        fs::directory_iterator it(Resolve(pszPath), ec);
        if (ec)
            return false;
        for (const auto& entry : it)
        {
            std::error_code e2;
            if (callback && !callback(entry.path().filename().string().c_str(), entry.is_directory(e2)))
                break;
        }
        return true;
    }

    ISource2ModKeyValues* FilesManager::CreateKeyValues(const char* pszName)
    {
        auto* kv = new KeyValues();
        kv->SetName(pszName);
        return kv;
    }

    ESource2ModKvError FilesManager::ParseKeyValues(const char* pszText, ISource2ModKvListener* pListener, int* pLine, int* pCol, bool bEscapes)
    {
        if (!pListener)
            return SOURCE2MOD_KVERROR_CUSTOM;
        ListenerBridge bridge(pListener);
        smc::States states;
        const smc::Error err = smc::ParseString(pszText ? pszText : "", bridge, &states, bEscapes);
        if (pLine)
            *pLine = states.line;
        if (pCol)
            *pCol = states.col;
        return static_cast<ESource2ModKvError>(err);
    }

    ESource2ModKvError FilesManager::ParseKeyValuesFile(const char* pszPath, ISource2ModKvListener* pListener, int* pLine, int* pCol, bool bEscapes)
    {
        if (!pListener)
            return SOURCE2MOD_KVERROR_CUSTOM;
        ListenerBridge bridge(pListener);
        smc::States states;
        const smc::Error err = smc::ParseFile(Resolve(pszPath).string().c_str(), bridge, &states, bEscapes);
        if (pLine)
            *pLine = states.line;
        if (pCol)
            *pCol = states.col;
        return static_cast<ESource2ModKvError>(err);
    }

    const char* FilesManager::KvErrorString(ESource2ModKvError eError)
    {
        const char* text = smc::ErrorString(static_cast<smc::Error>(eError));
        return text ? text : "Unknown error";
    }
}
