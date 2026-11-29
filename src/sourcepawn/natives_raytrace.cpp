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
 * SourcePawn natives for source2mod/trace.inc: Source2ModTrace,
 * TraceOptions / TraceResult and the nav mesh (CCSNavArea), on the core's
 * ray tracing (core/raytrace.cpp).
 */
#include "natives.h"
#include <source2mod/sdk/game/shared/tracefilter.h>
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/raytrace.h"

#include <source2mod/sdk/navlib/navarea.h>
#include <source2mod/sdk/schema/classes/CBaseEntity.h>

#include <sp_callable.h>

#include <cstdlib>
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

        /// An entity argument that may be NULL_ENTITY.
        bool OptionalEntity(IPluginContext* pCtx, cell_t nEntity, CBaseEntity** ppOut)
        {
            bool ok;
            *ppOut = static_cast<CBaseEntity*>(OptionalEntityArg(pCtx, nEntity, &ok));
            return ok;
        }

        Vector ReadVector(IPluginContext* pCtx, cell_t nAddr)
        {
            cell_t* v;
            pCtx->LocalToPhysAddr(nAddr, &v);
            return Vector(sp_ctof(v[0]), sp_ctof(v[1]), sp_ctof(v[2]));
        }

        void WriteVector(IPluginContext* pCtx, cell_t nAddr, const Vector& vecIn)
        {
            cell_t* out;
            pCtx->LocalToPhysAddr(nAddr, &out);
            out[0] = sp_ftoc(vecIn.x);
            out[1] = sp_ftoc(vecIn.y);
            out[2] = sp_ftoc(vecIn.z);
        }

        uint64_t ReadMask(IPluginContext* pCtx, cell_t nAddr)
        {
            cell_t* m;
            pCtx->LocalToPhysAddr(nAddr, &m);
            return static_cast<uint32_t>(m[0]) | (static_cast<uint64_t>(static_cast<uint32_t>(m[1])) << 32);
        }

        void WriteMask(IPluginContext* pCtx, cell_t nAddr, uint64_t nMask)
        {
            cell_t* m;
            pCtx->LocalToPhysAddr(nAddr, &m);
            m[0] = static_cast<cell_t>(static_cast<uint32_t>(nMask));
            m[1] = static_cast<cell_t>(static_cast<uint32_t>(nMask >> 32));
        }

        // ---- TraceOptions / TraceResult --------------------------------------------

        struct ScriptTraceOptions : HandleObject
        {
            TraceOptions options;
        };

        struct ScriptTraceResult : HandleObject
        {
            explicit ScriptTraceResult(TraceResult&& r) : result(std::move(r)) {}
            TraceResult result;
        };

        HandleType OptionsType()
        {
            static const HandleType t = Handles().CreateType("TraceOptions", [](void* p) { delete static_cast<ScriptTraceOptions*>(p); });
            return t;
        }

        HandleType ResultType()
        {
            static const HandleType t = Handles().CreateType("TraceResult", [](void* p) { delete static_cast<ScriptTraceResult*>(p); });
            return t;
        }

        TraceOptions* OptionsOf(IPluginContext* pCtx, cell_t nHandle)
        {
            auto* o = static_cast<ScriptTraceOptions*>(ReadHandle(pCtx, nHandle, OptionsType()));
            return o ? &o->options : nullptr;
        }

        const TraceResult* ResultOf(IPluginContext* pCtx, cell_t nHandle)
        {
            auto* r = static_cast<ScriptTraceResult*>(ReadHandle(pCtx, nHandle, ResultType()));
            return r ? &r->result : nullptr;
        }

        cell_t N_OptionsNew(IPluginContext* pCtx, const cell_t*)
        {
            auto* o = new ScriptTraceOptions();
            const cell_t h = Handles().Create(OptionsType(), o, CallerId(pCtx));
            if (!h)
                delete o;
            return h;
        }

#define S2M_MASK_NATIVES(field)                                                    \
        cell_t N_OptionsSet##field(IPluginContext* ctx, const cell_t* params)      \
        {                                                                          \
            if (TraceOptions* o = OptionsOf(ctx, params[1]))                       \
                o->field = ReadMask(ctx, params[2]);                               \
            return 0;                                                              \
        }                                                                          \
        cell_t N_OptionsGet##field(IPluginContext* ctx, const cell_t* params)      \
        {                                                                          \
            if (TraceOptions* o = OptionsOf(ctx, params[1]))                       \
                WriteMask(ctx, params[2], o->field);                               \
            return 0;                                                              \
        }
        S2M_MASK_NATIVES(InteractsAs)
        S2M_MASK_NATIVES(InteractsWith)
        S2M_MASK_NATIVES(InteractsExclude)
