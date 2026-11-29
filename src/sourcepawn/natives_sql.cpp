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
 * SourcePawn natives for source2mod/mysql.inc on the core's SQL
 * (core/mysql.cpp, core/sqlite.cpp).
 *
 * Connections are made in the core's name and owned by their handle instead:
 * deleting it takes the connection down on the next frame (a callback may be
 * what deletes it), and a callback that comes in after that is dropped.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/data/mysql.h"
#include "core/data/sqlite.h"
#include "core/runtime/scheduler.h"

#include <sp_callable.h>

#include <algorithm>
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

        void WriteInt64(IPluginContext* pCtx, cell_t nAddr, int64_t nValue)
        {
            cell_t* out;
            pCtx->LocalToPhysAddr(nAddr, &out);
            out[0] = static_cast<cell_t>(static_cast<uint32_t>(nValue));
            out[1] = static_cast<cell_t>(static_cast<uint32_t>(static_cast<uint64_t>(nValue) >> 32));
        }

        HandleType FrameType(const char* pszName)
        {
            return Handles().CreateType(pszName, nullptr, 0, false);
        }

        // ---- MySQL --------------------------------------------------------------------

        HandleType QueryType()
        {
            static const HandleType t = FrameType("ISource2ModSQLQuery");
            return t;
        }

        HandleType ResultType()
        {
            static const HandleType t = FrameType("ISource2ModSQLResult");
            return t;
        }

        /// A query lent to a callback, and the result-set handle taken from it.
        struct QueryFrame
        {
            ISource2ModSQLQuery* query = nullptr;
            PluginId owner = 0;
            ISource2ModSQLResult* result = nullptr;
            cell_t resultHandle = 0;
            cell_t handle = 0;

            void Lend()
            {
                handle = query ? Handles().Create(QueryType(), this, owner) : 0;
            }

            void Return()
            {
                if (resultHandle)
                    Handles().Free(resultHandle, 0, true);
                if (handle)
                    Handles().Free(handle, 0, true);
                resultHandle = handle = 0;
            }
        };

        QueryFrame* QueryOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<QueryFrame*>(ReadHandle(pCtx, nHandle, QueryType()));
        }

        ISource2ModSQLResult* ResultOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<ISource2ModSQLResult*>(ReadHandle(pCtx, nHandle, ResultType()));
        }

        struct Conn : HandleObject
        {
            ISource2ModSQLConnection* connection = nullptr;
            std::shared_ptr<bool> alive = std::make_shared<bool>(true);

            ~Conn() override
            {
                *alive = false;
                ISource2ModSQLConnection* c = connection;
                scheduler::schedulerManager.NextFrame(0, [c]()
                {
                    auto& all = mysql::mysqlManager.m_vecMysqlConnections;
                    auto& sqlite = mysql::mysqlManager.m_vecSqliteConnections;
                    if (std::find(all.begin(), all.end(), c) != all.end() ||
                        std::find(sqlite.begin(), sqlite.end(), c) != sqlite.end())
                        c->Destroy();
                });
            }
        };

        struct Serverless : HandleObject
        {
            ISource2ModSQLServerless* serverless = nullptr;
            std::shared_ptr<bool> alive = std::make_shared<bool>(true);

            ~Serverless() override
            {
                *alive = false;
                ISource2ModSQLServerless* s = serverless;
                scheduler::schedulerManager.NextFrame(0, [s]() { s->Destroy(); });
            }
        };

        struct Txn : HandleObject
        {
            Source2ModSQLTransaction txn;
        };

        HandleType ConnType()
        {
            static const HandleType t = Handles().CreateType("ISource2ModSQLConnection", [](void* p) { delete static_cast<Conn*>(p); });
            return t;
        }

        HandleType ServerlessType()
        {
            static const HandleType t = Handles().CreateType("ISource2ModSQLServerless", [](void* p) { delete static_cast<Serverless*>(p); });
            return t;
        }

        HandleType TxnType()
        {
            static const HandleType t = Handles().CreateType("Source2ModSQLTransaction", [](void* p) { delete static_cast<Txn*>(p); });
            return t;
        }

        Conn* ConnOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<Conn*>(ReadHandle(pCtx, nHandle, ConnType()));
        }

        Serverless* ServerlessOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<Serverless*>(ReadHandle(pCtx, nHandle, ServerlessType()));
        }

        Txn* TxnOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<Txn*>(ReadHandle(pCtx, nHandle, TxnType()));
        }

        // Result set natives (lent, valid inside the query callback).
        cell_t N_ResGetRowCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r ? r->GetRowCount() : 0;
        }

        cell_t N_ResGetFieldCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r ? r->GetFieldCount() : 0;
        }

        cell_t N_ResFieldNameToNum(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            if (!r)
                return 0;
            unsigned int column = 0;
            if (!r->FieldNameToNum(LocalString(pCtx, pParams[2]), &column))
                return 0;
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[3], &out);
            *out = static_cast<cell_t>(column);
            return 1;
        }

        bool ColumnOk(IPluginContext* pCtx, ISource2ModSQLResult* r, cell_t nColumn)
        {
            if (nColumn < 0 || nColumn >= r->GetFieldCount())
            {
                pCtx->ThrowNativeError("Invalid column %d (count: %d)", nColumn, r->GetFieldCount());
                return false;
            }
            return true;
        }

        cell_t N_ResFieldNumToName(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && ColumnOk(pCtx, r, pParams[2]) ? ToBuffer(pCtx, pParams[3], pParams[4], r->FieldNumToName(pParams[2])) : 0;
        }

        cell_t N_ResMoreRows(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && r->MoreRows();
        }

        cell_t N_ResFetchRow(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && r->FetchRow() != nullptr;
        }

        cell_t N_ResCurrentRow(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && r->CurrentRow() != nullptr;
        }

        cell_t N_ResRewind(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && r->Rewind();
        }

        /// A column of the current row; false (and a script error) when there is no row or no such column.
        bool CellOk(IPluginContext* pCtx, ISource2ModSQLResult* r, cell_t nColumn)
        {
            if (!ColumnOk(pCtx, r, nColumn))
                return false;
            if (!r->CurrentRow())
            {
                pCtx->ThrowNativeError("No current row (call FetchRow first)");
                return false;
            }
            return true;
        }

        cell_t N_ResGetFieldType(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && ColumnOk(pCtx, r, pParams[2]) ? r->GetFieldType(pParams[2]) : 0;
        }

        cell_t N_ResGetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && CellOk(pCtx, r, pParams[2]) ? ToBuffer(pCtx, pParams[3], pParams[4], r->GetString(pParams[2])) : 0;
        }

        cell_t N_ResGetDataSize(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && CellOk(pCtx, r, pParams[2]) ? static_cast<cell_t>(r->GetDataSize(pParams[2])) : 0;
        }

        cell_t N_ResGetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && CellOk(pCtx, r, pParams[2]) ? sp_ftoc(r->GetFloat(pParams[2])) : 0;
        }

        cell_t N_ResGetInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && CellOk(pCtx, r, pParams[2]) ? r->GetInt(pParams[2]) : 0;
        }

        cell_t N_ResGetInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            if (r && CellOk(pCtx, r, pParams[2]))
                WriteInt64(pCtx, pParams[3], r->GetInt64(pParams[2]));
            return 0;
        }

        cell_t N_ResIsNull(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSQLResult* r = ResultOf(pCtx, pParams[1]);
            return r && CellOk(pCtx, r, pParams[2]) && r->IsNull(pParams[2]);
        }

        // Query natives (lent).
        cell_t N_QueryGetResultSet(IPluginContext* pCtx, const cell_t* pParams)
        {
            QueryFrame* q = QueryOf(pCtx, pParams[1]);
            if (!q)
                return 0;
            ISource2ModSQLResult* r = q->query->GetResultSet();
            if (r != q->result)
            {
                if (q->resultHandle)
                    Handles().Free(q->resultHandle, 0, true);
                q->result = r;
                q->resultHandle = r ? Handles().Create(ResultType(), r, q->owner) : 0;
            }
            return q->resultHandle;
        }

        cell_t N_QueryFetchMoreResults(IPluginContext* pCtx, const cell_t* pParams)
        {
            QueryFrame* q = QueryOf(pCtx, pParams[1]);
            return q && q->query->FetchMoreResults();
        }

        cell_t N_QueryGetInsertId(IPluginContext* pCtx, const cell_t* pParams)
        {
            QueryFrame* q = QueryOf(pCtx, pParams[1]);
            return q ? static_cast<cell_t>(q->query->GetInsertId()) : 0;
        }

        cell_t N_QueryGetAffectedRows(IPluginContext* pCtx, const cell_t* pParams)
        {
            QueryFrame* q = QueryOf(pCtx, pParams[1]);
            return q ? static_cast<cell_t>(q->query->GetAffectedRows()) : 0;
        }

        // Transactions.
        cell_t N_TxnNew(IPluginContext* pCtx, const cell_t*)
        {
            auto* t = new Txn();
            const cell_t h = Handles().Create(TxnType(), t, CallerId(pCtx));
            if (!h)
                delete t;
            return h;
        }

        cell_t N_TxnAddQuery(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (Txn* t = TxnOf(pCtx, pParams[1]))
                t->txn.queries.emplace_back(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_TxnCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            Txn* t = TxnOf(pCtx, pParams[1]);
            return t ? static_cast<cell_t>(t->txn.queries.size()) : 0;
        }

        Source2ModSQLConnectionInfo InfoArgs(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModSQLConnectionInfo info{};
            info.host = LocalString(pCtx, pParams[1]);
            info.user = LocalString(pCtx, pParams[2]);
            info.pass = LocalString(pCtx, pParams[3]);
            info.database = LocalString(pCtx, pParams[4]);
            info.port = pParams[5];
            info.timeout = pParams[6];
            if (pParams[0] >= 7)
                info.driver = pParams[7] == SOURCE2MOD_SQL_DRIVER_SQLITE ? SOURCE2MOD_SQL_DRIVER_SQLITE : SOURCE2MOD_SQL_DRIVER_MYSQL;
            return info;
        }

        cell_t NewConnection(IPluginContext* pCtx, const Source2ModSQLConnectionInfo& info)
        {
            auto* c = new Conn();
            c->connection = mysql::mysqlManager.CreateConnection(0, info);
            const cell_t h = Handles().Create(ConnType(), c, CallerId(pCtx));
            if (!h)
                delete c;
            return h;
        }

        cell_t NewServerless(IPluginContext* pCtx, const Source2ModSQLConnectionInfo& info)
        {
            auto* s = new Serverless();
            s->serverless = mysql::mysqlManager.CreateServerless(0, info);
            const cell_t h = Handles().Create(ServerlessType(), s, CallerId(pCtx));
            if (!h)
                delete s;
            return h;
        }

        // CreateConnection(host, user, pass, database, port, timeout, driver)
        cell_t N_MySQLCreateConnection(IPluginContext* pCtx, const cell_t* pParams)
        {
            return NewConnection(pCtx, InfoArgs(pCtx, pParams));
        }

        cell_t N_MySQLCreateServerless(IPluginContext* pCtx, const cell_t* pParams)
        {
            return NewServerless(pCtx, InfoArgs(pCtx, pParams));
        }

        // CreateNamedConnection(name): configs/databases.json; 0 for a name not there.
        cell_t N_SQLCreateNamedConnection(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModSQLConnectionInfo info{};
            if (!mysql::mysqlManager.GetNamedConnection(LocalString(pCtx, pParams[1]), info))
                return 0;
            return NewConnection(pCtx, info);
        }

        // GetNamedConnection(name, host, hostLen, user, userLen, pass, passLen,
        //                    database, databaseLen, &port, &timeout, &driver)
        cell_t N_SQLGetNamedConnection(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModSQLConnectionInfo info{};
            if (!mysql::mysqlManager.GetNamedConnection(LocalString(pCtx, pParams[1]), info))
                return 0;

            ToBuffer(pCtx, pParams[2], pParams[3], info.host);
            ToBuffer(pCtx, pParams[4], pParams[5], info.user);
            ToBuffer(pCtx, pParams[6], pParams[7], info.pass);
            ToBuffer(pCtx, pParams[8], pParams[9], info.database);

            const cell_t values[] = { info.port, info.timeout, static_cast<cell_t>(info.driver) };
            for (int i = 0; i < 3; i++)
            {
                cell_t* out = nullptr;
                if (pCtx->LocalToPhysAddr(pParams[10 + i], &out) == SP_ERROR_NONE && out)
                    *out = values[i];
            }
            return 1;
        }

        cell_t N_SQLCreateNamedServerless(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModSQLConnectionInfo info{};
            if (!mysql::mysqlManager.GetNamedConnection(LocalString(pCtx, pParams[1]), info))
                return 0;
            return NewServerless(pCtx, info);
        }

        // GetDriver()
        cell_t N_ConnGetDriver(IPluginContext* pCtx, const cell_t* pParams)
        {
            Conn* c = ConnOf(pCtx, pParams[1]);
            return c ? c->connection->GetDriver() : 0;
        }

        // Connect(callback, data)
        cell_t N_ConnConnect(IPluginContext* pCtx, const cell_t* pParams)
        {
            Conn* c = ConnOf(pCtx, pParams[1]);
            IPluginFunction* fn = c ? Function(pCtx, pParams[2]) : nullptr;
            if (!fn)
                return 0;
            const cell_t data = pParams[3];
            c->connection->Connect([fn, data, alive = c->alive](bool bSuccess)
            {
                if (!*alive)
                    return;
                sp::CallArgs args;
                args.PushCell(bSuccess ? 1 : 0);
                args.PushCell(data);
                Invoke(fn, args);
            });
            return 0;
        }

        // Query(query, callback, data)
        cell_t N_ConnQuery(IPluginContext* pCtx, const cell_t* pParams)
        {
            Conn* c = ConnOf(pCtx, pParams[1]);
            IPluginFunction* fn = c ? Function(pCtx, pParams[3]) : nullptr;
            if (!fn)
                return 0;
            const cell_t data = pParams[4];
            const PluginId owner = CallerId(pCtx);
            std::string query = LocalString(pCtx, pParams[2]);
            c->connection->Query(query.data(), [fn, data, owner, alive = c->alive](ISource2ModSQLQuery* pResult)
            {
                if (!*alive)
                    return;
                QueryFrame frame;
                frame.query = pResult;
                frame.owner = owner;
                frame.Lend();
                sp::CallArgs args;
                args.PushCell(frame.handle);
                args.PushCell(data);
                Invoke(fn, args);
                frame.Return();
            });
            return 0;
        }

        // ExecuteTransaction(txn, success, failure, data)
        cell_t N_ConnExecuteTransaction(IPluginContext* pCtx, const cell_t* pParams)
        {
            Conn* c = ConnOf(pCtx, pParams[1]);
            Txn* t = c ? TxnOf(pCtx, pParams[2]) : nullptr;
            IPluginFunction* success = t ? Function(pCtx, pParams[3]) : nullptr;
            IPluginFunction* failure = success ? Function(pCtx, pParams[4]) : nullptr;
            if (!failure)
                return 0;
            const cell_t data = pParams[5];
            const PluginId owner = CallerId(pCtx);
            c->connection->ExecuteTransaction(t->txn,
                [success, data, owner, alive = c->alive](std::vector<ISource2ModSQLQuery*> queries)
                {
                    if (!*alive)
                        return;
                    std::vector<QueryFrame> frames(queries.size());
                    std::vector<cell_t> handles;
                    for (size_t i = 0; i < queries.size(); i++)
                    {
                        frames[i].query = queries[i];
                        frames[i].owner = owner;
                        frames[i].Lend();
                        handles.push_back(frames[i].handle);
                    }
                    const cell_t list = NewCellList(handles, owner);
                    sp::CallArgs args;
                    args.PushCell(list);
                    args.PushCell(data);
                    Invoke(success, args);
                    Handles().Free(list, 0, true);
                    for (QueryFrame& frame : frames)
                        frame.Return();
                },
                [failure, data, alive = c->alive](std::string strError, int nFailIndex)
                {
                    if (!*alive)
                        return;
                    sp::CallArgs args;
                    args.PushString(strError.c_str());
                    args.PushCell(nFailIndex);
                    args.PushCell(data);
                    Invoke(failure, args);
                });
            return 0;
        }

        // Escape(text, buffer, maxlen)
        cell_t N_ConnEscape(IPluginContext* pCtx, const cell_t* pParams)
        {
            Conn* c = ConnOf(pCtx, pParams[1]);
            if (!c)
                return 0;
            // mysql_real_escape_string needs the connection's character set.
            if (c->connection->GetDriver() == SOURCE2MOD_SQL_DRIVER_MYSQL &&
                !static_cast<mysql::MySQLConnection*>(c->connection)->GetDatabase())
                return pCtx->ThrowNativeError("Escape needs a connected connection");
            const std::string escaped = c->connection->Escape(LocalString(pCtx, pParams[2]));
            return ToBuffer(pCtx, pParams[3], pParams[4], escaped.c_str());
        }

        Source2ModSQLServerlessCallbackFunc ServerlessCallback(IPluginFunction* pFn, cell_t nData, PluginId nOwner, std::shared_ptr<bool> alive)
        {
            return [pFn, nData, nOwner, alive = std::move(alive)](const Source2ModSQLServerlessResult& result)
            {
                if (!*alive)
                    return;
                QueryFrame frame;
                frame.query = result.m_pQuery;
                frame.owner = nOwner;
                frame.Lend();
                sp::CallArgs args;
                args.PushCell(result.m_bSuccess ? 1 : 0);
                args.PushCell(static_cast<cell_t>(result.m_nErrorCode));
                args.PushString(result.m_sError.c_str());
                args.PushCell(frame.handle);
                args.PushCell(nData);
                Invoke(pFn, args);
                frame.Return();
            };
        }

        // Query(query, callback, data)
        cell_t N_ServerlessQuery(IPluginContext* pCtx, const cell_t* pParams)
        {
            Serverless* s = ServerlessOf(pCtx, pParams[1]);
            IPluginFunction* fn = s ? Function(pCtx, pParams[3]) : nullptr;
            if (!fn)
                return 0;
            s->serverless->Query(LocalString(pCtx, pParams[2]), ServerlessCallback(fn, pParams[4], CallerId(pCtx), s->alive));
            return 0;
        }

        // QueryWithParams(query, const char[][] params, numParams, callback, data)
        cell_t N_ServerlessQueryWithParams(IPluginContext* pCtx, const cell_t* pParams)
        {
            Serverless* s = ServerlessOf(pCtx, pParams[1]);
            IPluginFunction* fn = s ? Function(pCtx, pParams[5]) : nullptr;
            if (!fn)
                return 0;
            if (pParams[4] < 0)
                return pCtx->ThrowNativeError("Invalid parameter count %d", pParams[4]);
            cell_t* iv;
            pCtx->LocalToPhysAddr(pParams[3], &iv);
            const bool direct = pCtx->GetRuntime()->UsesDirectArrays();
            std::vector<std::string> values;
            for (cell_t i = 0; i < pParams[4]; i++)
            {
                const cell_t addr = direct ? iv[i] : pParams[3] + i * static_cast<cell_t>(sizeof(cell_t)) + iv[i];
                values.emplace_back(LocalString(pCtx, addr));
            }
            s->serverless->Query(LocalString(pCtx, pParams[2]), std::move(values), ServerlessCallback(fn, pParams[6], CallerId(pCtx), s->alive));
            return 0;
        }

        const sp_nativeinfo_t g_sqlNatives[] = {
            { "ISource2ModSQLResult.GetRowCount", N_ResGetRowCount },
            { "ISource2ModSQLResult.GetFieldCount", N_ResGetFieldCount },
            { "ISource2ModSQLResult.FieldNameToNum", N_ResFieldNameToNum },
            { "ISource2ModSQLResult.FieldNumToName", N_ResFieldNumToName },
            { "ISource2ModSQLResult.MoreRows", N_ResMoreRows },
            { "ISource2ModSQLResult.FetchRow", N_ResFetchRow },
            { "ISource2ModSQLResult.CurrentRow", N_ResCurrentRow },
            { "ISource2ModSQLResult.Rewind", N_ResRewind },
            { "ISource2ModSQLResult.GetFieldType", N_ResGetFieldType },
            { "ISource2ModSQLResult.GetString", N_ResGetString },
            { "ISource2ModSQLResult.GetDataSize", N_ResGetDataSize },
            { "ISource2ModSQLResult.GetFloat", N_ResGetFloat },
            { "ISource2ModSQLResult.GetInt", N_ResGetInt },
            { "ISource2ModSQLResult.GetInt64", N_ResGetInt64 },
            { "ISource2ModSQLResult.IsNull", N_ResIsNull },
            { "ISource2ModSQLQuery.GetResultSet", N_QueryGetResultSet },
            { "ISource2ModSQLQuery.FetchMoreResults", N_QueryFetchMoreResults },
            { "ISource2ModSQLQuery.GetInsertId", N_QueryGetInsertId },
            { "ISource2ModSQLQuery.GetAffectedRows", N_QueryGetAffectedRows },
            { "Source2ModSQLTransaction.Source2ModSQLTransaction", N_TxnNew },
            { "Source2ModSQLTransaction.AddQuery", N_TxnAddQuery },
            { "Source2ModSQLTransaction.Count", N_TxnCount },
            { "ISource2ModSQLConnection.Connect", N_ConnConnect },
            { "ISource2ModSQLConnection.Query", N_ConnQuery },
            { "ISource2ModSQLConnection.ExecuteTransaction", N_ConnExecuteTransaction },
            { "ISource2ModSQLConnection.Escape", N_ConnEscape },
            { "ISource2ModSQLConnection.GetDriver", N_ConnGetDriver },
            { "ISource2ModSQLServerless.Query", N_ServerlessQuery },
            { "ISource2ModSQLServerless.QueryWithParams", N_ServerlessQueryWithParams },
            { "Source2ModSQL.CreateConnection", N_MySQLCreateConnection },
            { "Source2ModSQL.CreateServerless", N_MySQLCreateServerless },
            { "Source2ModSQL.CreateNamedConnection", N_SQLCreateNamedConnection },
            { "Source2ModSQL.CreateNamedServerless", N_SQLCreateNamedServerless },
            { "Source2ModSQL.GetNamedConnection", N_SQLGetNamedConnection },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetSqlNatives()
    {
        return g_sqlNatives;
    }
}
