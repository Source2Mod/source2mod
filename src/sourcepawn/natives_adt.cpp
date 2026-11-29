/**
 * vim: set ts=4 sw=4 tw=99 noet:
 * =============================================================================
 * Source2Mod
 * =============================================================================
 *
 * ADT natives: ArrayList (adt_array.inc), ArrayStack (adt_stack.inc),
 * StringMap and StringMapSnapshot (adt_trie.inc) and DataPack (datapack.inc).
 * SourceMod's smn_adt_array.cpp, smn_adt_stack.cpp, smn_adt_trie.cpp,
 * smn_datapacks.cpp and CDataPack (AlliedModders LLC) are the reference for
 * the behaviour -- block layout, bounds checks, error wording, the methodmap
 * and old-style names sharing one implementation.
 *
 * Project: Source2Mod
 */
#include "natives.h"
#include "crashinfo.h"
#include "handles.h"
#include "scriptplugin.h"

#include <sp_callable.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        PluginId OwnerOfCaller(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }

        cell_t NewHandle(IPluginContext* pCtx, HandleType nType, HandleObject* pObject)
        {
            const cell_t handle = Handles().Create(nType, pObject, OwnerOfCaller(pCtx));
            if (!handle)
            {
                delete pObject;
                return pCtx->ThrowNativeError("Handle limit reached");
            }
            return handle;
        }

        // ---- CellArray: ArrayList and ArrayStack ---------------------------------

        // `blocksize` cells per item, back to back.
        struct CellArray : HandleObject
        {
            explicit CellArray(size_t nBlocksize) : blocksize(nBlocksize) {}

            size_t blocksize;
            std::vector<cell_t> data;

            size_t size() const { return data.size() / blocksize; }
            cell_t* at(size_t nIndex) { return data.data() + nIndex * blocksize; }
            cell_t* push()
            {
                data.resize(data.size() + blocksize, 0);
                return at(size() - 1);
            }
            void resize(size_t nItems) { data.resize(nItems * blocksize, 0); }
        };

        CellArray* ArrayOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<CellArray*>(ReadHandle(pCtx, nHandle, Types().arrayList));
        }

        CellArray* StackOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<CellArray*>(ReadHandle(pCtx, nHandle, Types().arrayStack));
        }

        bool CheckIndex(IPluginContext* pCtx, CellArray* pArray, cell_t nIndex)
        {
            if (nIndex < 0 || static_cast<size_t>(nIndex) >= pArray->size())
            {
                pCtx->ThrowNativeError("Invalid index %d (count: %d)", nIndex, static_cast<int>(pArray->size()));
                return false;
            }
            return true;
        }

        // A cell of an item, or with asChar a byte of it.
        bool ReadBlock(IPluginContext* pCtx, CellArray* pArray, cell_t* pBlk, cell_t nBlock, bool bAsChar, cell_t& nOut)
        {
            if (bAsChar)
            {
                if (nBlock < 0 || static_cast<size_t>(nBlock) >= pArray->blocksize * sizeof(cell_t))
                {
                    pCtx->ThrowNativeError("Invalid byte %d (blocksize: %d bytes)", nBlock, static_cast<int>(pArray->blocksize * sizeof(cell_t)));
                    return false;
                }
                nOut = static_cast<cell_t>(reinterpret_cast<char*>(pBlk)[nBlock]);
                return true;
            }
            if (nBlock < 0 || static_cast<size_t>(nBlock) >= pArray->blocksize)
            {
                pCtx->ThrowNativeError("Invalid block %d (blocksize: %d)", nBlock, static_cast<int>(pArray->blocksize));
                return false;
            }
            nOut = pBlk[nBlock];
            return true;
        }

        // A string into an item: the whole block is the buffer.
        size_t WriteStringBlock(CellArray* pArray, cell_t* pBlk, size_t nBlock, const char* pszStr, size_t nMaxBytes)
        {
            char* dest = reinterpret_cast<char*>(pBlk + nBlock);
            const size_t room = std::min((pArray->blocksize - nBlock) * sizeof(cell_t), nMaxBytes);
            if (room == 0)
                return 0;
            const size_t len = std::min(strlen(pszStr), room - 1);
            memcpy(dest, pszStr, len);
            dest[len] = '\0';
            return len;
        }

        size_t WriteArrayBlock(IPluginContext* pCtx, CellArray* pArray, cell_t* pBlk, size_t nBlock, cell_t nAddr, cell_t nSize)
        {
            cell_t* src;
            pCtx->LocalToPhysAddr(nAddr, &src);
            size_t count = pArray->blocksize - nBlock;
            if (nSize >= 0 && static_cast<size_t>(nSize) < count)
                count = static_cast<size_t>(nSize);
            memcpy(pBlk + nBlock, src, count * sizeof(cell_t));
            return count;
        }

        cell_t N_ArrayList(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (pParams[1] < 1)
                return pCtx->ThrowNativeError("Invalid block size (must be > 0)");
            if (pParams[2] < 0)
                return pCtx->ThrowNativeError("Failed to resize array to startsize \"%u\".", pParams[2]);

            auto* array = new CellArray(static_cast<size_t>(pParams[1]));
            array->resize(static_cast<size_t>(pParams[2]));
            return NewHandle(pCtx, Types().arrayList, array);
        }

        cell_t N_ArrayClear(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CellArray* array = ArrayOf(pCtx, pParams[1]))
                array->data.clear();
            return 0;
        }

        cell_t N_ArrayClone(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            auto* copy = new CellArray(array->blocksize);
            copy->data = array->data;
            return NewHandle(pCtx, Types().arrayList, copy);
        }

        cell_t N_ArrayResize(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            if (pParams[2] < 0)
                return pCtx->ThrowNativeError("Unable to resize array to \"%u\"", pParams[2]);
            array->resize(static_cast<size_t>(pParams[2]));
            return 0;
        }

        cell_t N_ArrayLength(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            return array ? static_cast<cell_t>(array->size()) : 0;
        }

        cell_t N_ArrayBlockSize(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            return array ? static_cast<cell_t>(array->blocksize) : 0;
        }

        cell_t N_ArrayPush(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            array->push()[0] = pParams[2];
            return static_cast<cell_t>(array->size() - 1);
        }

        cell_t N_ArrayPushString(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            WriteStringBlock(array, array->push(), 0, LocalString(pCtx, pParams[2]), SIZE_MAX);
            return static_cast<cell_t>(array->size() - 1);
        }

        cell_t N_ArrayPushArray(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            WriteArrayBlock(pCtx, array, array->push(), 0, pParams[2], pParams[0] >= 3 ? pParams[3] : -1);
            return static_cast<cell_t>(array->size() - 1);
        }

        // Get(index, block=0, asChar=false)
        cell_t N_ArrayGet(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]))
                return 0;
            cell_t out = 0;
            ReadBlock(pCtx, array, array->at(pParams[2]), pParams[0] >= 3 ? pParams[3] : 0, pParams[0] >= 4 && pParams[4], out);
            return out;
        }

        // GetString(index, buffer, maxlength, block=0)
        cell_t N_ArrayGetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]))
                return 0;
            const cell_t block = pParams[0] >= 5 ? pParams[5] : 0;
            if (block < 0 || static_cast<size_t>(block) >= array->blocksize)
                return pCtx->ThrowNativeError("Invalid block %d (blocksize: %d)", block, static_cast<int>(array->blocksize));

            // The block need not be terminated; never read past the item.
            cell_t* blk = array->at(pParams[2]) + block;
            const size_t room = (array->blocksize - block) * sizeof(cell_t);
            const std::string str(reinterpret_cast<const char*>(blk), strnlen(reinterpret_cast<const char*>(blk), room));
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[3], pParams[4], str.c_str(), &written);
            return static_cast<cell_t>(written);
        }

        // GetArray(index, buffer, size=-1, block=0)
        cell_t N_ArrayGetArray(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]))
                return 0;
            const cell_t block = pParams[0] >= 5 ? pParams[5] : 0;
            if (block < 0 || static_cast<size_t>(block) >= array->blocksize)
                return pCtx->ThrowNativeError("Invalid block %d (blocksize: %d)", block, static_cast<int>(array->blocksize));

            size_t count = array->blocksize - block;
            const cell_t size = pParams[0] >= 4 ? pParams[4] : -1;
            if (size >= 0 && static_cast<size_t>(size) < count)
                count = static_cast<size_t>(size);

            cell_t* dest;
            pCtx->LocalToPhysAddr(pParams[3], &dest);
            memcpy(dest, array->at(pParams[2]) + block, count * sizeof(cell_t));
            return static_cast<cell_t>(count);
        }

        // Set(index, value, block=0, asChar=false)
        cell_t N_ArraySet(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]))
                return 0;
            cell_t* blk = array->at(pParams[2]);
            const cell_t block = pParams[0] >= 4 ? pParams[4] : 0;
            const bool asChar = pParams[0] >= 5 && pParams[5];
            cell_t dummy;
            if (!ReadBlock(pCtx, array, blk, block, asChar, dummy))
                return 0;
            if (asChar)
                reinterpret_cast<char*>(blk)[block] = static_cast<char>(pParams[3]);
            else
                blk[block] = pParams[3];
            return 0;
        }

        // SetString(index, value, size=-1, block=0)
        cell_t N_ArraySetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]))
                return 0;
            const cell_t block = pParams[0] >= 5 ? pParams[5] : 0;
            if (block < 0 || static_cast<size_t>(block) >= array->blocksize)
                return pCtx->ThrowNativeError("Invalid block %d (blocksize: %d)", block, static_cast<int>(array->blocksize));
            const cell_t size = pParams[0] >= 4 ? pParams[4] : -1;
            return static_cast<cell_t>(WriteStringBlock(array, array->at(pParams[2]), block, LocalString(pCtx, pParams[3]),
                                                        size >= 0 ? static_cast<size_t>(size) : SIZE_MAX));
        }

        // SetArray(index, values, size=-1, block=0)
        cell_t N_ArraySetArray(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]))
                return 0;
            const cell_t block = pParams[0] >= 5 ? pParams[5] : 0;
            if (block < 0 || static_cast<size_t>(block) >= array->blocksize)
                return pCtx->ThrowNativeError("Invalid block %d (blocksize: %d)", block, static_cast<int>(array->blocksize));
            return static_cast<cell_t>(WriteArrayBlock(pCtx, array, array->at(pParams[2]), block, pParams[3], pParams[0] >= 4 ? pParams[4] : -1));
        }

        cell_t N_ArrayShiftUp(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]))
                return 0;
            array->data.insert(array->data.begin() + pParams[2] * array->blocksize, array->blocksize, 0);
            return 0;
        }

        cell_t N_ArrayErase(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]))
                return 0;
            auto first = array->data.begin() + pParams[2] * array->blocksize;
            array->data.erase(first, first + array->blocksize);
            return 0;
        }

        cell_t N_ArraySwapAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array || !CheckIndex(pCtx, array, pParams[2]) || !CheckIndex(pCtx, array, pParams[3]))
                return 0;
            std::swap_ranges(array->at(pParams[2]), array->at(pParams[2]) + array->blocksize, array->at(pParams[3]));
            return 0;
        }

        // The start / reverse rules of SourceMod's FindStringInArray.
        template <typename MATCH>
        cell_t FindIn(IPluginContext* pCtx, CellArray* pArray, const cell_t* pParams, MATCH match)
        {
            const size_t block = pParams[0] >= 3 ? static_cast<size_t>(pParams[3]) : 0;
            if (block >= pArray->blocksize)
                return pCtx->ThrowNativeError("Invalid block %d (blocksize: %d)", static_cast<int>(block), static_cast<int>(pArray->blocksize));

            int start = pParams[0] >= 4 ? pParams[4] : -1;
            if (start > 0 && start > static_cast<int>(pArray->size()))
                return pCtx->ThrowNativeError("Invalid start index %d (max: %d)", start, static_cast<int>(pArray->size()));
            const bool reverse = pParams[0] >= 5 && pParams[5];

            if (reverse)
            {
                if (start < 0)
                    start = static_cast<int>(pArray->size());
                for (int i = start - 1; i >= 0; i--)
                    if (match(pArray->at(i) + block))
                        return i;
            }
            else
            {
                if (start < -1)
                    start = -1;
                for (size_t i = static_cast<size_t>(start + 1); i < pArray->size(); i++)
                    if (match(pArray->at(i) + block))
                        return static_cast<cell_t>(i);
            }
            return -1;
        }

        // FindString(item, block=0, start=-1, reverse=false, caseSensitive=true)
        cell_t N_ArrayFindString(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            const char* item = LocalString(pCtx, pParams[2]);
            const bool caseSensitive = pParams[0] < 6 || pParams[6];
            return FindIn(pCtx, array, pParams, [&](const cell_t* pBlk)
            {
                const char* s = reinterpret_cast<const char*>(pBlk);
                if (caseSensitive)
                    return strcmp(item, s) == 0;
#ifdef _WIN32
                return _stricmp(item, s) == 0;
#else
                return strcasecmp(item, s) == 0;
#endif
            });
        }

        // FindValue(item, block=0, start=-1, reverse=false)
        cell_t N_ArrayFindValue(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            const cell_t item = pParams[2];
            return FindIn(pCtx, array, pParams, [item](const cell_t* pBlk) { return *pBlk == item; });
        }

        // Reorders the items to follow `order` (item indexes).
        void Reorder(CellArray* pArray, const std::vector<size_t>& order)
        {
            std::vector<cell_t> sorted;
            sorted.reserve(pArray->data.size());
            for (size_t i : order)
                sorted.insert(sorted.end(), pArray->at(i), pArray->at(i) + pArray->blocksize);
            pArray->data = std::move(sorted);
        }

        // Sort(SortOrder order, SortType type): Sort_Ascending, Sort_Descending,
        // Sort_Random; Sort_Integer, Sort_Float, Sort_String.
        cell_t N_ArraySort(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            const cell_t order = pParams[2];
            const cell_t type = pParams[3];

            std::vector<size_t> idx(array->size());
            for (size_t i = 0; i < idx.size(); i++)
                idx[i] = i;

            if (order == 2)
            {
                static std::mt19937 rng{ std::random_device{}() };
                std::shuffle(idx.begin(), idx.end(), rng);
            }
            else
            {
                auto less = [array, type](size_t a, size_t b)
                {
                    const cell_t* x = array->at(a);
                    const cell_t* y = array->at(b);
                    if (type == 1)
                        return sp_ctof(*x) < sp_ctof(*y);
                    if (type == 2)
                        return strcmp(reinterpret_cast<const char*>(x), reinterpret_cast<const char*>(y)) < 0;
                    return *x < *y;
                };
                std::stable_sort(idx.begin(), idx.end(), less);
                if (order == 1)
                    std::reverse(idx.begin(), idx.end());
            }

            Reorder(array, idx);
            return 0;
        }

        // SortCustom(SortFuncADTArray sortfunc, Handle hndl=INVALID_HANDLE):
        // int (int index1, int index2, Handle array, Handle hndl).
        cell_t N_ArraySortCustom(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* array = ArrayOf(pCtx, pParams[1]);
            if (!array)
                return 0;
            IPluginFunction* fn = pCtx->GetFunctionById(pParams[2]);
            if (!fn)
                return pCtx->ThrowNativeError("Function %x is not a valid function", pParams[2]);

            std::vector<size_t> idx(array->size());
            for (size_t i = 0; i < idx.size(); i++)
                idx[i] = i;

            const cell_t handle = pParams[1];
            const cell_t extra = pParams[0] >= 3 ? pParams[3] : 0;
            bool failed = false;
            std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b)
            {
                if (failed)
                    return false;
                sp::CallArgs args;
                args.PushCell(static_cast<cell_t>(a));
                args.PushCell(static_cast<cell_t>(b));
                args.PushCell(handle);
                args.PushCell(extra);
                cell_t res = 0;
                crashinfo::CallScope call(fn);
                if (!fn->Invoke(args, &res))
                {
                    failed = true;
                    return false;
                }
                return res < 0;
            });

            if (!failed)
                Reorder(array, idx);
            return 0;
        }

        // ---- ArrayStack ---------------------------------------------------------

        cell_t N_ArrayStack(IPluginContext* pCtx, const cell_t* pParams)
        {
            const cell_t blocksize = pParams[0] >= 1 ? pParams[1] : 1;
            if (blocksize < 1)
                return pCtx->ThrowNativeError("Invalid block size (must be > 0)");
            return NewHandle(pCtx, Types().arrayStack, new CellArray(static_cast<size_t>(blocksize)));
        }

        cell_t N_StackClear(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CellArray* stack = StackOf(pCtx, pParams[1]))
                stack->data.clear();
            return 0;
        }

        cell_t N_StackClone(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* stack = StackOf(pCtx, pParams[1]);
            if (!stack)
                return 0;
            auto* copy = new CellArray(stack->blocksize);
            copy->data = stack->data;
            return NewHandle(pCtx, Types().arrayStack, copy);
        }

        cell_t N_StackPush(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CellArray* stack = StackOf(pCtx, pParams[1]))
                stack->push()[0] = pParams[2];
            return 0;
        }

        cell_t N_StackPushString(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CellArray* stack = StackOf(pCtx, pParams[1]))
                WriteStringBlock(stack, stack->push(), 0, LocalString(pCtx, pParams[2]), SIZE_MAX);
            return 0;
        }

        cell_t N_StackPushArray(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CellArray* stack = StackOf(pCtx, pParams[1]))
                WriteArrayBlock(pCtx, stack, stack->push(), 0, pParams[2], pParams[0] >= 3 ? pParams[3] : -1);
            return 0;
        }

        // Pop/Top(block=0, asChar=false): the methodmap form errors on an empty stack.
        cell_t StackCell(IPluginContext* pCtx, const cell_t* pParams, bool bPop)
        {
            CellArray* stack = StackOf(pCtx, pParams[1]);
            if (!stack)
                return 0;
            if (stack->size() == 0)
                return pCtx->ThrowNativeError("stack is empty");
            cell_t out = 0;
            if (!ReadBlock(pCtx, stack, stack->at(stack->size() - 1), pParams[0] >= 2 ? pParams[2] : 0, pParams[0] >= 3 && pParams[3], out))
                return 0;
            if (bPop)
                stack->resize(stack->size() - 1);
            return out;
        }

        cell_t N_StackPop(IPluginContext* pCtx, const cell_t* pParams) { return StackCell(pCtx, pParams, true); }
        cell_t N_StackTop(IPluginContext* pCtx, const cell_t* pParams) { return StackCell(pCtx, pParams, false); }

        // PopString/TopString(buffer, maxlength, &written=0)
        cell_t StackString(IPluginContext* pCtx, const cell_t* pParams, bool bPop)
        {
            CellArray* stack = StackOf(pCtx, pParams[1]);
            if (!stack)
                return 0;
            if (stack->size() == 0)
                return pCtx->ThrowNativeError("stack is empty");
            const cell_t* blk = stack->at(stack->size() - 1);
            const std::string str(reinterpret_cast<const char*>(blk), strnlen(reinterpret_cast<const char*>(blk), stack->blocksize * sizeof(cell_t)));
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], str.c_str(), &written);
            if (pParams[0] >= 4)
            {
                cell_t* out;
                if (pCtx->LocalToPhysAddr(pParams[4], &out) == SP_ERROR_NONE)
                    *out = static_cast<cell_t>(written);
            }
            if (bPop)
                stack->resize(stack->size() - 1);
            return 1;
        }

        cell_t N_StackPopString(IPluginContext* pCtx, const cell_t* pParams) { return StackString(pCtx, pParams, true); }
        cell_t N_StackTopString(IPluginContext* pCtx, const cell_t* pParams) { return StackString(pCtx, pParams, false); }

        // PopArray/TopArray(buffer, size=-1)
        cell_t StackArray(IPluginContext* pCtx, const cell_t* pParams, bool bPop)
        {
            CellArray* stack = StackOf(pCtx, pParams[1]);
            if (!stack)
                return 0;
            if (stack->size() == 0)
                return pCtx->ThrowNativeError("stack is empty");
            size_t count = stack->blocksize;
            const cell_t size = pParams[0] >= 3 ? pParams[3] : -1;
            if (size >= 0 && static_cast<size_t>(size) < count)
                count = static_cast<size_t>(size);
            cell_t* dest;
            pCtx->LocalToPhysAddr(pParams[2], &dest);
            memcpy(dest, stack->at(stack->size() - 1), count * sizeof(cell_t));
            if (bPop)
                stack->resize(stack->size() - 1);
            return 1;
        }

        cell_t N_StackPopArray(IPluginContext* pCtx, const cell_t* pParams) { return StackArray(pCtx, pParams, true); }
        cell_t N_StackTopArray(IPluginContext* pCtx, const cell_t* pParams) { return StackArray(pCtx, pParams, false); }

        cell_t N_StackEmpty(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* stack = StackOf(pCtx, pParams[1]);
            return stack ? stack->size() == 0 : 1;
        }

        cell_t N_StackLength(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* stack = StackOf(pCtx, pParams[1]);
            return stack ? static_cast<cell_t>(stack->size()) : 0;
        }

        cell_t N_StackBlockSize(IPluginContext* pCtx, const cell_t* pParams)
        {
            CellArray* stack = StackOf(pCtx, pParams[1]);
            return stack ? static_cast<cell_t>(stack->blocksize) : 0;
        }

        // ---- StringMap ----------------------------------------------------------

        struct MapEntry
        {
            enum Kind { Cell, Array, String } kind = Cell;
            cell_t cell = 0;
            std::vector<cell_t> array;
            std::string string;
        };

        struct StringMap : HandleObject
        {
            std::unordered_map<std::string, MapEntry> map;
        };

        struct Snapshot : HandleObject
        {
            std::vector<std::string> keys;
        };

        StringMap* MapOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<StringMap*>(ReadHandle(pCtx, nHandle, Types().stringMap));
        }

        cell_t N_StringMap(IPluginContext* pCtx, const cell_t*)
        {
            return NewHandle(pCtx, Types().stringMap, new StringMap());
        }

        cell_t N_MapClone(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            auto* copy = new StringMap();
            copy->map = map->map;
            return NewHandle(pCtx, Types().stringMap, copy);
        }

        // Where a Set* writes: nullptr when the key is taken and replace is false.
        MapEntry* SlotFor(StringMap* pMap, const char* pszKey, bool bReplace)
        {
            auto [it, inserted] = pMap->map.try_emplace(pszKey);
            if (!inserted && !bReplace)
                return nullptr;
            it->second = MapEntry{};
            return &it->second;
        }

        // SetValue(key, value, replace=true)
        cell_t N_MapSetValue(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            MapEntry* e = SlotFor(map, LocalString(pCtx, pParams[2]), pParams[0] < 4 || pParams[4]);
            if (!e)
                return 0;
            e->kind = MapEntry::Cell;
            e->cell = pParams[3];
            return 1;
        }

        // SetArray(key, array, num_items, replace=true)
        cell_t N_MapSetArray(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            if (pParams[4] < 0)
                return pCtx->ThrowNativeError("Invalid array size: %d", pParams[4]);
            cell_t* src;
            pCtx->LocalToPhysAddr(pParams[3], &src);
            MapEntry* e = SlotFor(map, LocalString(pCtx, pParams[2]), pParams[0] < 5 || pParams[5]);
            if (!e)
                return 0;
            e->kind = MapEntry::Array;
            e->array.assign(src, src + pParams[4]);
            return 1;
        }

        // SetString(key, value, replace=true)
        cell_t N_MapSetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            const std::string value = LocalString(pCtx, pParams[3]);
            MapEntry* e = SlotFor(map, LocalString(pCtx, pParams[2]), pParams[0] < 4 || pParams[4]);
            if (!e)
                return 0;
            e->kind = MapEntry::String;
            e->string = value;
            return 1;
        }

        const MapEntry* Find(StringMap* pMap, const char* pszKey)
        {
            auto it = pMap->map.find(pszKey);
            return it != pMap->map.end() ? &it->second : nullptr;
        }

        // GetValue(key, &value)
        cell_t N_MapGetValue(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            const MapEntry* e = Find(map, LocalString(pCtx, pParams[2]));
            if (!e)
                return 0;

            cell_t value;
            if (e->kind == MapEntry::Cell)
                value = e->cell;
            // SourceMod's compatibility rule: a one-cell array reads as a value.
            else if (e->kind == MapEntry::Array && e->array.size() == 1)
                value = e->array[0];
            else
                return 0;

            cell_t* addr;
            pCtx->LocalToPhysAddr(pParams[3], &addr);
            *addr = value;
            return 1;
        }

        // GetArray(key, array, max_size, &size=0)
        cell_t N_MapGetArray(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            if (pParams[4] < 0)
                return pCtx->ThrowNativeError("Invalid array size: %d", pParams[4]);
            const MapEntry* e = Find(map, LocalString(pCtx, pParams[2]));
            if (!e)
                return 0;

            cell_t* dest;
            pCtx->LocalToPhysAddr(pParams[3], &dest);
            size_t count;
            if (e->kind == MapEntry::Cell)
            {
                count = pParams[4] > 0 ? 1 : 0;
                if (count)
                    dest[0] = e->cell;
            }
            else if (e->kind == MapEntry::Array)
            {
                count = std::min(e->array.size(), static_cast<size_t>(pParams[4]));
                memcpy(dest, e->array.data(), count * sizeof(cell_t));
            }
            else
                return 0;

            if (pParams[0] >= 5)
            {
                cell_t* size;
                if (pCtx->LocalToPhysAddr(pParams[5], &size) == SP_ERROR_NONE)
                    *size = static_cast<cell_t>(count);
            }
            return 1;
        }

        // GetString(key, value, max_size, &size=0)
        cell_t N_MapGetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            if (pParams[4] < 0)
                return pCtx->ThrowNativeError("Invalid buffer size: %d", pParams[4]);
            const MapEntry* e = Find(map, LocalString(pCtx, pParams[2]));
            if (!e || e->kind != MapEntry::String)
                return 0;

            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[3], pParams[4], e->string.c_str(), &written);
            if (pParams[0] >= 5)
            {
                cell_t* size;
                if (pCtx->LocalToPhysAddr(pParams[5], &size) == SP_ERROR_NONE)
                    *size = static_cast<cell_t>(written);
            }
            return 1;
        }

        cell_t N_MapContainsKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            return map && Find(map, LocalString(pCtx, pParams[2]));
        }

        cell_t N_MapRemove(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            return map && map->map.erase(LocalString(pCtx, pParams[2])) > 0;
        }

        cell_t N_MapClear(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (StringMap* map = MapOf(pCtx, pParams[1]))
                map->map.clear();
            return 0;
        }

        cell_t N_MapSize(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            return map ? static_cast<cell_t>(map->map.size()) : 0;
        }

        cell_t N_MapSnapshot(IPluginContext* pCtx, const cell_t* pParams)
        {
            StringMap* map = MapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            auto* snap = new Snapshot();
            snap->keys.reserve(map->map.size());
            for (const auto& [key, value] : map->map)
                snap->keys.push_back(key);
            return NewHandle(pCtx, Types().snapshot, snap);
        }

        Snapshot* SnapshotOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<Snapshot*>(ReadHandle(pCtx, nHandle, Types().snapshot));
        }

        cell_t N_SnapshotLength(IPluginContext* pCtx, const cell_t* pParams)
        {
            Snapshot* snap = SnapshotOf(pCtx, pParams[1]);
            return snap ? static_cast<cell_t>(snap->keys.size()) : 0;
        }

        const std::string* SnapshotKey(IPluginContext* pCtx, Snapshot* pSnap, cell_t nIndex)
        {
            if (nIndex < 0 || static_cast<size_t>(nIndex) >= pSnap->keys.size())
            {
                pCtx->ThrowNativeError("Invalid index %d", nIndex);
                return nullptr;
            }
            return &pSnap->keys[nIndex];
        }

        cell_t N_SnapshotKeyBufferSize(IPluginContext* pCtx, const cell_t* pParams)
        {
            Snapshot* snap = SnapshotOf(pCtx, pParams[1]);
            const std::string* key = snap ? SnapshotKey(pCtx, snap, pParams[2]) : nullptr;
            return key ? static_cast<cell_t>(key->size() + 1) : 0;
        }

        cell_t N_SnapshotGetKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            Snapshot* snap = SnapshotOf(pCtx, pParams[1]);
            const std::string* key = snap ? SnapshotKey(pCtx, snap, pParams[2]) : nullptr;
            if (!key)
                return 0;
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[3], pParams[4], key->c_str(), &written);
            return static_cast<cell_t>(written);
        }

        // ---- DataPack -----------------------------------------------------------

        // CDataPack's element types, by number: what "got %d / expected %d" shows.
        enum PackType : cell_t
        {
            Pack_Raw,
            Pack_Cell,
            Pack_Float,
            Pack_String,
            Pack_Function,
            Pack_CellArray,
            Pack_FloatArray,
        };

        struct PackElement
        {
            PackType type;
            cell_t cell = 0;
            std::string string;
            std::vector<cell_t> array;
        };

        struct DataPack : HandleObject
        {
            std::vector<PackElement> elements;
            size_t position = 0;

            // A write replaces what is at the position unless it inserts.
            void Write(PackElement e, bool bInsert)
            {
                if (!bInsert && position < elements.size())
                    elements.erase(elements.begin() + position);
                elements.insert(elements.begin() + position, std::move(e));
                position++;
            }
        };

        DataPack* PackOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<DataPack*>(ReadHandle(pCtx, nHandle, Types().dataPack));
        }

        // The element a Read* takes, or a script error.
        const PackElement* ReadElement(IPluginContext* pCtx, DataPack* pPack, PackType eType)
        {
            if (pPack->position >= pPack->elements.size())
            {
                pCtx->ThrowNativeError("Data pack operation is out of bounds.");
                return nullptr;
            }
            const PackElement& e = pPack->elements[pPack->position];
            if (e.type != eType)
            {
                pCtx->ThrowNativeError("Invalid data pack type (got %d / expected %d).", static_cast<int>(e.type), static_cast<int>(eType));
                return nullptr;
            }
            pPack->position++;
            return &e;
        }

        bool InsertFlag(const cell_t* pParams, int nAt)
        {
            return pParams[0] >= nAt && pParams[nAt];
        }

        cell_t N_DataPack(IPluginContext* pCtx, const cell_t*)
        {
            return NewHandle(pCtx, Types().dataPack, new DataPack());
        }

        cell_t N_PackWriteCell(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (DataPack* pack = PackOf(pCtx, pParams[1]))
                pack->Write({ Pack_Cell, pParams[2] }, InsertFlag(pParams, 3));
            return 0;
        }

        cell_t N_PackWriteFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (DataPack* pack = PackOf(pCtx, pParams[1]))
                pack->Write({ Pack_Float, pParams[2] }, InsertFlag(pParams, 3));
            return 0;
        }

        cell_t N_PackWriteString(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (DataPack* pack = PackOf(pCtx, pParams[1]))
            {
                PackElement e{ Pack_String };
                e.string = LocalString(pCtx, pParams[2]);
                pack->Write(std::move(e), InsertFlag(pParams, 3));
            }
            return 0;
        }

        cell_t N_PackWriteFunction(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            if (!pack)
                return 0;
            if (!pCtx->GetFunctionById(pParams[2]))
                return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[2]);
            pack->Write({ Pack_Function, pParams[2] }, InsertFlag(pParams, 3));
            return 0;
        }

        cell_t PackWriteArray(IPluginContext* pCtx, const cell_t* pParams, PackType eType)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            if (!pack)
                return 0;
            if (pParams[3] < 0)
                return pCtx->ThrowNativeError("Invalid array size: %d", pParams[3]);
            cell_t* src;
            pCtx->LocalToPhysAddr(pParams[2], &src);
            PackElement e{ eType };
            e.array.assign(src, src + pParams[3]);
            pack->Write(std::move(e), InsertFlag(pParams, 4));
            return 0;
        }

        cell_t N_PackWriteCellArray(IPluginContext* pCtx, const cell_t* pParams) { return PackWriteArray(pCtx, pParams, Pack_CellArray); }
        cell_t N_PackWriteFloatArray(IPluginContext* pCtx, const cell_t* pParams) { return PackWriteArray(pCtx, pParams, Pack_FloatArray); }

        cell_t N_PackReadCell(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            const PackElement* e = pack ? ReadElement(pCtx, pack, Pack_Cell) : nullptr;
            return e ? e->cell : 0;
        }

        cell_t N_PackReadFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            const PackElement* e = pack ? ReadElement(pCtx, pack, Pack_Float) : nullptr;
            return e ? e->cell : 0;
        }

        cell_t N_PackReadFunction(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            const PackElement* e = pack ? ReadElement(pCtx, pack, Pack_Function) : nullptr;
            return e ? e->cell : 0;
        }

        cell_t N_PackReadString(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            const PackElement* e = pack ? ReadElement(pCtx, pack, Pack_String) : nullptr;
            if (e)
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], e->string.c_str(), nullptr);
            return 0;
        }

        cell_t PackReadArray(IPluginContext* pCtx, const cell_t* pParams, PackType eType)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            if (!pack)
                return 0;
            if (pack->position >= pack->elements.size())
                return pCtx->ThrowNativeError("Data pack operation is out of bounds.");
            const PackElement& peek = pack->elements[pack->position];
            if (peek.type != eType)
                return pCtx->ThrowNativeError("Invalid data pack type (got %d / expected %d).", static_cast<int>(peek.type), static_cast<int>(eType));
            if (static_cast<size_t>(std::max(pParams[3], 0)) < peek.array.size())
                return pCtx->ThrowNativeError("Input buffer too small (needed %d, got %d).", static_cast<int>(peek.array.size()), pParams[3]);

            const PackElement* e = ReadElement(pCtx, pack, eType);
            cell_t* dest;
            pCtx->LocalToPhysAddr(pParams[2], &dest);
            memcpy(dest, e->array.data(), e->array.size() * sizeof(cell_t));
            return 0;
        }

        cell_t N_PackReadCellArray(IPluginContext* pCtx, const cell_t* pParams) { return PackReadArray(pCtx, pParams, Pack_CellArray); }
        cell_t N_PackReadFloatArray(IPluginContext* pCtx, const cell_t* pParams) { return PackReadArray(pCtx, pParams, Pack_FloatArray); }

        // Reset(clear=false)
        cell_t N_PackReset(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            if (!pack)
                return 0;
            if (pParams[0] >= 2 && pParams[2])
                pack->elements.clear();
            pack->position = 0;
            return 0;
        }

        cell_t N_PackIsReadable(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            return pack && pack->position < pack->elements.size();
        }

        cell_t N_PackGetPosition(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            return pack ? static_cast<cell_t>(pack->position) : 0;
        }

        cell_t N_PackSetPosition(IPluginContext* pCtx, const cell_t* pParams)
        {
            DataPack* pack = PackOf(pCtx, pParams[1]);
            if (!pack)
                return 0;
            if (pParams[2] < 0 || static_cast<size_t>(pParams[2]) > pack->elements.size())
                return pCtx->ThrowNativeError("Invalid data pack position, %d is out of bounds (%d)", pParams[2], static_cast<int>(pack->elements.size()));
            pack->position = static_cast<size_t>(pParams[2]);
            return 0;
        }

        PluginId CallerId(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }
        // ---- IntMap / IntMapSnapshot (StringMap's shape with int keys) ------------------

        struct IntEntry
        {
            enum Kind { Cell, Array, String } kind = Cell;
            cell_t cell = 0;
            std::vector<cell_t> array;
            std::string string;
        };

        struct IntMapObj : HandleObject
        {
            std::unordered_map<cell_t, IntEntry> map;
        };

        struct IntSnapshotObj : HandleObject
        {
            std::vector<cell_t> keys;
        };

        HandleType IntMapType()
        {
            static const HandleType t = Handles().CreateType("IntMap", [](void* p) { delete static_cast<IntMapObj*>(p); });
            return t;
        }

        HandleType IntSnapshotType()
        {
            static const HandleType t = Handles().CreateType("IntMapSnapshot", [](void* p) { delete static_cast<IntSnapshotObj*>(p); });
            return t;
        }

        IntMapObj* IntMapOf(IPluginContext* pCtx, cell_t nHandle)
        {
            return static_cast<IntMapObj*>(ReadHandle(pCtx, nHandle, IntMapType()));
        }

        template <typename T>
        cell_t NewObject(IPluginContext* pCtx, HandleType nType, T* pObj)
        {
            const cell_t h = Handles().Create(nType, pObj, CallerId(pCtx));
            if (!h)
            {
                delete pObj;
                return pCtx->ThrowNativeError("Handle limit reached");
            }
            return h;
        }

        cell_t N_IntMapNew(IPluginContext* pCtx, const cell_t*)
        {
            return NewObject(pCtx, IntMapType(), new IntMapObj());
        }

        cell_t N_IntMapClone(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            auto* copy = new IntMapObj();
            copy->map = map->map;
            return NewObject(pCtx, IntMapType(), copy);
        }

        // Where a Set* writes: nullptr when the key is taken and replace is false.
        IntEntry* IntSlot(IntMapObj* pMap, cell_t nKey, bool bReplace)
        {
            auto [it, inserted] = pMap->map.try_emplace(nKey);
            if (!inserted && !bReplace)
                return nullptr;
            it->second = IntEntry{};
            return &it->second;
        }

        // SetValue(key, value, replace=true)
        cell_t N_IntMapSetValue(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            IntEntry* e = map ? IntSlot(map, pParams[2], pParams[0] < 4 || pParams[4]) : nullptr;
            if (!e)
                return 0;
            e->kind = IntEntry::Cell;
            e->cell = pParams[3];
            return 1;
        }

        // SetArray(key, array, num_items, replace=true)
        cell_t N_IntMapSetArray(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            if (pParams[4] < 0)
                return pCtx->ThrowNativeError("Invalid array size: %d", pParams[4]);
            cell_t* src;
            pCtx->LocalToPhysAddr(pParams[3], &src);
            IntEntry* e = IntSlot(map, pParams[2], pParams[0] < 5 || pParams[5]);
            if (!e)
                return 0;
            e->kind = IntEntry::Array;
            e->array.assign(src, src + pParams[4]);
            return 1;
        }

        // SetString(key, value, replace=true)
        cell_t N_IntMapSetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            const std::string value = LocalString(pCtx, pParams[3]);
            IntEntry* e = IntSlot(map, pParams[2], pParams[0] < 4 || pParams[4]);
            if (!e)
                return 0;
            e->kind = IntEntry::String;
            e->string = value;
            return 1;
        }

        const IntEntry* IntFind(IntMapObj* pMap, cell_t nKey)
        {
            auto it = pMap->map.find(nKey);
            return it != pMap->map.end() ? &it->second : nullptr;
        }

        void WriteSize(IPluginContext* pCtx, const cell_t* pParams, int nIndex, size_t nValue)
        {
            cell_t* out;
            if (pParams[0] >= nIndex && pCtx->LocalToPhysAddr(pParams[nIndex], &out) == SP_ERROR_NONE)
                *out = static_cast<cell_t>(nValue);
        }

        // GetValue(key, &value): a one-cell array reads as a value, as with StringMap.
        cell_t N_IntMapGetValue(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            const IntEntry* e = map ? IntFind(map, pParams[2]) : nullptr;
            if (!e)
                return 0;
            cell_t value;
            if (e->kind == IntEntry::Cell)
                value = e->cell;
            else if (e->kind == IntEntry::Array && e->array.size() == 1)
                value = e->array[0];
            else
                return 0;
            cell_t* addr;
            pCtx->LocalToPhysAddr(pParams[3], &addr);
            *addr = value;
            return 1;
        }

        // GetArray(key, array, max_size, &size=0)
        cell_t N_IntMapGetArray(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            if (pParams[4] < 0)
                return pCtx->ThrowNativeError("Invalid array size: %d", pParams[4]);
            const IntEntry* e = IntFind(map, pParams[2]);
            if (!e || e->kind == IntEntry::String)
                return 0;
            cell_t* dest;
            pCtx->LocalToPhysAddr(pParams[3], &dest);
            size_t count;
            if (e->kind == IntEntry::Cell)
            {
                count = pParams[4] > 0 ? 1 : 0;
                if (count)
                    dest[0] = e->cell;
            }
            else
            {
                count = std::min(e->array.size(), static_cast<size_t>(pParams[4]));
                std::copy_n(e->array.data(), count, dest);
            }
            WriteSize(pCtx, pParams, 5, count);
            return 1;
        }

        // GetString(key, value, max_size, &size=0)
        cell_t N_IntMapGetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            if (pParams[4] < 0)
                return pCtx->ThrowNativeError("Invalid buffer size: %d", pParams[4]);
            const IntEntry* e = IntFind(map, pParams[2]);
            if (!e || e->kind != IntEntry::String)
                return 0;
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[3], pParams[4], e->string.c_str(), &written);
            WriteSize(pCtx, pParams, 5, written);
            return 1;
        }

        cell_t N_IntMapContainsKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            return map && IntFind(map, pParams[2]);
        }

        cell_t N_IntMapRemove(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            return map && map->map.erase(pParams[2]) > 0;
        }

        cell_t N_IntMapClear(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IntMapObj* map = IntMapOf(pCtx, pParams[1]))
                map->map.clear();
            return 0;
        }

        cell_t N_IntMapSize(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            return map ? static_cast<cell_t>(map->map.size()) : 0;
        }

        cell_t N_IntMapSnapshot(IPluginContext* pCtx, const cell_t* pParams)
        {
            IntMapObj* map = IntMapOf(pCtx, pParams[1]);
            if (!map)
                return 0;
            auto* snap = new IntSnapshotObj();
            snap->keys.reserve(map->map.size());
            for (const auto& [key, value] : map->map)
                snap->keys.push_back(key);
            return NewObject(pCtx, IntSnapshotType(), snap);
        }

        cell_t N_IntSnapshotLength(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* snap = static_cast<IntSnapshotObj*>(ReadHandle(pCtx, pParams[1], IntSnapshotType()));
            return snap ? static_cast<cell_t>(snap->keys.size()) : 0;
        }

        cell_t N_IntSnapshotGetKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* snap = static_cast<IntSnapshotObj*>(ReadHandle(pCtx, pParams[1], IntSnapshotType()));
            if (!snap)
                return 0;
            if (pParams[2] < 0 || static_cast<size_t>(pParams[2]) >= snap->keys.size())
                return pCtx->ThrowNativeError("Invalid index %d", pParams[2]);
            return snap->keys[pParams[2]];
        }

        const sp_nativeinfo_t g_adtNatives[] = {
            // adt_array.inc
            { "ArrayList.ArrayList", N_ArrayList },
            { "ArrayList.Clear", N_ArrayClear },
            { "ArrayList.Clone", N_ArrayClone },
            { "ArrayList.Resize", N_ArrayResize },
            { "ArrayList.Push", N_ArrayPush },
            { "ArrayList.PushString", N_ArrayPushString },
            { "ArrayList.PushArray", N_ArrayPushArray },
            { "ArrayList.Get", N_ArrayGet },
            { "ArrayList.GetString", N_ArrayGetString },
            { "ArrayList.GetArray", N_ArrayGetArray },
            { "ArrayList.Set", N_ArraySet },
            { "ArrayList.SetString", N_ArraySetString },
            { "ArrayList.SetArray", N_ArraySetArray },
            { "ArrayList.ShiftUp", N_ArrayShiftUp },
            { "ArrayList.Erase", N_ArrayErase },
            { "ArrayList.SwapAt", N_ArraySwapAt },
            { "ArrayList.FindString", N_ArrayFindString },
            { "ArrayList.FindValue", N_ArrayFindValue },
            { "ArrayList.Sort", N_ArraySort },
            { "ArrayList.SortCustom", N_ArraySortCustom },
            { "ArrayList.Length.get", N_ArrayLength },
            { "ArrayList.BlockSize.get", N_ArrayBlockSize },
            // sorting.inc
            // adt_stack.inc
            { "ArrayStack.ArrayStack", N_ArrayStack },
            { "ArrayStack.Clear", N_StackClear },
            { "ArrayStack.Clone", N_StackClone },
            { "ArrayStack.Push", N_StackPush },
            { "ArrayStack.PushString", N_StackPushString },
            { "ArrayStack.PushArray", N_StackPushArray },
            { "ArrayStack.Pop", N_StackPop },
            { "ArrayStack.Top", N_StackTop },
            { "ArrayStack.PopString", N_StackPopString },
            { "ArrayStack.TopString", N_StackTopString },
            { "ArrayStack.PopArray", N_StackPopArray },
            { "ArrayStack.TopArray", N_StackTopArray },
            { "ArrayStack.Empty.get", N_StackEmpty },
            { "ArrayStack.Length.get", N_StackLength },
            { "ArrayStack.BlockSize.get", N_StackBlockSize },
            // adt_trie.inc
            { "StringMap.StringMap", N_StringMap },
            { "StringMap.Clone", N_MapClone },
            { "StringMap.SetValue", N_MapSetValue },
            { "StringMap.SetArray", N_MapSetArray },
            { "StringMap.SetString", N_MapSetString },
            { "StringMap.GetValue", N_MapGetValue },
            { "StringMap.GetArray", N_MapGetArray },
            { "StringMap.GetString", N_MapGetString },
            { "StringMap.ContainsKey", N_MapContainsKey },
            { "StringMap.Remove", N_MapRemove },
            { "StringMap.Clear", N_MapClear },
            { "StringMap.Snapshot", N_MapSnapshot },
            { "StringMap.Size.get", N_MapSize },
            { "StringMapSnapshot.Length.get", N_SnapshotLength },
            { "StringMapSnapshot.KeyBufferSize", N_SnapshotKeyBufferSize },
            { "StringMapSnapshot.GetKey", N_SnapshotGetKey },
            // datapack.inc
            { "DataPack.DataPack", N_DataPack },
            { "DataPack.WriteCell", N_PackWriteCell },
            { "DataPack.WriteFloat", N_PackWriteFloat },
            { "DataPack.WriteString", N_PackWriteString },
            { "DataPack.WriteFunction", N_PackWriteFunction },
            { "DataPack.WriteCellArray", N_PackWriteCellArray },
            { "DataPack.WriteFloatArray", N_PackWriteFloatArray },
            { "DataPack.ReadCell", N_PackReadCell },
            { "DataPack.ReadFloat", N_PackReadFloat },
            { "DataPack.ReadString", N_PackReadString },
            { "DataPack.ReadFunction", N_PackReadFunction },
            { "DataPack.ReadCellArray", N_PackReadCellArray },
            { "DataPack.ReadFloatArray", N_PackReadFloatArray },
            { "DataPack.Reset", N_PackReset },
            { "DataPack.IsReadable", N_PackIsReadable },
            { "DataPack.Position.get", N_PackGetPosition },
            { "DataPack.Position.set", N_PackSetPosition },

            { "IntMap.IntMap", N_IntMapNew },
            { "IntMap.Clone", N_IntMapClone },
            { "IntMap.SetValue", N_IntMapSetValue },
            { "IntMap.SetArray", N_IntMapSetArray },
            { "IntMap.SetString", N_IntMapSetString },
            { "IntMap.GetValue", N_IntMapGetValue },
            { "IntMap.GetArray", N_IntMapGetArray },
            { "IntMap.GetString", N_IntMapGetString },
            { "IntMap.ContainsKey", N_IntMapContainsKey },
            { "IntMap.Remove", N_IntMapRemove },
            { "IntMap.Clear", N_IntMapClear },
            { "IntMap.Snapshot", N_IntMapSnapshot },
            { "IntMap.Size.get", N_IntMapSize },
            { "IntMapSnapshot.Length.get", N_IntSnapshotLength },
            { "IntMapSnapshot.GetKey", N_IntSnapshotGetKey },
            { nullptr, nullptr },
        };
    }

    cell_t NewCellList(const std::vector<cell_t>& items, PluginId nOwner)
    {
        auto* array = new CellArray(1);
        array->data = items;
        const cell_t h = Handles().Create(Types().arrayList, array, nOwner);
        if (!h)
            delete array;
        return h;
    }

    cell_t FillStringList(IPluginContext* pCtx, cell_t nHandle, const std::vector<std::string>& items, bool bClear, cell_t nBlocksize, PluginId nOwner)
    {
        CellArray* array = nullptr;
        cell_t result = nHandle;
        if (nHandle != kInvalidHandle)
        {
            if (!(array = ArrayOf(pCtx, nHandle)))
                return 0;
            if (bClear)
                array->data.clear();
        }
        else
        {
            array = new CellArray(static_cast<size_t>(nBlocksize > 0 ? nBlocksize : 1));
            if (!(result = Handles().Create(Types().arrayList, array, nOwner)))
            {
                delete array;
                return pCtx->ThrowNativeError("Handle limit reached");
            }
        }
        for (const std::string& item : items)
            WriteStringBlock(array, array->push(), 0, item.c_str(), array->blocksize * sizeof(cell_t));
        return result;
    }

    bool ReadStringList(IPluginContext* pCtx, cell_t nHandle, std::vector<std::string>& items)
    {
        CellArray* array = ArrayOf(pCtx, nHandle);
        if (!array)
            return false;
        const size_t bytes = array->blocksize * sizeof(cell_t);
        for (size_t i = 0; i < array->size(); i++)
        {
            const char* text = reinterpret_cast<const char*>(array->at(i));
            items.emplace_back(text, strnlen(text, bytes));
        }
        return true;
    }

    bool ReadCellList(IPluginContext* pCtx, cell_t nHandle, std::vector<cell_t>& items)
    {
        CellArray* array = ArrayOf(pCtx, nHandle);
        if (!array)
            return false;
        for (size_t i = 0; i < array->size(); i++)
            items.push_back(array->at(i)[0]);
        return true;
    }

    bool StringMapStrings(IPluginContext* pCtx, cell_t nHandle, std::vector<std::pair<std::string, std::string>>& out)
    {
        StringMap* map = MapOf(pCtx, nHandle);
        if (!map)
            return false;
        for (const auto& [key, entry] : map->map)
        {
            if (entry.kind == MapEntry::String)
                out.emplace_back(key, entry.string);
            else if (entry.kind == MapEntry::Cell)
                out.emplace_back(key, std::to_string(entry.cell));
        }
        return true;
    }

    const sp_nativeinfo_t* GetAdtNatives()
    {
        return g_adtNatives;
    }
}