#undef S2M_MASK_NATIVES

#define S2M_RESULT_VECTOR(name)                                                    \
        cell_t N_Result##name(IPluginContext* ctx, const cell_t* params)           \
        {                                                                          \
            if (const TraceResult* r = ResultOf(ctx, params[1]))                   \
                WriteVector(ctx, params[2], r->name());                            \
            return 0;                                                              \
        }
        S2M_RESULT_VECTOR(StartPos)
        S2M_RESULT_VECTOR(EndPos)
        S2M_RESULT_VECTOR(HitPoint)
        S2M_RESULT_VECTOR(Normal)
#undef S2M_RESULT_VECTOR

#define S2M_RESULT_VALUE(name, conv)                                               \
        cell_t N_Result##name(IPluginContext* ctx, const cell_t* params)           \
        {                                                                          \
            const TraceResult* r = ResultOf(ctx, params[1]);                       \
            return r ? conv(r->name()) : 0;                                        \
        }
#define S2M_CELL(v) static_cast<cell_t>(v)
        S2M_RESULT_VALUE(Fraction, sp_ftoc)
        S2M_RESULT_VALUE(HitOffset, sp_ftoc)
        S2M_RESULT_VALUE(DidHit, S2M_CELL)
        S2M_RESULT_VALUE(IsAllSolid, S2M_CELL)
        S2M_RESULT_VALUE(HasExactHit, S2M_CELL)
        S2M_RESULT_VALUE(TriangleIndex, S2M_CELL)
        S2M_RESULT_VALUE(HitboxBoneIndex, S2M_CELL)
        S2M_RESULT_VALUE(Contents, S2M_CELL)
        S2M_RESULT_VALUE(RayType, S2M_CELL)
