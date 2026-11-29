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
#pragma once

#include <vector.h>

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#undef min
#undef max
#endif

namespace vectorextends
{
    inline const Vector VectorZero{0.0f, 0.0f, 0.0f};
    inline const QAngle RotationZero{0.0f, 0.0f, 0.0f};
    inline const Vector StaticTeleportVector{9999999.0f, 8888888.0f, 777777.0f};

    inline Vector Clone(const Vector& vecVector)
    {
        return Vector{vecVector.x, vecVector.y, vecVector.z};
    }

    inline QAngle QClone(const QAngle& angAngle)
    {
        return QAngle{angAngle.x, angAngle.y, angAngle.z};
    }

    inline Vector Adds(const Vector& vecVector, const Vector& vecOther)
    {
        return Vector{vecVector.x + vecOther.x, vecVector.y + vecOther.y, vecVector.z + vecOther.z};
    }

    inline Vector Scale(const Vector& vecVector, float flScale)
    {
        return Vector{vecVector.x * flScale, vecVector.y * flScale, vecVector.z * flScale};
    }

    inline Vector Normalize(const Vector& vecVector)
    {
        float length = vecVector.Length();
        return Vector{vecVector.x / length, vecVector.y / length, vecVector.z / length};
    }

    inline float Distance(const Vector& vecVector, const Vector& vecOther)
    {
        return std::sqrt(
            std::pow(vecVector.x - vecOther.x, 2.0f) +
            std::pow(vecVector.y - vecOther.y, 2.0f) +
            std::pow(vecVector.z - vecOther.z, 2.0f)
        );
    }

    inline float DistanceSquared(const Vector& vecVector, const Vector& vecOther)
    {
        return
            std::pow(vecVector.x - vecOther.x, 2.0f) +
            std::pow(vecVector.y - vecOther.y, 2.0f) +
            std::pow(vecVector.z - vecOther.z, 2.0f);
    }

    inline Vector MakeVectorFromPoints(const Vector& vecPt1, const Vector& vecPt2)
    {
        return Vector{vecPt2.x - vecPt1.x, vecPt2.y - vecPt1.y, vecPt2.z - vecPt1.z};
    }

    inline Vector SubtractVectors(const Vector& vec1, const Vector& vec2)
    {
        return Vector{vec1.x - vec2.x, vec1.y - vec2.y, vec1.z - vec2.z};
    }

    inline Vector NegateVector(const Vector& vecVec)
    {
        return Vector{-vecVec.x, -vecVec.y, -vecVec.z};
    }

    inline float DegToRad(float flDegrees)
    {
        return flDegrees * (static_cast<float>(M_PI) / 180.0f);
    }

    inline float RadToDeg(float flRadians)
    {
        return flRadians * (180.0f / static_cast<float>(M_PI));
    }

    inline bool IsInsideBox(const Vector& vecPlayerVector, const Vector& vecCorner1, const Vector& vecCorner2, float flHeight = 0.0f)
    {
        float minX = std::min(vecCorner1.x, vecCorner2.x);
        float minY = std::min(vecCorner1.y, vecCorner2.y);
        float minZ = std::min(vecCorner1.z, vecCorner2.z);

        float maxX = std::max(vecCorner1.x, vecCorner2.x);
        float maxY = std::max(vecCorner1.y, vecCorner2.y);
        float maxZ = std::max(vecCorner1.z, vecCorner2.z);

        return vecPlayerVector.x >= minX && vecPlayerVector.x <= maxX &&
               vecPlayerVector.y >= minY && vecPlayerVector.y <= maxY &&
               vecPlayerVector.z >= minZ && vecPlayerVector.z <= maxZ + flHeight;
    }

    inline bool IsInsideField(const Vector& vecPlayerVector, const Vector& vecCorner1, const Vector& vecCorner2)
    {
        float minX = std::min(vecCorner1.x, vecCorner2.x);
        float minY = std::min(vecCorner1.y, vecCorner2.y);

        float maxX = std::max(vecCorner1.x, vecCorner2.x);
        float maxY = std::max(vecCorner1.y, vecCorner2.y);

        return vecPlayerVector.x >= minX && vecPlayerVector.x <= maxX &&
               vecPlayerVector.y >= minY && vecPlayerVector.y <= maxY;
    }

    inline float ArcCosine(float flValue)
    {
        return std::acos(flValue);
    }

    inline float GetVectorDotProduct(const Vector& vec1, const Vector& vec2)
    {
        return vec1.x * vec2.x + vec1.y * vec2.y + vec1.z * vec2.z;
    }

    inline float Dot(const Vector& vec1, const Vector& vec2)
    {
        return vec1.x * vec2.x + vec1.y * vec2.y + vec1.z * vec2.z;
    }
}