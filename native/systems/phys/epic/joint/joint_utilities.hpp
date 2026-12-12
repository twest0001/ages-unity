// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/PBDJointConstraintUtilities.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_PHYS_JOINT_UTILITIES_HPP
#define AGES_PHYS_JOINT_UTILITIES_HPP

#include "ages/phys/joint_settings.hpp"
#include "joint_math.hpp"

namespace ages {
namespace phys {
namespace joint {

void GetSphericalAxisDelta(const Vec3& X0, const Vec3& X1, Vec3& Axis, Real& Delta);
void GetCylindricalAxesDeltas(const Rotation3& R0, const Vec3& X0, const Vec3& X1, const int32_t CylinderAxisIndex, Vec3& CylinderAxis, Real& CylinderDelta, Vec3& RadialAxis, Real& RadialDelta);
void GetPlanarAxisDelta(const Rotation3& R0, const Vec3& X0, const Vec3& X1, const int32_t PlaneAxisIndex, Vec3& Axis, Real& Delta);
void DecomposeSwingTwistLocal(const Rotation3& R0, const Rotation3& R1, Rotation3& R01Swing, Rotation3& R01Twist);
void GetSwingTwistAngles(const Rotation3& R0, const Rotation3& R1, Real& TwistAngle, Real& Swing1Angle, Real& Swing2Angle);
Real GetTwistAngle(const Rotation3& InTwist);
void GetTwistAxisAngle(const Rotation3& R0, const Rotation3& R1, Vec3& Axis, Real& Angle);
void GetConeAxisAngleLocal(const Rotation3& R0, const Rotation3& R1, const Real AngleTolerance, Vec3& AxisLocal, Real& Angle);
void GetCircularConeAxisErrorLocal(const Rotation3& R0, const Rotation3& R1, const Real SwingLimit, Vec3& AxisLocal, Real& Error);
void GetEllipticalConeAxisErrorLocal(const Rotation3& R0, const Rotation3& R1, const Real SwingLimitY, const Real SwingLimitZ, Vec3& AxisLocal, Real& Error);
void GetLockedSwingAxisAngle(const Rotation3& R0, const Rotation3& R1, const JointAngularConstraintIndex SwingConstraintIndex, Vec3& Axis, Real& Angle);
void GetDualConeSwingAxisAngle(const Rotation3& R0, const Rotation3& R1, const JointAngularConstraintIndex SwingConstraintIndex, Vec3& Axis, Real& Angle);
void GetSwingAxisAngle(const Rotation3& R0, const Rotation3& R1, const Real AngleTolerance, const JointAngularConstraintIndex SwingConstraintIndex, Vec3& Axis, Real& Angle);
void GetLockedRotationAxes(const Rotation3& R0, const Rotation3& R1, Vec3& Axis0, Vec3& Axis1, Vec3& Axis2);
Real GetConeAngleLimit(const JointSettings& JointSettings, const Vec3& SwingAxisLocal, const Real SwingAngle);
bool GetSoftLinearLimitEnabled(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
bool GetSoftTwistLimitEnabled(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
bool GetSoftSwingLimitEnabled(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetLinearStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetSoftLinearStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetSoftLinearDamping(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetTwistStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetSoftTwistStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetSoftTwistDamping(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetSwingStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetSoftSwingStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetSoftSwingDamping(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetLinearDriveStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings, const int32_t AxisIndex);
Real GetLinearDriveDamping(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings, const int32_t AxisIndex);
Real GetAngularTwistDriveStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetAngularTwistDriveDamping(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetAngularTwistDriveTorqueLimit(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetAngularSwingDriveStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetAngularSwingDriveDamping(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetAngularSwingDriveTorqueLimit(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetAngularSLerpDriveStiffness(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetAngularSLerpDriveDamping(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetLinearProjection(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetAngularProjection(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
bool GetLinearSoftAccelerationMode(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
bool GetAngularSoftAccelerationMode(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
bool GetLinearDriveAccelerationMode(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
bool GetAngularDriveAccelerationMode(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Real GetShockPropagationInvMassScale(const JointSolverSettings& SolverSettings, const JointSettings& JointSettings);
Vec3 ConditionInertia(const Vec3& InI, const Real MaxRatio);
Vec3 ConditionParentInertia(const Vec3& IParent, const Vec3& IChild, const Real MinRatio);
Real ConditionParentMass(const Real MParent, const Real MChild, const Real MinRatio);
void ConditionInverseMassAndInertia(const Real& InInvMParent, const Real& InInvMChild, const Vec3& InInvIParent, const Vec3& InInvIChild, const Real MinParentMassRatio, const Real MaxInertiaRatio, Real& OutInvMParent, Real& OutInvMChild, Vec3& OutInvIParent, Vec3& OutInvIChild);
void ConditionInverseMassAndInertia(Real& InOutInvMParent, Real& InOutInvMChild, Vec3& InOutInvIParent, Vec3& InOutInvIChild, const Real MinParentMassRatio, const Real MaxInertiaRatio);

}  // namespace joint
}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_JOINT_UTILITIES_HPP