#undef S2M_CELL
#undef S2M_RESULT_VALUE

        cell_t N_ResultHitEntity(IPluginContext* pCtx, const cell_t* pParams)
        {
            const TraceResult* r = ResultOf(pCtx, pParams[1]);
            return r ? EntityCell(r->HitEntity()) : -1;
        }

        cell_t NewResult(IPluginContext* pCtx, TraceResult&& result)
        {
            auto* r = new ScriptTraceResult(std::move(result));
            const cell_t h = Handles().Create(ResultType(), r, CallerId(pCtx));
            if (!h)
                delete r;
            return h;
        }

        /// The ignore entity and options of a trace call; false after a script error.
        bool TraceArgs(IPluginContext* pCtx, cell_t nIgnore, cell_t nOptions, CBaseEntity** ppEntity, TraceOptions** ppOpts)
        {
            if (!OptionalEntity(pCtx, nIgnore, ppEntity))
                return false;
            *ppOpts = nullptr;
            if (nOptions)
            {
                *ppOpts = OptionsOf(pCtx, nOptions);
                if (!*ppOpts)
                    return false;
            }
            return true;
        }

        // TraceShape(start, angles, ignore, options)
        cell_t N_TraceShape(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ignore;
            TraceOptions* opts;
            if (!TraceArgs(pCtx, pParams[3], pParams[4], &ignore, &opts))
                return 0;
            const Vector a = ReadVector(pCtx, pParams[2]);
            return NewResult(pCtx, raytrace::rayTrace.TraceShape(ReadVector(pCtx, pParams[1]), QAngle(a.x, a.y, a.z), ignore, opts));
        }

        // TraceEndShape(start, end, ignore, options)
        cell_t N_TraceEndShape(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ignore;
            TraceOptions* opts;
            if (!TraceArgs(pCtx, pParams[3], pParams[4], &ignore, &opts))
                return 0;
            return NewResult(pCtx, raytrace::rayTrace.TraceEndShape(ReadVector(pCtx, pParams[1]), ReadVector(pCtx, pParams[2]), ignore, opts));
        }

        // TraceHullShape(start, end, mins, maxs, ignore, options)
        cell_t N_TraceHullShape(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ignore;
            TraceOptions* opts;
            if (!TraceArgs(pCtx, pParams[5], pParams[6], &ignore, &opts))
                return 0;
            return NewResult(pCtx, raytrace::rayTrace.TraceHullShape(ReadVector(pCtx, pParams[1]), ReadVector(pCtx, pParams[2]),
                                                                    ReadVector(pCtx, pParams[3]), ReadVector(pCtx, pParams[4]), ignore, opts));
        }

        // PointContents(pos, mask[2], contents[2])
        cell_t N_TracePointContents(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Vector pos = ReadVector(pCtx, pParams[1]);
            WriteMask(pCtx, pParams[3], raytrace::rayTrace.PointContents(&pos, ReadMask(pCtx, pParams[2])));
            return 0;
        }

        // GetEntityWorldSpaceAABB(entity, mins, maxs)
        cell_t N_TraceGetEntityWorldSpaceAABB(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* entity;
            if (!OptionalEntity(pCtx, pParams[1], &entity))
                return 0;
            if (!entity)
                return pCtx->ThrowNativeError("Entity %d is invalid", pParams[1]);
            Vector mins, maxs;
            raytrace::rayTrace.GetEntityWorldSpaceAABB(entity, &mins, &maxs);
            WriteVector(pCtx, pParams[2], mins);
            WriteVector(pCtx, pParams[3], maxs);
            return 0;
        }

        // TraceShapeEx's filter: the ignore entity as TraceEndShape's, then the
        // script's function for every entity the ray touches.
        class ScriptTraceFilter final : public CTraceFilterSimple
        {
        public:
            ScriptTraceFilter(CBaseEntity* pIgnore, IPluginFunction* pFn, cell_t nData)
                : CTraceFilterSimple(pIgnore), m_fn(pFn), m_data(nData)
            {
                m_bIterateEntities = pFn != nullptr;
            }

            ScriptTraceFilter(IPluginFunction* pFn, cell_t nData) : m_fn(pFn), m_data(nData)
            {
                m_bIterateEntities = pFn != nullptr;
            }

            bool ShouldHitEntity(CEntityInstance* pEntity) override
            {
                if (!m_fn)
                    return true;
                sp::CallArgs args;
                args.PushCell(EntityCell(pEntity));
                args.PushCell(m_data);
                cell_t res = 1;
                Invoke(m_fn, args, &res);
                return res != 0;
            }

        private:
            IPluginFunction* m_fn;
            cell_t m_data;
        };

        // TraceShapeEx(start, end, options, ignore, filter, data, rayType, a, b, radius)
        cell_t N_TraceShapeEx(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ignore;
            TraceOptions* opts;
            if (!TraceArgs(pCtx, pParams[4], pParams[3], &ignore, &opts))
                return 0;
            IPluginFunction* fn = nullptr;
            if (pParams[5] != 0 && pParams[5] != -1)
            {
                fn = pCtx->GetFunctionById(static_cast<funcid_t>(pParams[5]));
                if (!fn)
                    return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[5]);
            }
            ScriptTraceFilter filter = ignore ? ScriptTraceFilter(ignore, fn, pParams[6]) : ScriptTraceFilter(fn, pParams[6]);
            filter.m_nInteractsAs = opts ? opts->InteractsAs : CONTENTS_EMPTY;
            filter.m_nInteractsWith = opts ? opts->InteractsWith : MASK_ALL;
            filter.m_nInteractsExclude = opts ? opts->InteractsExclude : CONTENTS_EMPTY;

            const Vector a = ReadVector(pCtx, pParams[8]);
            const Vector b = ReadVector(pCtx, pParams[9]);
            const float radius = sp_ctof(pParams[10]);
            Ray_t ray;
            switch (pParams[7])
            {
            case RAY_TYPE_SPHERE:
                ray.Init(a, radius);
                break;
            case RAY_TYPE_HULL:
                ray.Init(a, b);
                break;
            case RAY_TYPE_CAPSULE:
                ray.Init(a, b, radius);
                break;
            default:
                break;
            }
            return NewResult(pCtx, raytrace::rayTrace.TraceShapeEx(ReadVector(pCtx, pParams[1]), ReadVector(pCtx, pParams[2]), &filter, &ray));
        }

        // ---- TraceResult: hitbox, surface, shape, body ------------------------------

        cell_t WriteString(IPluginContext* pCtx, cell_t nAddr, cell_t nMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(nAddr, nMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_ResultHitGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            const TraceResult* r = ResultOf(pCtx, pParams[1]);
            return r && r->Hitbox() ? r->Hitbox()->m_nGroupId : -1;
        }

        cell_t N_ResultHitboxIndex(IPluginContext* pCtx, const cell_t* pParams)
        {
            const TraceResult* r = ResultOf(pCtx, pParams[1]);
            return r && r->Hitbox() ? r->Hitbox()->m_nHitBoxIndex : -1;
        }

        cell_t N_ResultHitboxName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const TraceResult* r = ResultOf(pCtx, pParams[1]);
            return WriteString(pCtx, pParams[2], pParams[3], r && r->Hitbox() ? r->Hitbox()->m_name.Get() : "");
        }

        cell_t N_ResultHitboxBoneName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const TraceResult* r = ResultOf(pCtx, pParams[1]);
            return WriteString(pCtx, pParams[2], pParams[3], r && r->Hitbox() ? r->Hitbox()->m_sBoneName.Get() : "");
        }

        cell_t N_ResultSurfaceName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const TraceResult* r = ResultOf(pCtx, pParams[1]);
            return WriteString(pCtx, pParams[2], pParams[3], r && r->Surface() ? r->Surface()->m_name.Get() : "");
        }

        // SurfaceProperties(float physics[6]): friction, elasticity, density, thickness, soft contact frequency, damping ratio.
        cell_t N_ResultSurfacePhysics(IPluginContext* pCtx, const cell_t* pParams)
        {
            const TraceResult* r = ResultOf(pCtx, pParams[1]);
            if (!r || !r->Surface())
                return 0;
            const CPhysSurfacePropertiesPhysics& p = r->Surface()->m_physics;
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[2], &out);
            out[0] = sp_ftoc(p.m_friction);
            out[1] = sp_ftoc(p.m_elasticity);
            out[2] = sp_ftoc(p.m_density);
            out[3] = sp_ftoc(p.m_thickness);
            out[4] = sp_ftoc(p.m_softContactFrequency);
            out[5] = sp_ftoc(p.m_softContactDampingRatio);
            return 1;
        }

