// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/ChaosVehicles/ChaosVehiclesCore/Private/SuspensionUtility.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "epic/core/suspension_utility.hpp"

namespace ages {
namespace vehicle {

// For a body held by parallel springs this distributes the mass among them with
// the smallest variance between springs (springs relative to the centre of
// mass, gravity along local -Z). With three or more springs it minimises
// sum((m_i - M/N)^2) subject to
//   sum(x_i m_i) = 0, sum(y_i m_i) = 0, sum(m_i) = M
// by Lagrange multipliers, which reduces to inverting the 3x3 matrix Lt L
// (L's rows are (x_i, y_i, 1)):
//   lambda = (Lt L)^-1 (Lt v - 2 u),  m = (v - L lambda) / 2
// with v = 2 M/N {1, 1, ...} and u = M {0, 0, 1}.
bool SuspensionUtility::ComputeSprungMasses(const SimVec3* MassSpringPositions, int32_t Count, float TotalMass,
                                            float* OutSprungMasses)
{
    if (Count <= 0 || Count > static_cast<int32_t>(AGES_VEHICLE_MAX_WHEELS)) {
        return false;
    }
    for (int32_t Index = 0; Index < Count; ++Index) {
        OutSprungMasses[Index] = 0.f;
    }
    if (!(TotalMass > kSmallNumber)) {
        return false;
    }

    if (Count == 1) {
        OutSprungMasses[0] = TotalMass;
        return true;
    }
    if (Count == 2) {
        // Project the centre of mass onto the line between the springs and split
        // by the ratio of the distances.
        const float AX = MassSpringPositions[0].x;
        const float AY = MassSpringPositions[0].y;
        const float DiffX = MassSpringPositions[1].x - AX;
        const float DiffY = MassSpringPositions[1].y - AY;

        // springs close together: split the mass in two
        const float DistSquared = (DiffX * DiffX) + (DiffY * DiffY);
        const float Dist = sqrt(DistSquared);
        if (Dist <= kSmallNumber) {
            OutSprungMasses[0] = OutSprungMasses[1] = TotalMass * .5f;
            return true;
        }

        const float DistInv = 1.f / Dist;
        const float DirX = DiffX * DistInv;
        const float DirY = DiffY * DistInv;
        const float DirDotA = (DirX * AX) + (DirY * AY);
        // AGES: deviates from 5.9, which gives each spring a share that grows
        // with its own distance from the centre of mass. Here the moments
        // balance: the nearer spring carries the larger share.
        OutSprungMasses[1] = -TotalMass * DirDotA * DistInv;
        OutSprungMasses[0] = TotalMass - OutSprungMasses[1];
        // false: the centre of mass is not between the springs
        return OutSprungMasses[0] >= 0.f && OutSprungMasses[1] >= 0.f;
    }

    const float CountN = static_cast<float>(Count);
    const float CountInverse = 1.f / CountN;
    const float AverageMass = TotalMass * CountInverse;
    float SumX = 0.f;
    float SumY = 0.f;
    float XDotX = 0.f;
    float YDotY = 0.f;
    float XDotY = 0.f;
    for (int32_t Index = 0; Index < Count; ++Index) {
        const float X = MassSpringPositions[Index].x;
        const float Y = MassSpringPositions[Index].y;
        SumX += X;
        SumY += Y;
        XDotX += X * X;
        YDotY += Y * Y;
        XDotY += X * Y;
    }

    // determinant of the system matrix
    // AGES: kept as in 5.9: the last term is XDotY * Count, where the
    // determinant has XDotY^2 * Count; it matters only when XDotY != 0 (a layout
    // not mirrored left to right).
    const float DetLL = (XDotX * YDotY * CountN) + (2.f * XDotY * SumX * SumY) - (YDotY * SumX * SumX)
                        - (XDotX * SumY * SumY) - (XDotY * CountN);

    // false: two springs at the same place
    if (!(DetLL > kSmallNumber || DetLL < -kSmallNumber)) {
        return false;
    }

    const float DetLLInv = 1.f / DetLL;
    const float InvLL00 = ((CountN * YDotY) - (SumY * SumY)) * DetLLInv;
    const float InvLL01 = ((SumX * SumY) - (CountN * XDotY)) * DetLLInv;
    const float InvLL02 = ((SumY * XDotY) - (SumX * YDotY)) * DetLLInv;
    const float InvLL10 = InvLL01;
    const float InvLL11 = ((CountN * XDotX) - (SumX * SumX)) * DetLLInv;
    const float InvLL12 = ((SumX * XDotY) - (SumY * XDotX)) * DetLLInv;
    const float InvLL20 = InvLL02;
    const float InvLL21 = InvLL12;
    const float InvLL22 = ((XDotX * YDotY) - (XDotY * XDotY)) * DetLLInv;

    const float LambdaB0 = 2.f * AverageMass * SumX;
    const float LambdaB1 = 2.f * AverageMass * SumY;
    const float LambdaB2 = (2.f * AverageMass * CountN) - (2.f * TotalMass);
    const float Lambda0 = (InvLL00 * LambdaB0) + (InvLL01 * LambdaB1) + (InvLL02 * LambdaB2);
    const float Lambda1 = (InvLL10 * LambdaB0) + (InvLL11 * LambdaB1) + (InvLL12 * LambdaB2);
    const float Lambda2 = (InvLL20 * LambdaB0) + (InvLL21 * LambdaB1) + (InvLL22 * LambdaB2);

    for (int32_t Index = 0; Index < Count; ++Index) {
        const float X = MassSpringPositions[Index].x;
        const float Y = MassSpringPositions[Index].y;
        const float LLambda = (X * Lambda0) + (Y * Lambda1) + Lambda2;
        OutSprungMasses[Index] = AverageMass - (0.5f * LLambda);
        if (OutSprungMasses[Index] < 0.f) {
            // the centre of mass is outside the area covered by the springs
            return false;
        }
    }
    return true;
}

bool SuspensionUtility::ComputeSprungMasses(const SimVec3* LocalSpringPositions, int32_t Count,
                                            const SimVec3& LocalCenterOfMass, float TotalMass,
                                            float* OutSprungMasses)
{
    if (Count <= 0 || Count > static_cast<int32_t>(AGES_VEHICLE_MAX_WHEELS)) {
        return false;
    }
    SimVec3 MassSpringPositions[AGES_VEHICLE_MAX_WHEELS];
    for (int32_t Index = 0; Index < Count; ++Index) {
        MassSpringPositions[Index] = LocalSpringPositions[Index] - LocalCenterOfMass;
    }
    return ComputeSprungMasses(MassSpringPositions, Count, TotalMass, OutSprungMasses);
}

} // namespace vehicle
} // namespace ages
