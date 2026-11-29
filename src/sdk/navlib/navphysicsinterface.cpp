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

#include "navphysicsinterface.h"

#include "core/data/gameconfig.h"
#include "core/runtime/shared.h"

#include <dynlibutils/module.hpp>

#include <cstdint>

bool INavPhysicsInterface::Bind()
{
    if (!vTable)
    {
        vTable = DynLibUtils::CModule(g_pSource2Server).GetVirtualTableByName("CNavPhysicsInterface").RCast<void**>();
    }

    return vTable != nullptr;
}

void INavPhysicsInterface::TraceLine(const Vector& vecStart, const Vector& vecEnd, CBaseEntity* pIgnore, uint64 uInteractsWith, uint8 uCollisionGroup, uint8 uObjectSetMask, CGameTrace* pTrace)
{
    if (!Bind())
        return;

    auto *iface = reinterpret_cast<INavPhysicsInterface *>(&vTable);
    iface->Nav_TraceLine(vecStart, vecEnd, pIgnore, uInteractsWith, uCollisionGroup, uObjectSetMask, pTrace);
}

void INavPhysicsInterface::TraceLine(const Vector &vecStart, const Vector &vecEnd, CTraceFilter *pFilter, CGameTrace *pTraceOut)
{
    if (!Bind())
        return;

    auto *iface = reinterpret_cast<INavPhysicsInterface *>(&vTable);
    iface->Nav_TraceLine(vecStart, vecEnd, pFilter, pTraceOut);
}

void INavPhysicsInterface::TraceShape(const Ray_t& ray, const Vector& vecStart, const Vector& vecEnd, CBaseEntity* pIgnore, uint64 uInteractsWith, uint8 uCollisionGroup, uint8 uObjectSetMask, CGameTrace* pTrace)
{
    if (!Bind())
        return;

    auto *iface = reinterpret_cast<INavPhysicsInterface *>(&vTable);
    iface->Nav_TraceShape(ray, vecStart, vecEnd, pIgnore, uInteractsWith, uCollisionGroup, uObjectSetMask, pTrace);
}

void INavPhysicsInterface::TraceShape(const Ray_t &ray, const Vector &vecStart, const Vector &vecEnd, CTraceFilter *pFilter, CGameTrace *pTrace)
{
    if (!Bind())
        return;

    auto *iface = reinterpret_cast<INavPhysicsInterface *>(&vTable);
    iface->Nav_TraceShape(ray, vecStart, vecEnd, pFilter, pTrace);
}

uint64 INavPhysicsInterface::PointContents(const Vector* const pTestPos, uint64 uContentsMask)
{
    if (!Bind())
        return 0;

    auto *iface = reinterpret_cast<INavPhysicsInterface *>(&vTable);
    return iface->Nav_PointContents(pTestPos, uContentsMask);
}

bool INavPhysicsInterface::CheckAreaOverlappingEntity(const CCSNavArea* const pRArea, const CBaseEntity* const pREntity, bool bExtrudeHullHeight)
{
    if (!Bind())
        return false;

    auto *iface = reinterpret_cast<INavPhysicsInterface *>(&vTable);
    return iface->Nav_CheckAreaOverlappingEntity(pRArea, pREntity, bExtrudeHullHeight);
}

void INavPhysicsInterface::GetEntityWorldSpaceAABB(const CBaseEntity* const pREntity, Vector* pMinsOut, Vector* pMaxsOut)
{
    if (!Bind())
        return;

    auto *iface = reinterpret_cast<INavPhysicsInterface *>(&vTable);
    iface->Nav_GetEntityWorldSpaceAABB(pREntity, pMinsOut, pMaxsOut);
}