#define S2M_SHAPE_MASK(name, field)                                                \
        cell_t N_ResultShape##name(IPluginContext* ctx, const cell_t* params)      \
        {                                                                          \
            if (const TraceResult* r = ResultOf(ctx, params[1]))                   \
                WriteMask(ctx, params[2], r->ShapeAttributes().field);             \
            return 0;                                                              \
        }
        S2M_SHAPE_MASK(InteractsAs, m_nInteractsAs)
        S2M_SHAPE_MASK(InteractsWith, m_nInteractsWith)
        S2M_SHAPE_MASK(InteractsExclude, m_nInteractsExclude)
#undef S2M_SHAPE_MASK

#define S2M_SHAPE_VALUE(name, field)                                               \
        cell_t N_ResultShape##name(IPluginContext* ctx, const cell_t* params)      \
        {                                                                          \
            const TraceResult* r = ResultOf(ctx, params[1]);                       \
            return r ? static_cast<cell_t>(r->ShapeAttributes().field) : 0;        \
        }
        S2M_SHAPE_VALUE(CollisionGroup, m_nCollisionGroup)
        S2M_SHAPE_VALUE(CollisionFunctionMask, m_nCollisionFunctionMask)
        S2M_SHAPE_VALUE(HierarchyId, m_nHierarchyId)
#undef S2M_SHAPE_VALUE

        // BodyTransform(float position[3], float orientation[4])
        cell_t N_ResultBodyTransform(IPluginContext* pCtx, const cell_t* pParams)
        {
            const TraceResult* r = ResultOf(pCtx, pParams[1]);
            if (!r)
                return 0;
            const CTransform& t = r->BodyTransform();
            WriteVector(pCtx, pParams[2], Vector(t.m_vPosition.x, t.m_vPosition.y, t.m_vPosition.z));
            cell_t* q;
            pCtx->LocalToPhysAddr(pParams[3], &q);
            q[0] = sp_ftoc(t.m_orientation.x);
            q[1] = sp_ftoc(t.m_orientation.y);
            q[2] = sp_ftoc(t.m_orientation.z);
            q[3] = sp_ftoc(t.m_orientation.w);
            return 0;
        }

        // ---- CCSNavArea (SchemaObjects: an area stays valid for the map) -----------------

        CCSNavArea* AreaOf(IPluginContext* pCtx, cell_t nHandle)
        {
            if (nHandle == 0)
            {
                pCtx->ThrowNativeError("Null nav area");
                return nullptr;
            }
            return static_cast<CCSNavArea*>(SchemaObjectPointer(pCtx, nHandle));
        }

        cell_t N_NavId(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            return a ? static_cast<cell_t>(a->Id()) : 0;
        }

        template <Vector (*GET)(const CCSNavArea*)>
        cell_t N_NavVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (const CCSNavArea* a = AreaOf(pCtx, pParams[1]))
                WriteVector(pCtx, pParams[2], GET(a));
            return 0;
        }

        Vector NavCenter(const CCSNavArea* a) { return a->Center(); }
        Vector NavNormal(const CCSNavArea* a) { return a->Normal(); }
        Vector NavMin(const CCSNavArea* a) { return a->Min(); }
        Vector NavMax(const CCSNavArea* a) { return a->Max(); }

        template <float (CCSNavArea::*GET)() const>
        cell_t N_NavFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            return a ? sp_ftoc((a->*GET)()) : 0;
        }

        cell_t N_NavGetHeightAtPosition(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            return a ? sp_ftoc(a->GetHeightAtPosition(sp_ctof(pParams[2]), sp_ctof(pParams[3]))) : 0;
        }

        cell_t N_NavContainsPoint(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            return a && a->ContainsPoint(ReadVector(pCtx, pParams[2]), sp_ctof(pParams[3]));
        }

        cell_t N_NavContainsBox(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            return a && a->ContainsBox(ReadVector(pCtx, pParams[2]), ReadVector(pCtx, pParams[3]), sp_ctof(pParams[4]));
        }

        cell_t N_NavIntersectsBox(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            return a && a->IntersectsBox(ReadVector(pCtx, pParams[2]), ReadVector(pCtx, pParams[3]), sp_ctof(pParams[4]));
        }

        cell_t N_NavGetClosestPoint(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (const CCSNavArea* a = AreaOf(pCtx, pParams[1]))
                WriteVector(pCtx, pParams[3], a->GetClosestPoint(ReadVector(pCtx, pParams[2])));
            return 0;
        }

        cell_t N_NavGetDistanceToPoint(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            return a ? sp_ftoc(a->GetDistanceToPoint(ReadVector(pCtx, pParams[2]))) : 0;
        }

        cell_t N_NavGetDistanceSquaredToPoint(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            return a ? sp_ftoc(a->GetDistanceSquaredToPoint(ReadVector(pCtx, pParams[2]))) : 0;
        }

        // GetAllNavAreas() -> ArrayList of CCSNavArea
        cell_t N_NavGetAllNavAreas(IPluginContext* pCtx, const cell_t*)
        {
            std::vector<cell_t> areas;
            for (CCSNavArea* a : CCSNavArea::GetAllNavAreas())
                areas.push_back(SchemaObjectForPointer(a));
            return NewCellList(areas, CallerId(pCtx));
        }

        // GetClosestNavArea(pos, maxDistance = -1.0, &distance)
        cell_t N_NavGetClosestNavArea(IPluginContext* pCtx, const cell_t* pParams)
        {
            float distance = 0.0f;
            CCSNavArea* a = CCSNavArea::GetClosestNavArea(ReadVector(pCtx, pParams[1]), &distance, sp_ctof(pParams[2]));
            if (pParams[0] >= 3)
            {
                cell_t* out;
                pCtx->LocalToPhysAddr(pParams[3], &out);
                *out = sp_ftoc(distance);
            }
            return SchemaObjectForPointer(a);
        }

        cell_t N_NavIsValidNavMesh(IPluginContext*, const cell_t*)
        {
            return CCSNavArea::IsValidNavMesh();
        }

        // Source2ModTrace.CheckAreaOverlappingEntity(area, entity, extrudeHullHeight)
        cell_t N_TraceCheckAreaOverlappingEntity(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCSNavArea* a = AreaOf(pCtx, pParams[1]);
            CBaseEntity* entity;
            if (!a || !OptionalEntity(pCtx, pParams[2], &entity))
                return 0;
            if (!entity)
                return pCtx->ThrowNativeError("Entity %d is invalid", pParams[2]);
            return raytrace::rayTrace.CheckAreaOverlappingEntity(a, entity, pParams[3] != 0);
        }

        const sp_nativeinfo_t g_raytraceNatives[] = {
            { "TraceOptions.TraceOptions", N_OptionsNew },
            { "TraceOptions.SetInteractsAs", N_OptionsSetInteractsAs },
            { "TraceOptions.SetInteractsWith", N_OptionsSetInteractsWith },
            { "TraceOptions.SetInteractsExclude", N_OptionsSetInteractsExclude },
            { "TraceOptions.GetInteractsAs", N_OptionsGetInteractsAs },
            { "TraceOptions.GetInteractsWith", N_OptionsGetInteractsWith },
            { "TraceOptions.GetInteractsExclude", N_OptionsGetInteractsExclude },
            { "TraceResult.StartPos", N_ResultStartPos },
            { "TraceResult.EndPos", N_ResultEndPos },
            { "TraceResult.HitPoint", N_ResultHitPoint },
            { "TraceResult.Normal", N_ResultNormal },
            { "TraceResult.Fraction", N_ResultFraction },
            { "TraceResult.HitOffset", N_ResultHitOffset },
            { "TraceResult.DidHit", N_ResultDidHit },
            { "TraceResult.IsAllSolid", N_ResultIsAllSolid },
            { "TraceResult.HasExactHit", N_ResultHasExactHit },
            { "TraceResult.HitEntity", N_ResultHitEntity },
            { "TraceResult.TriangleIndex", N_ResultTriangleIndex },
            { "TraceResult.HitboxBoneIndex", N_ResultHitboxBoneIndex },
            { "TraceResult.Contents", N_ResultContents },
            { "TraceResult.RayType", N_ResultRayType },
            { "Source2ModTrace.TraceShape", N_TraceShape },
            { "Source2ModTrace.TraceEndShape", N_TraceEndShape },
            { "Source2ModTrace.TraceHullShape", N_TraceHullShape },
            { "Source2ModTrace.PointContents", N_TracePointContents },
            { "Source2ModTrace.GetEntityWorldSpaceAABB", N_TraceGetEntityWorldSpaceAABB },
            { "Source2ModTrace.TraceShapeEx", N_TraceShapeEx },
            { "Source2ModTrace.CheckAreaOverlappingEntity", N_TraceCheckAreaOverlappingEntity },
            { "TraceResult.HitGroup", N_ResultHitGroup },
            { "TraceResult.HitboxIndex", N_ResultHitboxIndex },
            { "TraceResult.HitboxName", N_ResultHitboxName },
            { "TraceResult.HitboxBoneName", N_ResultHitboxBoneName },
            { "TraceResult.SurfaceName", N_ResultSurfaceName },
            { "TraceResult.SurfacePhysics", N_ResultSurfacePhysics },
            { "TraceResult.ShapeInteractsAs", N_ResultShapeInteractsAs },
            { "TraceResult.ShapeInteractsWith", N_ResultShapeInteractsWith },
            { "TraceResult.ShapeInteractsExclude", N_ResultShapeInteractsExclude },
            { "TraceResult.ShapeCollisionGroup", N_ResultShapeCollisionGroup },
            { "TraceResult.ShapeCollisionFunctionMask", N_ResultShapeCollisionFunctionMask },
            { "TraceResult.ShapeHierarchyId", N_ResultShapeHierarchyId },
            { "TraceResult.BodyTransform", N_ResultBodyTransform },
            { "CCSNavArea.Id", N_NavId },
            { "CCSNavArea.Center", N_NavVector<NavCenter> },
            { "CCSNavArea.Normal", N_NavVector<NavNormal> },
            { "CCSNavArea.Min", N_NavVector<NavMin> },
            { "CCSNavArea.Max", N_NavVector<NavMax> },
            { "CCSNavArea.Width", N_NavFloat<&CCSNavArea::Width> },
            { "CCSNavArea.Height", N_NavFloat<&CCSNavArea::Height> },
            { "CCSNavArea.Area2D", N_NavFloat<&CCSNavArea::Area2D> },
            { "CCSNavArea.GetHeightAtPosition", N_NavGetHeightAtPosition },
            { "CCSNavArea.ContainsPoint", N_NavContainsPoint },
            { "CCSNavArea.ContainsBox", N_NavContainsBox },
            { "CCSNavArea.IntersectsBox", N_NavIntersectsBox },
            { "CCSNavArea.GetClosestPoint", N_NavGetClosestPoint },
            { "CCSNavArea.GetDistanceToPoint", N_NavGetDistanceToPoint },
            { "CCSNavArea.GetDistanceSquaredToPoint", N_NavGetDistanceSquaredToPoint },
            { "CCSNavArea.GetAllNavAreas", N_NavGetAllNavAreas },
            { "CCSNavArea.GetClosestNavArea", N_NavGetClosestNavArea },
            { "CCSNavArea.IsValidNavMesh", N_NavIsValidNavMesh },
            { nullptr, nullptr },
        };
    }

    cell_t NewTraceResult(IPluginContext* pCtx, const CGameTrace* pTrace)
    {
        return NewResult(pCtx, TraceResult(pTrace));
    }

    const sp_nativeinfo_t* GetRaytraceNatives()
    {
        return g_raytraceNatives;
    }
}
