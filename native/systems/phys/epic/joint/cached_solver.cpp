// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/Joint/PBDJointCachedSolverGaussSeidel.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the SIMD paths are removed (scalar paths only), types renamed, solver-settings
// override fields dropped, trigonometry from joint_math.hpp.
#include "cached_solver.hpp"
#include "joint_utilities.hpp"

#pragma GCC diagnostic ignored "-Wunused-parameter"   // ported signatures keep their parameters
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-variable"

#pragma GCC diagnostic ignored "-Wunused-parameter"   // ported signatures keep their parameters
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-variable"

namespace ages {
namespace phys {
namespace joint {


/** Derived states management */

void CachedJointSolver::InitDerivedState()
{
	InitConnectorXs[0] = X(0) + R(0) * LocalConnectorXs[0].translation;
	InitConnectorXs[1] = X(1) + R(1) * LocalConnectorXs[1].translation;
	InitConnectorRs[0] = R(0) * LocalConnectorXs[0].rotation;
	InitConnectorRs[1] = R(1) * LocalConnectorXs[1].rotation;
	shortest_arc(InitConnectorRs[1], InitConnectorRs[0]);

	ComputeBodyState(0);
	ComputeBodyState(1);

	shortest_arc(ConnectorRs[1], ConnectorRs[0]);

	ConnectorWDts[0] = angular_velocity(InitConnectorRs[0], ConnectorRs[0], 1.0f);
	ConnectorWDts[1] = angular_velocity(InitConnectorRs[1], ConnectorRs[1], 1.0f);

}

void CachedJointSolver::ComputeBodyState(const int32_t BodyIndex)
{
	CurrentPs[BodyIndex] = P(BodyIndex);
	CurrentQs[BodyIndex] = Q(BodyIndex);
	ConnectorXs[BodyIndex] = CurrentPs[BodyIndex] + CurrentQs[BodyIndex] * LocalConnectorXs[BodyIndex].translation;
	ConnectorRs[BodyIndex] = CurrentQs[BodyIndex] * LocalConnectorXs[BodyIndex].rotation;
}

void CachedJointSolver::UpdateDerivedState()
{
	// Kinematic bodies will not be moved, so we don't update derived state during iterations
	if (InvM(0) > kSmallNumber)
	{
		ComputeBodyState(0);
	}
	if (InvM(1) > kSmallNumber)
	{
		ComputeBodyState(1);
	}
	shortest_arc(ConnectorRs[1], ConnectorRs[0]);
}

void CachedJointSolver::UpdateDerivedState(const int32_t BodyIndex)
{
	ComputeBodyState(BodyIndex);
	shortest_arc(ConnectorRs[1], ConnectorRs[0]);
}

bool CachedJointSolver::UpdateIsActive()
{
	// NumActiveConstraints is initialized to -1, so there's no danger of getting invalid LastPs/Qs
	// We also check SolverStiffness mainly for testing when solver stiffness is 0 (so we don't exit immediately)
	if ((NumActiveConstraints >= 0) && (SolverStiffness > 0.0f))
	{
		bool bIsSolved =
			nearly_equal(Body(0).dp(), LastDPs[0], PositionTolerance)
			&& nearly_equal(Body(1).dp(), LastDPs[1], PositionTolerance)
			&& nearly_equal(Body(0).dq(), LastDQs[0], 0.5f * AngleTolerance)
			&& nearly_equal(Body(1).dq(), LastDQs[1], 0.5f * AngleTolerance);
		bIsActive = !bIsSolved;
	}

	LastDPs[0] = Body(0).dp();
	LastDPs[1] = Body(1).dp();
	LastDQs[0] = Body(0).dq();
	LastDQs[1] = Body(1).dq();

	return bIsActive;
}

void CachedJointSolver::Update(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	//UpdateIsActive();
}

void CachedJointSolver::UpdateMass0(const Real& InInvM, const Vec3& InInvIL)
{
	if (Body0().is_dynamic())
	{
		InvMs[0] = InInvM;
		InvIs[0] = world_inertia(CurrentQs[0], InInvIL);
	}
	else
	{
		InvMs[0] = 0;
		InvIs[0] = matrix_zero();
	}
}

void CachedJointSolver::UpdateMass1(const Real& InInvM, const Vec3& InInvIL)
{
	if (Body1().is_dynamic())
	{
		InvMs[1] = InInvM;
		InvIs[1] = world_inertia(CurrentQs[1], InInvIL);
	}
	else
	{
		InvMs[1] = 0;
		InvIs[1] = matrix_zero();
	}
}

void CachedJointSolver::SetShockPropagationScales(const Real InvMScale0, const Real InvMScale1, const Real Dt)
{
	bool bNeedsUpdate = false;
	if (Body0().shock_propagation_scale() != InvMScale0 && Body0().shock_propagation_scale() > 0.0f)
	{
		const Real Mult = InvMScale0 / Body0().shock_propagation_scale();
		InvMs[0] *= Mult;
		InvIs[0] *= Mult;
		Body0().set_shock_propagation_scale(InvMScale0);
		bNeedsUpdate = true;
	}
	if (Body1().shock_propagation_scale() != InvMScale1 && Body1().shock_propagation_scale() > 0.0f)
	{
		const Real Mult = InvMScale1 / Body1().shock_propagation_scale();
		InvMs[1] *= Mult;
		InvIs[1] *= Mult;
		Body1().set_shock_propagation_scale(InvMScale1);
		bNeedsUpdate = true;
	}
	if (bNeedsUpdate)
	{
		for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			if (PositionConstraints.GetValidDatas(ConstraintIndex))
			{
				InitPositionDatasMass(PositionConstraints, ConstraintIndex, Dt);
			}
			if (RotationConstraints.GetValidDatas(ConstraintIndex))
			{
				InitRotationDatasMass(RotationConstraints, ConstraintIndex, Dt);
			}
			if (PositionDrives.GetValidDatas(ConstraintIndex))
			{
				InitPositionDatasMass(PositionDrives, ConstraintIndex, Dt);
			}
			if (RotationDrives.GetValidDatas(ConstraintIndex))
			{
				InitRotationDatasMass(RotationDrives, ConstraintIndex, Dt);
			}
		}
	}
}

/** Main init function to cache datas that could be reused in the apply */

void CachedJointSolver::Init(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings,
	const RigidTransform3& XL0,
	const RigidTransform3& XL1)
{
	LocalConnectorXs[0] = XL0;
	LocalConnectorXs[1] = XL1;

	// \todo(chaos): joint should support parent/child in either order
	SolverBodies[0].set_inv_m_scale(JointSettings.parent_inv_mass_scale);
	SolverBodies[1].set_inv_m_scale(Real(1));
	SolverBodies[0].set_inv_i_scale(JointSettings.parent_inv_mass_scale);
	SolverBodies[1].set_inv_i_scale(Real(1));
	SolverBodies[0].set_shock_propagation_scale(Real(1));
	SolverBodies[1].set_shock_propagation_scale(Real(1));

	// Tolerances are positional errors below visible detection. But in PBD the errors
	// we leave behind get converted to velocity, so we need to ensure that the resultant
	// movement from that erroneous velocity is less than the desired position tolerance.
	// Assume that the tolerances were defined for a 60Hz simulation, then it must be that
	// the position error is less than the position change from constant external forces
	// (e.g., gravity). So, we are saying that the tolerance was chosen because the position
	// error is less that F.dt^2. We need to scale the tolerance to work at our current dt.
	const Real ToleranceScale = min_r(1.f, 60.f * 60.f * Dt * Dt);
	PositionTolerance = ToleranceScale * SolverSettings.position_tolerance;
	AngleTolerance = ToleranceScale * SolverSettings.angle_tolerance;

	NumActiveConstraints = -1;
	bIsActive = true;
	bIsBroken = false;
	bIsViolating = false;
	bUsePositionBasedDrives = SolverSettings.use_position_based_drives;

	SolverStiffness = 1.0f;

	InitDerivedState();

	// Set the mass and inertia.
	// If enabled, adjust the mass so that we limit the maximum mass and inertia ratios
	Real ConditionedInvMs[2] =
	{
		Body0().inv_m(),
		Body1().inv_m()
	};
	Vec3 ConditionedInvILs[2] =
	{
		Body0().inv_i_local(),
		Body1().inv_i_local()
	};
	if (JointSettings.mass_conditioning_enabled)
	{
		ConditionInverseMassAndInertia(Body0().inv_m(), Body1().inv_m(), Body0().inv_i_local(), Body1().inv_i_local(), SolverSettings.min_parent_mass_ratio, SolverSettings.max_inertia_ratio, ConditionedInvMs[0], ConditionedInvMs[1], ConditionedInvILs[0], ConditionedInvILs[1]);
	}
	UpdateMass0(ConditionedInvMs[0], ConditionedInvILs[0]);
	UpdateMass1(ConditionedInvMs[1], ConditionedInvILs[1]);

	// Cache all the informations for the position and rotation constraints
	const bool bResetLambdas = true;	// zero accumulators on full init
	InitPositionConstraints(Dt, SolverSettings, JointSettings, bResetLambdas);
	InitRotationConstraints(Dt, SolverSettings, JointSettings, bResetLambdas);

	InitPositionDrives(Dt, SolverSettings, JointSettings);
	InitRotationDrives(Dt, SolverSettings, JointSettings);

	LastDPs[0] = vec3_zero();
	LastDPs[1] = vec3_zero();
	LastDQs[0] = vec3_zero();
	LastDQs[1] = vec3_zero();
}

void CachedJointSolver::InitProjection(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	const Real LinearProjection = GetLinearProjection(SolverSettings, JointSettings);
	const Real AngularProjection = GetAngularProjection(SolverSettings, JointSettings);
	const bool bHasLinearProjection = JointSettings.projection_enabled && ((LinearProjection > 0) || (JointSettings.teleport_distance > 0));
	// Teleport angle is not implemented in this linear solver, not need to initialize rotation for teleport. 
	const bool bHasAngularProjection = JointSettings.projection_enabled && ((AngularProjection > 0) /*|| (JointSettings.teleport_angle > 0)*/);

	if (bHasLinearProjection || bHasAngularProjection)
	{
		ComputeBodyState(0);
		ComputeBodyState(1);

		shortest_arc(ConnectorRs[1], ConnectorRs[0]);

		// Fake spherical inertia for angular projection (avoid cost of recomputing inertia at current world space rotation)
		InvMs[0] = 0;
		InvIs[0] = matrix_zero();
		InvMs[1] = Body1().inv_m();
		InvIs[1] = matrix_diagonal(vec3_splat(min_component(Body1().inv_i_local())));

		// We are reusing the constraints for projection but we don't want to reset the accumulated corrections
		const bool bResetLambdas = false;

		if (bHasLinearProjection)
		{
			InitPositionConstraints(Dt, SolverSettings, JointSettings, bResetLambdas);
		}

		if (bHasAngularProjection)
		{
			InitRotationConstraints(Dt, SolverSettings, JointSettings, bResetLambdas);
		}
	}
}

void CachedJointSolver::Deinit()
{
	SolverBodies[0].reset();
	SolverBodies[1].reset();
}

/** Main Apply function to solve all the constraint*/

void CachedJointSolver::ApplyConstraints(
	const Real Dt,
	const Real InSolverStiffness,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	NumActiveConstraints = 0;
	SolverStiffness = InSolverStiffness;

	if (SolverSettings.solve_position_last)
	{
		ApplyRotationConstraints(Dt);
		ApplyPositionConstraints(Dt);

		ApplyRotationDrives(Dt);
		ApplyPositionDrives(Dt);
	}
	else
	{
		ApplyPositionConstraints(Dt);
		ApplyRotationConstraints(Dt);

		ApplyPositionDrives(Dt);
		ApplyRotationDrives(Dt);
	}
}

void CachedJointSolver::ApplyVelocityConstraints(
	const Real Dt,
	const Real InSolverStiffness,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	SolverStiffness = InSolverStiffness;

	// This is used for the QuasiPbd solver. If the Pbd step applied impulses to
	// correct position errors, it will have introduced a velocity equal to the 
	// correction divided by the timestep. We ensure that the velocity constraints
	// (including restitution) are also enforced. This also prevents any position
	// errors from the previous frame getting converted into energy.

	if (SolverSettings.solve_position_last)
	{
		ApplyAngularVelocityConstraints();
		ApplyLinearVelocityConstraints();

		ApplyRotationVelocityDrives(Dt);
		ApplyPositionVelocityDrives(Dt);
	}
	else
	{
		ApplyLinearVelocityConstraints();
		ApplyAngularVelocityConstraints();

		ApplyPositionVelocityDrives(Dt);
		ApplyRotationVelocityDrives(Dt);
	}
}

/** UTILS FOR POSITION CONSTRAINT **************************************************************************************/

inline bool ExtractLinearMotion(const JointSettings& JointSettings,
	Bool3& bLinearLocked, Bool3& bLinearLimited)
{
	bool bHasPositionConstraints =
		(JointSettings.linear_motion_types[0] != JointMotionType::Free)
		|| (JointSettings.linear_motion_types[1] != JointMotionType::Free)
		|| (JointSettings.linear_motion_types[2] != JointMotionType::Free);
	if (!bHasPositionConstraints)
	{
		return false;
	}

	const JointMotionType (&LinearMotion)[3] = JointSettings.linear_motion_types;
	bLinearLocked =
	{
		(LinearMotion[0] == JointMotionType::Locked),
		(LinearMotion[1] == JointMotionType::Locked),
		(LinearMotion[2] == JointMotionType::Locked),
	};
	bLinearLimited =
	{
		(LinearMotion[0] == JointMotionType::Limited),
		(LinearMotion[1] == JointMotionType::Limited),
		(LinearMotion[2] == JointMotionType::Limited),
	};
	return true;
}

/** INIT POSITION CONSTRAINT ******************************************************************************************/

void CachedJointSolver::InitPositionConstraints(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings,
	const bool bResetLambdas)
{
	PositionConstraints.SetValidDatas(0, false);
	PositionConstraints.SetValidDatas(1, false);
	PositionConstraints.SetValidDatas(2, false);

	Bool3 bLinearLocked, bLinearLimited;
	if (!ExtractLinearMotion(JointSettings, bLinearLocked, bLinearLimited))
		return;

	PositionConstraints.bAccelerationMode = GetLinearSoftAccelerationMode(SolverSettings, JointSettings);

	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			PositionConstraints.InitDatas(ConstraintIndex, bLinearLimited[ConstraintIndex] &&
				GetSoftLinearLimitEnabled(SolverSettings, JointSettings),
				GetSoftLinearStiffness(SolverSettings, JointSettings),
				GetSoftLinearDamping(SolverSettings, JointSettings),
				GetLinearStiffness(SolverSettings, JointSettings),
				bResetLambdas);
		}
	

	const JointMotionType (&LinearMotion)[3] = JointSettings.linear_motion_types;

	if (bLinearLocked[0] || bLinearLocked[1] || bLinearLocked[2])
	{
		// Process locked constraints
			InitLockedPositionConstraint(JointSettings, Dt, LinearMotion);
		
	}
	if (bLinearLimited[0] || bLinearLimited[1] || bLinearLimited[2])
	{
		// Process limited constraints
		if (bLinearLimited[0] && bLinearLimited[1] && bLinearLimited[2])
		{
			// Spherical constraint
			InitSphericalPositionConstraint(JointSettings, Dt);
		}
		else if (bLinearLimited[1] && bLinearLimited[2])
		{
			// Cylindrical constraint along X axis
			InitCylindricalPositionConstraint(JointSettings, Dt, 0);
		}
		else if (bLinearLimited[0] && bLinearLimited[2])
		{
			// Cylindrical constraint along Y axis
			InitCylindricalPositionConstraint(JointSettings, Dt, 1);
		}
		else if (bLinearLimited[0] && bLinearLimited[1])
		{
			// Cylindrical constraint along Z axis
			InitCylindricalPositionConstraint(JointSettings, Dt, 2);
		}
		else if (bLinearLimited[0])
		{
			// Planar constraint along X axis
			InitPlanarPositionConstraint(JointSettings, Dt, 0);
		}
		else if (bLinearLimited[1])
		{
			// Planar constraint along Y axis
			InitPlanarPositionConstraint(JointSettings, Dt, 1);
		}
		else if (bLinearLimited[2])
		{
			// Planar constraint along Z axis
			InitPlanarPositionConstraint(JointSettings, Dt, 2);
		}
	}
}

void CachedJointSolver::InitPositionDatasMass(
	AxisConstraintData& PositionDatas,
	const int32_t ConstraintIndex,
	const Real Dt)
{
	const Vec3 AngularAxis0 = cross(PositionDatas.Data.ConstraintArms[ConstraintIndex][0], PositionDatas.Data.ConstraintAxis[ConstraintIndex]);
	const Vec3 AngularAxis1 = cross(PositionDatas.Data.ConstraintArms[ConstraintIndex][1], PositionDatas.Data.ConstraintAxis[ConstraintIndex]);
	const Vec3 IA0 = mul(InvI(0), AngularAxis0);
	const Vec3 IA1 = mul(InvI(1), AngularAxis1);
	const Real II0 = dot(AngularAxis0, IA0);
	const Real II1 = dot(AngularAxis1, IA1);

	PositionDatas.UpdateMass(ConstraintIndex, IA0, IA1, InvM(0) + II0 + InvM(1) + II1, Dt, bUsePositionBasedDrives);
}

void CachedJointSolver::SetInitConstraintVelocity(
	const Vec3& ConstraintArm0,
	const Vec3& ConstraintArm1)

{
	const Vec3 CV0 = V(0) + cross(W(0), ConstraintArm0);
	const Vec3 CV1 = V(1) + cross(W(1), ConstraintArm1);
	const Vec3 CV = CV1 - CV0;
	InitConstraintVelocity = CV;
}

void CachedJointSolver::InitPositionConstraintDatas(
	const int32_t ConstraintIndex,
	const Vec3& ConstraintAxis,
	const Real& ConstraintDelta,
	const Real ConstraintRestitution,
	const Real Dt,
	const Real ConstraintLimit,
	const JointMotionType JointType,
	const Vec3& ConstraintArm0,
	const Vec3& ConstraintArm1)
{
	const Vec3 LocalAxis = (ConstraintDelta < 0.0f) ? -ConstraintAxis : ConstraintAxis;
	const Real LocalDelta = (ConstraintDelta < 0.0f) ? -ConstraintDelta : ConstraintDelta;

	PositionConstraints.SetMotionType(ConstraintIndex, JointType);

	if (JointType == JointMotionType::Locked)
	{
		PositionConstraints.Data.ConstraintLimits[ConstraintIndex] = 0.0f;
		PositionConstraints.UpdateDatas(ConstraintIndex, LocalAxis, LocalDelta,
			0.0, false, ConstraintArm0, ConstraintArm1);
	}
	else if (JointType == JointMotionType::Limited)
	{
		PositionConstraints.Data.ConstraintLimits[ConstraintIndex] = ConstraintLimit;
		PositionConstraints.UpdateDatas(ConstraintIndex, LocalAxis, LocalDelta,
			ConstraintRestitution, true, ConstraintArm0, ConstraintArm1);
	}

	InitConstraintAxisLinearVelocities[ConstraintIndex] = dot(InitConstraintVelocity, LocalAxis);

	InitPositionDatasMass(PositionConstraints, ConstraintIndex, Dt);
}

void CachedJointSolver::InitLockedPositionConstraint(
	const JointSettings& JointSettings,
	const Real Dt,
	const JointMotionType (&LinearMotion)[3])
{
	Vec3 ConstraintArm0 = ConnectorXs[1] - CurrentPs[0];
	const Vec3 ConstraintArm1 = ConnectorXs[1] - CurrentPs[1];

	const Vec3 DX = ConnectorXs[1] - ConnectorXs[0];
	const Rotation3& R0M = ConnectorRs[0];
	Vec3 CX = vec3_zero();

	// For a locked constraint we try to match an exact constraint, 
	// it is why we are adding back the constraint projection along each axis.
	// If the 3 axis are locked the constraintarm0 is then ConnectorXs[0] - CurrentPs[0];
	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
	{
		if (LinearMotion[ConstraintIndex] == JointMotionType::Locked)
		{
			const Vec3 ConstraintAxis = rotation_axis(R0M, ConstraintIndex);
			CX[ConstraintIndex] = dot(DX, ConstraintAxis);
			ConstraintArm0 -= ConstraintAxis * CX[ConstraintIndex];

		}
	}

	SetInitConstraintVelocity(ConstraintArm0, ConstraintArm1);

	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
	{
		if (LinearMotion[ConstraintIndex] == JointMotionType::Locked)
		{
			const Vec3 ConstraintAxis = rotation_axis(R0M, ConstraintIndex);
			InitPositionConstraintDatas(ConstraintIndex, ConstraintAxis, CX[ConstraintIndex], 0.0, Dt,
				0.0, JointMotionType::Locked, ConstraintArm0, ConstraintArm1);
		}
	}
}

void CachedJointSolver::InitSphericalPositionConstraint(
	const JointSettings& JointSettings,
	const Real Dt)
{
	Vec3 SphereAxis0;
	Real SphereDelta0;
	GetSphericalAxisDelta(ConnectorXs[0], ConnectorXs[1], SphereAxis0, SphereDelta0);

	const Vec3 SphereAxis1 = (abs_r(abs_r(dot_with(SphereAxis0, Vec3(1, 0, 0)) - 1.0)) > kSmallNumber) ? cross_with(SphereAxis0, Vec3(1, 0, 0)) :
		(abs_r(abs_r(dot_with(SphereAxis0, Vec3(0, 1, 0)) - 1.0)) > kSmallNumber) ? cross_with(SphereAxis0, Vec3(0, 1, 0)) : cross_with(SphereAxis0, Vec3(0, 0, 1));
	const Vec3 SphereAxis2 = cross_with(SphereAxis0, SphereAxis1);

	// Using Connector1 for both conserves angular momentum and avoid having 
	// too much torque applied onto the COM. But can only be used for limited constraints
	const Vec3 ConstraintArm0 = ConnectorXs[1] - CurrentPs[0];
	const Vec3 ConstraintArm1 = ConnectorXs[1] - CurrentPs[1];

	SetInitConstraintVelocity(ConstraintArm0, ConstraintArm1);

	InitPositionConstraintDatas(0, SphereAxis0, SphereDelta0, JointSettings.linear_restitution, Dt,
		JointSettings.linear_limit, JointMotionType::Limited, ConstraintArm0, ConstraintArm1);

	// SphereAxis0 being the direction axis, the geometric error for the 2 other axis are 0
	// We need to add these 2 constraints for a linear solver to avoid drifting away in
	//  the other directions while solving. For a non linear solver since we are recomputing 
	// the main direction at each time we don't need that
	InitPositionConstraintDatas(1, SphereAxis1, 0.0, JointSettings.linear_restitution, Dt,
		JointSettings.linear_limit, JointMotionType::Limited, ConstraintArm0, ConstraintArm1);

	InitPositionConstraintDatas(2, SphereAxis2, 0.0, JointSettings.linear_restitution, Dt,
		JointSettings.linear_limit, JointMotionType::Limited, ConstraintArm0, ConstraintArm1);
}

void CachedJointSolver::InitCylindricalPositionConstraint(
	const JointSettings& JointSettings,
	const Real Dt,
	const int32_t AxisIndex)
{
	Vec3 PlaneAxis, RadialAxis0;
	Real PlaneDelta, RadialDelta0;
	GetCylindricalAxesDeltas(ConnectorRs[0], ConnectorXs[0], ConnectorXs[1],
		AxisIndex, PlaneAxis, PlaneDelta, RadialAxis0, RadialDelta0);

	const Vec3 RadialAxis1 = cross_with(PlaneAxis, RadialAxis0);
	const Real RadialDelta1 = dot(ConnectorXs[1] - ConnectorXs[0], RadialAxis1);

	const Vec3 ConstraintArm0 = ConnectorXs[1] - CurrentPs[0];
	const Vec3 ConstraintArm1 = ConnectorXs[1] - CurrentPs[1];

	SetInitConstraintVelocity(ConstraintArm0, ConstraintArm1);

	InitPositionConstraintDatas((AxisIndex + 1) % 3, RadialAxis0, RadialDelta0, JointSettings.linear_restitution, Dt,
		JointSettings.linear_limit, JointMotionType::Limited, ConstraintArm0, ConstraintArm1);

	InitPositionConstraintDatas((AxisIndex + 2) % 3, RadialAxis1, RadialDelta1, JointSettings.linear_restitution, Dt,
		JointSettings.linear_limit, JointMotionType::Limited, ConstraintArm0, ConstraintArm1);
}

void CachedJointSolver::InitPlanarPositionConstraint(
	const JointSettings& JointSettings,
	const Real Dt,
	const int32_t AxisIndex)
{
	Vec3 PlaneAxis;
	Real PlaneDelta;
	GetPlanarAxisDelta(ConnectorRs[0], ConnectorXs[0], ConnectorXs[1], AxisIndex, PlaneAxis, PlaneDelta);

	const Vec3 ConstraintArm0 = ConnectorXs[1] - CurrentPs[0];
	const Vec3 ConstraintArm1 = ConnectorXs[1] - CurrentPs[1];

	SetInitConstraintVelocity(ConstraintArm0, ConstraintArm1);

	InitPositionConstraintDatas(AxisIndex, PlaneAxis, PlaneDelta, JointSettings.linear_restitution, Dt,
		JointSettings.linear_limit, JointMotionType::Limited, ConstraintArm0, ConstraintArm1);
}

/** APPLY POSITION CONSTRAINT *****************************************************************************************/

void CachedJointSolver::ApplyPositionConstraints(
	const Real Dt)
{
	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			if (PositionConstraints.GetValidDatas(ConstraintIndex))
			{
				ApplyAxisPositionConstraint(ConstraintIndex, Dt);
			}
		}
	
}

void CachedJointSolver::SolvePositionConstraintDelta(
	const int32_t ConstraintIndex,
	const Real DeltaLambda,
	const AxisConstraintData& ConstraintDatas)
{
	const Vec3 DX = ConstraintDatas.Data.ConstraintAxis[ConstraintIndex] * DeltaLambda;

	if (Body(0).is_dynamic())
	{
		const Vec3 DP0 = InvM(0) * DX;
		const Vec3 DR0 = ConstraintDatas.Data.ConstraintDRAxis[ConstraintIndex][0] * DeltaLambda;
		ApplyPositionDelta(0, DP0);
		ApplyRotationDelta(0, DR0);
	}
	if (Body(1).is_dynamic())
	{
		const Vec3 DP1 = -InvM(1) * DX;
		const Vec3 DR1 = ConstraintDatas.Data.ConstraintDRAxis[ConstraintIndex][1] * DeltaLambda;
		ApplyPositionDelta(1, DP1);
		ApplyRotationDelta(1, DR1);
	}

	++NumActiveConstraints;
}

void CachedJointSolver::SolvePositionConstraintHard(
	const int32_t ConstraintIndex,
	const Real DeltaConstraint)
{
	const Real DeltaLambda = SolverStiffness * PositionConstraints.Data.ConstraintHardStiffness[ConstraintIndex] * DeltaConstraint /
		PositionConstraints.Data.ConstraintHardIM[ConstraintIndex];

	PositionConstraints.Data.ConstraintLambda[ConstraintIndex] += DeltaLambda;
	SolvePositionConstraintDelta(ConstraintIndex, DeltaLambda, PositionConstraints);
}

void CachedJointSolver::SolvePositionConstraintSoft(
	const int32_t ConstraintIndex,
	const Real DeltaConstraint,
	const Real Dt,
	const Real TargetVel)
{
	Real VelDt = 0;
	if (PositionConstraints.Data.ConstraintSoftDamping[ConstraintIndex] > kKindaSmallNumber)
	{
		const Vec3 V0Dt = velocity_between(InitConnectorXs[0], ConnectorXs[0] + Body(0).dp() + cross(Body(0).dq(), PositionConstraints.Data.ConstraintArms[ConstraintIndex][0]), 1.0f);
		const Vec3 V1Dt = velocity_between(InitConnectorXs[1], ConnectorXs[1] + Body(1).dp() + cross(Body(1).dq(), PositionConstraints.Data.ConstraintArms[ConstraintIndex][1]), 1.0f);
		VelDt = TargetVel * Dt + dot(V0Dt - V1Dt, PositionConstraints.Data.ConstraintAxis[ConstraintIndex]);
	}

	const Real DeltaLambda = SolverStiffness * (PositionConstraints.Data.ConstraintSoftStiffness[ConstraintIndex] * DeltaConstraint - PositionConstraints.Data.ConstraintSoftDamping[ConstraintIndex] * VelDt - PositionConstraints.Data.ConstraintLambda[ConstraintIndex]) /
		PositionConstraints.Data.ConstraintSoftIM[ConstraintIndex];
	PositionConstraints.Data.ConstraintLambda[ConstraintIndex] += DeltaLambda;

	SolvePositionConstraintDelta(ConstraintIndex, DeltaLambda, PositionConstraints);
}

void CachedJointSolver::ApplyAxisPositionConstraint(
	const int32_t ConstraintIndex, const Real Dt)
{

	const Vec3 CX = Body(1).dp() - Body(0).dp() +
		cross(Body(1).dq(), PositionConstraints.Data.ConstraintArms[ConstraintIndex][1]) -
		cross(Body(0).dq(), PositionConstraints.Data.ConstraintArms[ConstraintIndex][0]);

	Real DeltaPosition = PositionConstraints.Data.ConstraintCX[ConstraintIndex] + dot(CX, PositionConstraints.Data.ConstraintAxis[ConstraintIndex]);

	bool NeedsSolve = false;
	if (PositionConstraints.GetLimitsCheck(ConstraintIndex))
	{
		if (DeltaPosition > PositionConstraints.Data.ConstraintLimits[ConstraintIndex])
		{
			DeltaPosition -= PositionConstraints.Data.ConstraintLimits[ConstraintIndex];
			NeedsSolve = true;
		}
		else if (DeltaPosition < -PositionConstraints.Data.ConstraintLimits[ConstraintIndex])
		{
			DeltaPosition += PositionConstraints.Data.ConstraintLimits[ConstraintIndex];
			NeedsSolve = true;
		}
	}
	if (!PositionConstraints.GetLimitsCheck(ConstraintIndex) || (PositionConstraints.GetLimitsCheck(ConstraintIndex) && NeedsSolve && abs_r(DeltaPosition) > PositionTolerance))
	{
		if ((PositionConstraints.GetMotionType(ConstraintIndex) == JointMotionType::Limited) && PositionConstraints.GetSoftLimit(ConstraintIndex))
		{
			SolvePositionConstraintSoft(ConstraintIndex, DeltaPosition, Dt, 0.0f);
		}
		else if (PositionConstraints.GetMotionType(ConstraintIndex) != JointMotionType::Free)
		{
			SolvePositionConstraintHard(ConstraintIndex, DeltaPosition);
		}
	}
}

/** APPLY LINEAR VELOCITY *********************************************************************************************/

void CachedJointSolver::ApplyLinearVelocityConstraints()
{
	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			if (PositionConstraints.GetValidDatas(ConstraintIndex) && !PositionConstraints.GetSoftLimit(ConstraintIndex))
			{
				ApplyAxisVelocityConstraint(ConstraintIndex);
			}
		}
	
}

void CachedJointSolver::SolveLinearVelocityConstraint(
	const int32_t ConstraintIndex,
	const Real TargetVel)
{
	const Vec3 CV0 = V(0) + cross(W(0), PositionConstraints.Data.ConstraintArms[ConstraintIndex][0]);
	const Vec3 CV1 = V(1) + cross(W(1), PositionConstraints.Data.ConstraintArms[ConstraintIndex][1]);
	const Vec3 CV = CV1 - CV0;

	const Real DeltaLambda = SolverStiffness * PositionConstraints.Data.ConstraintHardStiffness[ConstraintIndex] *
		(dot(CV, PositionConstraints.Data.ConstraintAxis[ConstraintIndex]) - TargetVel) / PositionConstraints.Data.ConstraintHardIM[ConstraintIndex];

	// @todo(chaos): We should be adding to the net positional impulse here
	//PositionConstraints.Data.ConstraintLambda[ConstraintIndex] += DeltaLambda * Dt;

	const Vec3 MDV = DeltaLambda * PositionConstraints.Data.ConstraintAxis[ConstraintIndex];

	if (Body(0).is_dynamic())
	{
		const Vec3 DV0 = InvM(0) * MDV;
		const Vec3 DW0 = PositionConstraints.Data.ConstraintDRAxis[ConstraintIndex][0] * DeltaLambda;

		Body(0).apply_velocity_delta(DV0, DW0);
	}
	if (Body(1).is_dynamic())
	{
		const Vec3 DV1 = -InvM(1) * MDV;
		const Vec3 DW1 = PositionConstraints.Data.ConstraintDRAxis[ConstraintIndex][1] * DeltaLambda;

		Body(1).apply_velocity_delta(DV1, DW1);
	}
}

void CachedJointSolver::ApplyAxisVelocityConstraint(
	const int32_t ConstraintIndex)
{
	// Apply restitution for limited joints when we have exceeded the limits
	// We also drive the velocity to zero for locked constraints (ignoring restitution)
	if (abs_r(PositionConstraints.Data.ConstraintLambda[ConstraintIndex]) > kSmallNumber)
	{
		Real TargetVel = 0.0f;
		const Real Restitution = PositionConstraints.ConstraintRestitution[ConstraintIndex];
		const bool bIsLimited = (PositionConstraints.GetMotionType(ConstraintIndex) == JointMotionType::Limited);
		if (bIsLimited && (Restitution != 0.0f))
		{
			const Real InitVel = InitConstraintAxisLinearVelocities[ConstraintIndex];
			const Real Threshold = kJointLinearVelocityThresholdToApplyRestitution;
			TargetVel = (InitVel > Threshold) ? -Restitution * InitVel : 0.0f;
		}
		SolveLinearVelocityConstraint(ConstraintIndex, TargetVel);
	}
}

/** UTILS FOR ROTATION CONSTRAINT **************************************************************************************/

bool ExtractAngularMotion(const JointSettings& JointSettings,
	Bool3& bAngularLocked, Bool3& bAngularLimited, Bool3& bAngularFree)
{
	bool bHasRotationConstraints =
		(JointSettings.angular_motion_types[0] != JointMotionType::Free)
		|| (JointSettings.angular_motion_types[1] != JointMotionType::Free)
		|| (JointSettings.angular_motion_types[2] != JointMotionType::Free);
	if (!bHasRotationConstraints)
	{
		return false;
	}

	const JointMotionType (&AngularMotion)[3] = JointSettings.angular_motion_types;
	bAngularLocked =
	{
		(AngularMotion[0] == JointMotionType::Locked),
		(AngularMotion[1] == JointMotionType::Locked),
		(AngularMotion[2] == JointMotionType::Locked),
	};
	bAngularLimited =
	{
		(AngularMotion[0] == JointMotionType::Limited),
		(AngularMotion[1] == JointMotionType::Limited),
		(AngularMotion[2] == JointMotionType::Limited),
	};
	bAngularFree =
	{
		(AngularMotion[0] == JointMotionType::Free),
		(AngularMotion[1] == JointMotionType::Free),
		(AngularMotion[2] == JointMotionType::Free),
	};
	return true;
}

/** INIT ROTATION CONSTRAINT ******************************************************************************************/

void CachedJointSolver::InitRotationConstraints(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings,
	const bool bResetLambdas)
{
	RotationConstraints.SetValidDatas(0, false);
	RotationConstraints.SetValidDatas(1, false);
	RotationConstraints.SetValidDatas(2, false);

	Bool3 bAngularLocked, bAngularLimited, bAngularFree;
	if (!ExtractAngularMotion(JointSettings, bAngularLocked, bAngularLimited, bAngularFree))
		return;

	RotationConstraints.bAccelerationMode = GetAngularSoftAccelerationMode(SolverSettings, JointSettings);

		GetSoftTwistLimitEnabled(SolverSettings, JointSettings) && GetSoftSwingLimitEnabled(SolverSettings, JointSettings);

	const int32_t TW = (int32_t)JointAngularConstraintIndex::Twist;
		const int32_t S1 = (int32_t)JointAngularConstraintIndex::Swing1;
		const int32_t S2 = (int32_t)JointAngularConstraintIndex::Swing2;

		RotationConstraints.InitDatas(TW, GetSoftTwistLimitEnabled(SolverSettings, JointSettings) && !bAngularLocked[TW],
			GetSoftTwistStiffness(SolverSettings, JointSettings),
			GetSoftTwistDamping(SolverSettings, JointSettings),
			GetTwistStiffness(SolverSettings, JointSettings),
			bResetLambdas);

		RotationConstraints.InitDatas(S1, GetSoftSwingLimitEnabled(SolverSettings, JointSettings) && !bAngularLocked[S1],
			GetSoftSwingStiffness(SolverSettings, JointSettings),
			GetSoftSwingDamping(SolverSettings, JointSettings),
			GetSwingStiffness(SolverSettings, JointSettings),
			bResetLambdas);

		RotationConstraints.InitDatas(S2, GetSoftSwingLimitEnabled(SolverSettings, JointSettings) && !bAngularLocked[S2],
			GetSoftSwingStiffness(SolverSettings, JointSettings),
			GetSoftSwingDamping(SolverSettings, JointSettings),
			GetSwingStiffness(SolverSettings, JointSettings),
			bResetLambdas);

		const Vec3 Twist0 = ConnectorRs[0] * JointConstants::twist_axis();
		const Vec3 Twist1 = ConnectorRs[1] * JointConstants::twist_axis();
		const bool bDegenerate = (dot(Twist0, Twist1) < kJointDegenerateRotationLimit);

		// Apply twist constraint
		// NOTE: Cannot calculate twist angle at 180degree swing
		if (SolverSettings.enable_twist_limits)
		{
			if (bAngularLimited[TW] && !bDegenerate)
			{
				InitTwistConstraint(JointSettings, Dt);
			}
		}

		// Apply swing constraints
		// NOTE: Cannot separate swing angles at 180degree swing (but we can still apply locks)
		if (SolverSettings.enable_swing_limits)
		{
			if (bAngularLimited[S1] && bAngularLimited[S2])
			{
				// When using non linear solver, the cone swing direction could change at each iteration
				// stabilizing the solver. In the linear case we need to constraint along the 2 directions
				// for better stability
				InitPyramidSwingConstraint(JointSettings, Dt, true, true);
			}
			else if (bAngularLimited[S1] && bAngularLocked[S2])
			{
				if (!bDegenerate)
				{
					InitPyramidSwingConstraint(JointSettings, Dt, true, false);
				}
			}
			else if (bAngularLimited[S1] && bAngularFree[S2])
			{
				if (!bDegenerate)
				{
					InitDualConeSwingConstraint(JointSettings, Dt, JointAngularConstraintIndex::Swing1);
				}
			}
			else if (bAngularLocked[S1] && bAngularLimited[S2])
			{
				if (!bDegenerate)
				{
					InitPyramidSwingConstraint(JointSettings, Dt, false, true);
				}
			}
			else if (bAngularFree[S1] && bAngularLimited[S2])
			{
				if (!bDegenerate)
				{
					InitDualConeSwingConstraint(JointSettings, Dt, JointAngularConstraintIndex::Swing2);
				}
			}
		}

		// Note: single-swing locks are already handled above so we only need to do something here if both are locked
		const bool bLockedTwist = SolverSettings.enable_twist_limits && bAngularLocked[TW];
		const bool bLockedSwing1 = SolverSettings.enable_swing_limits && bAngularLocked[S1];
		const bool bLockedSwing2 = SolverSettings.enable_swing_limits && bAngularLocked[S2];
		if (bLockedTwist || bLockedSwing1 || bLockedSwing2)
		{
			InitLockedRotationConstraints(JointSettings, Dt, bLockedTwist, bLockedSwing1, bLockedSwing2);
		}
	
	// Todo at this point Motion Type has never been initialized so it will be always Free here. 
	// This cause restitution to be always disabled and maybe more... 
}

void CachedJointSolver::InitRotationDatasMass(
	AxisConstraintData& RotationDatas,
	const int32_t ConstraintIndex,
	const Real Dt)
{
	const Vec3 IA0 = mul(InvI(0), RotationDatas.Data.ConstraintAxis[ConstraintIndex]);
	const Vec3 IA1 = mul(InvI(1), RotationDatas.Data.ConstraintAxis[ConstraintIndex]);
	const Real II0 = dot(RotationDatas.Data.ConstraintAxis[ConstraintIndex], IA0);
	const Real II1 = dot(RotationDatas.Data.ConstraintAxis[ConstraintIndex], IA1);

	RotationDatas.UpdateMass(ConstraintIndex, IA0, IA1, II0 + II1, Dt, bUsePositionBasedDrives);
}

void CachedJointSolver::InitRotationConstraintDatas(
	const JointSettings& JointSettings,
	const int32_t ConstraintIndex,
	const Vec3& ConstraintAxis,
	const Real ConstraintAngle,
	const Real ConstraintRestitution,
	const Real Dt,
	const bool bCheckLimit)
{
	const Vec3 LocalAxis = (ConstraintAngle < 0.0f) ? -ConstraintAxis : ConstraintAxis;
	const Real LocalAngle = (ConstraintAngle < 0.0f) ? -ConstraintAngle : ConstraintAngle;

	RotationConstraints.UpdateDatas(ConstraintIndex, LocalAxis, LocalAngle, ConstraintRestitution, bCheckLimit);
	RotationConstraints.Data.ConstraintLimits[ConstraintIndex] = JointSettings.angular_limits[ConstraintIndex];
	InitConstraintAxisAngularVelocities[ConstraintIndex] = dot(W(1) - W(0), LocalAxis);

	InitRotationDatasMass(RotationConstraints, ConstraintIndex, Dt);
}

void CachedJointSolver::CorrectAxisAngleConstraint(
	const JointSettings& JointSettings,
	const int32_t ConstraintIndex,
	Vec3& ConstraintAxis,
	Real& ConstraintAngle) const
{
	const Real AngleMax = JointSettings.angular_limits[ConstraintIndex];

	if (ConstraintAngle > AngleMax)
	{
		ConstraintAngle = ConstraintAngle - AngleMax;
	}
	else if (ConstraintAngle < -AngleMax)
	{
		// Keep Twist error positive
		ConstraintAngle = -ConstraintAngle - AngleMax;
		ConstraintAxis = -ConstraintAxis;
	}
	else
	{
		ConstraintAngle = 0;
	}
}

void CachedJointSolver::InitTwistConstraint(
	const JointSettings& JointSettings,
	const Real Dt)
{
	Vec3 TwistAxis;
	Real TwistAngle;
	GetTwistAxisAngle(ConnectorRs[0], ConnectorRs[1], TwistAxis, TwistAngle);

	// Project the angle directly to avoid checking the limits during the solve.
	InitRotationConstraintDatas(JointSettings, (int32_t)JointAngularConstraintIndex::Twist, TwistAxis, TwistAngle, JointSettings.twist_restitution, Dt, true);
}

void CachedJointSolver::InitPyramidSwingConstraint(
	const JointSettings& JointSettings,
	const Real Dt,
	const bool bApplySwing1,
	const bool bApplySwing2)
{
	// Decompose rotation of body 1 relative to body 0 into swing and twist rotations, assuming twist is X axis
	Rotation3 R01Twist, R01Swing;
	DecomposeSwingTwistLocal(ConnectorRs[0], ConnectorRs[1], R01Swing, R01Twist);

	const Rotation3 R0Swing = ConnectorRs[0] * R01Swing;

	if (bApplySwing1)
	{
		const Vec3 SwingAxis = R0Swing * JointConstants::swing1_axis();
		const Real SwingAngle = 4.0 * atan2_r(R01Swing.z, (Real)(1. + R01Swing.w));
		InitRotationConstraintDatas(JointSettings, (int32_t)JointAngularConstraintIndex::Swing1, SwingAxis, SwingAngle, JointSettings.swing_restitution, Dt, true);
	}
	if (bApplySwing2)
	{
		const Vec3 SwingAxis = R0Swing * JointConstants::swing2_axis();
		const Real SwingAngle = 4.0 * atan2_r(R01Swing.y, (Real)(1. + R01Swing.w));
		InitRotationConstraintDatas(JointSettings, (int32_t)JointAngularConstraintIndex::Swing2, SwingAxis, SwingAngle, JointSettings.swing_restitution, Dt, true);
	}
}

void CachedJointSolver::InitConeConstraint(
	const JointSettings& JointSettings,
	const Real Dt)
{
	Vec3 SwingAxisLocal;
	Real SwingAngle = 0.0f;

	GetEllipticalConeAxisErrorLocal(ConnectorRs[0], ConnectorRs[1], 0.0, 0.0, SwingAxisLocal, SwingAngle);
	normalize_safe(SwingAxisLocal, Real(1.e-4));

	const Vec3 SwingAxis = ConnectorRs[0] * SwingAxisLocal;
	InitRotationConstraintDatas(JointSettings, (int32_t)JointAngularConstraintIndex::Swing2, SwingAxis, SwingAngle, JointSettings.swing_restitution, Dt, true);
}

void CachedJointSolver::InitSingleLockedSwingConstraint(
	const JointSettings& JointSettings,
	const Real Dt,
	const JointAngularConstraintIndex SwingConstraintIndex)
{
	//NOTE: SwingAxis is not normalized in this mode. It has length Sin(SwingAngle).
	//Likewise, the SwingAngle is actually Sin(SwingAngle)
	// Vec3 SwingAxis;
	// Real SwingAngle;
	// GetLockedSwingAxisAngle(ConnectorRs[0], ConnectorRs[1], SwingConstraintIndex, SwingAxis, SwingAngle);
	//normalize_safe(SwingAxis, Real(1.e-4));

	// Using the locked swing axis angle results in potential axis switching since this axis is the result of OtherSwing x TwistAxis
	Vec3 SwingAxis;
	Real SwingAngle;
	GetSwingAxisAngle(ConnectorRs[0], ConnectorRs[1], 0.0, SwingConstraintIndex, SwingAxis, SwingAngle);

	InitRotationConstraintDatas(JointSettings, (int32_t)SwingConstraintIndex, SwingAxis, SwingAngle, 0.0, Dt, false);
}

void CachedJointSolver::InitDualConeSwingConstraint(
	const JointSettings& JointSettings,
	const Real Dt,
	const JointAngularConstraintIndex SwingConstraintIndex)

{
	Vec3 SwingAxis;
	Real SwingAngle;
	GetDualConeSwingAxisAngle(ConnectorRs[0], ConnectorRs[1], SwingConstraintIndex, SwingAxis, SwingAngle);

	InitRotationConstraintDatas(JointSettings, (int32_t)SwingConstraintIndex, SwingAxis, SwingAngle, JointSettings.swing_restitution, Dt, true);

}

void CachedJointSolver::InitSwingConstraint(
	const JointSettings& JointSettings,
	const JointSolverSettings& SolverSettings,
	const Real Dt,
	const JointAngularConstraintIndex SwingConstraintIndex)
{
	Vec3 SwingAxis;
	Real SwingAngle;
	GetSwingAxisAngle(ConnectorRs[0], ConnectorRs[1], SolverSettings.swing_twist_angle_tolerance, SwingConstraintIndex, SwingAxis, SwingAngle);

	InitRotationConstraintDatas(JointSettings, (int32_t)SwingConstraintIndex, SwingAxis, SwingAngle, JointSettings.swing_restitution, Dt, true);
}

void CachedJointSolver::InitLockedRotationConstraints(
	const JointSettings& JointSettings,
	const Real Dt,
	const bool bApplyTwist,
	const bool bApplySwing1,
	const bool bApplySwing2)
{
	Vec3 Axis0, Axis1, Axis2;
	GetLockedRotationAxes(ConnectorRs[0], ConnectorRs[1], Axis0, Axis1, Axis2);

	const Rotation3 R01 = ConnectorRs[0].inverse() * ConnectorRs[1];

	if (bApplyTwist)
	{
		InitRotationConstraintDatas(JointSettings, (int32_t)JointAngularConstraintIndex::Twist, Axis0, R01.x, 0.0, Dt, false);
	}

	if (bApplySwing1)
	{
		InitRotationConstraintDatas(JointSettings, (int32_t)JointAngularConstraintIndex::Swing1, Axis2, R01.z, 0.0, Dt, false);
	}

	if (bApplySwing2)
	{
		InitRotationConstraintDatas(JointSettings, (int32_t)JointAngularConstraintIndex::Swing2, Axis1, R01.y, 0.0, Dt, false);
	}
}

/** APPLY ROTATION CONSTRAINT ******************************************************************************************/

void CachedJointSolver::ApplyRotationConstraints(
	const Real Dt)
{
	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			if (RotationConstraints.GetValidDatas(ConstraintIndex))
			{
				ApplyRotationConstraint(ConstraintIndex, Dt);
			}
		}
	
}

void CachedJointSolver::SolveRotationConstraintDelta(
	const int32_t ConstraintIndex,
	const Real DeltaLambda,
	const bool bIsSoftConstraint,
	const AxisConstraintData& ConstraintDatas)
{
	const Vec3 DeltaImpulse = ConstraintDatas.Data.ConstraintAxis[ConstraintIndex] * DeltaLambda;
	if (Body(0).is_dynamic())
	{
		const Vec3 DR0 = !bIsSoftConstraint ? ConstraintDatas.Data.ConstraintDRAxis[ConstraintIndex][0] * DeltaLambda :
			DeltaImpulse * (dot(ConstraintDatas.Data.ConstraintAxis[ConstraintIndex], ConstraintDatas.Data.ConstraintDRAxis[ConstraintIndex][0]));
		ApplyRotationDelta(0, DR0);
	}
	if (Body(1).is_dynamic())
	{
		const Vec3 DR1 = !bIsSoftConstraint ? ConstraintDatas.Data.ConstraintDRAxis[ConstraintIndex][1] * DeltaLambda :
			DeltaImpulse * (dot(ConstraintDatas.Data.ConstraintAxis[ConstraintIndex], ConstraintDatas.Data.ConstraintDRAxis[ConstraintIndex][1]));
		ApplyRotationDelta(1, DR1);
	}
	++NumActiveConstraints;
}

void CachedJointSolver::SolveRotationConstraintHard(
	const int32_t ConstraintIndex,
	const Real DeltaConstraint)
{
	const Real DeltaLambda = SolverStiffness * RotationConstraints.Data.ConstraintHardStiffness[ConstraintIndex] * DeltaConstraint /
		RotationConstraints.Data.ConstraintHardIM[ConstraintIndex];

	RotationConstraints.Data.ConstraintLambda[ConstraintIndex] += DeltaLambda;
	SolveRotationConstraintDelta(ConstraintIndex, DeltaLambda, false, RotationConstraints);
}

void CachedJointSolver::SolveRotationConstraintSoft(
	const int32_t ConstraintIndex,
	const Real DeltaConstraint,
	const Real Dt,
	const Real TargetVel)
{
	// Damping angular velocity
	Real AngVelDt = 0;
	if (RotationConstraints.Data.ConstraintSoftDamping[ConstraintIndex] > kKindaSmallNumber)
	{
		const Vec3 W0Dt = Vec3(Body(0).dq()) + ConnectorWDts[0];
		const Vec3 W1Dt = Vec3(Body(1).dq()) + ConnectorWDts[1];
		AngVelDt = TargetVel * Dt + dot(RotationConstraints.Data.ConstraintAxis[ConstraintIndex], W0Dt - W1Dt);
	}

	const Real DeltaLambda = SolverStiffness * (RotationConstraints.Data.ConstraintSoftStiffness[ConstraintIndex] * DeltaConstraint -
		RotationConstraints.Data.ConstraintSoftDamping[ConstraintIndex] * AngVelDt - RotationConstraints.Data.ConstraintLambda[ConstraintIndex]) /
		RotationConstraints.Data.ConstraintSoftIM[ConstraintIndex];
	RotationConstraints.Data.ConstraintLambda[ConstraintIndex] += DeltaLambda;

	SolveRotationConstraintDelta(ConstraintIndex, DeltaLambda, false, RotationConstraints);
}

void CachedJointSolver::ApplyRotationConstraint(
	const int32_t ConstraintIndex,
	const Real Dt)
{
	Real DeltaAngle = RotationConstraints.Data.ConstraintCX[ConstraintIndex] +
		dot(Body(1).dq() - Body(0).dq(), RotationConstraints.Data.ConstraintAxis[ConstraintIndex]);

	bool NeedsSolve = false;
	if (RotationConstraints.GetLimitsCheck(ConstraintIndex))
	{
		if (DeltaAngle > RotationConstraints.Data.ConstraintLimits[ConstraintIndex])
		{
			DeltaAngle -= RotationConstraints.Data.ConstraintLimits[ConstraintIndex];
			NeedsSolve = true;
		}
		else if (DeltaAngle < -RotationConstraints.Data.ConstraintLimits[ConstraintIndex])
		{
			DeltaAngle += RotationConstraints.Data.ConstraintLimits[ConstraintIndex];
			NeedsSolve = true;

		}
	}

	if (!RotationConstraints.GetLimitsCheck(ConstraintIndex) || (RotationConstraints.GetLimitsCheck(ConstraintIndex) && NeedsSolve && abs_r(DeltaAngle) > AngleTolerance))
	{
		if (RotationConstraints.GetSoftLimit(ConstraintIndex))
		{
			SolveRotationConstraintSoft(ConstraintIndex, DeltaAngle, Dt, 0.0f);
		}
		else
		{
			SolveRotationConstraintHard(ConstraintIndex, DeltaAngle);
		}
	}
}

/** APPLY ANGULAR VELOCITY CONSTRAINT *********************************************************************************/

void CachedJointSolver::ApplyAngularVelocityConstraints()
{
	// SIMD is only enabled when all 3 axes are limited and soft (see InitRotationConstraints).
	// Soft constraints should not apply velocity corrections. They are handled through
	// the damping term in the position solve phase instead. So call to ApplyAngularVelocityConstraintSimd is removed. 

	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			if (RotationConstraints.GetValidDatas(ConstraintIndex) && !RotationConstraints.GetSoftLimit(ConstraintIndex))
			{
				ApplyAngularVelocityConstraint(ConstraintIndex);
			}
		}
	
}

void CachedJointSolver::SolveAngularVelocityConstraint(
	const int32_t ConstraintIndex,
	const Real TargetVel)
{
	const Vec3 CW = W(1) - W(0);

	const Real DeltaLambda = SolverStiffness * RotationConstraints.Data.ConstraintHardStiffness[ConstraintIndex] *
		(dot(CW, RotationConstraints.Data.ConstraintAxis[ConstraintIndex]) - TargetVel) / RotationConstraints.Data.ConstraintHardIM[ConstraintIndex];

	// @todo(chaos): we should be adding to the net positional impulse here
	// RotationConstraints.Data.ConstraintLambda[ConsraintIndex] += DeltaLambda * Dt;

	if (Body(0).is_dynamic())
	{
		const Vec3 DW0 = RotationConstraints.Data.ConstraintDRAxis[ConstraintIndex][0] * DeltaLambda;

		Body(0).apply_angular_velocity_delta(DW0);
	}
	if (Body(1).is_dynamic())
	{
		const Vec3 DW1 = RotationConstraints.Data.ConstraintDRAxis[ConstraintIndex][1] * DeltaLambda;

		Body(1).apply_angular_velocity_delta(DW1);
	}
}

void CachedJointSolver::ApplyAngularVelocityConstraint(
	const int32_t ConstraintIndex)
{
	// Apply restitution for limited joints when we have exceeded the limits
	// We also drive the velocity to zero for locked constraints (ignoring restitution)
	if (abs_r(RotationConstraints.Data.ConstraintLambda[ConstraintIndex]) > kSmallNumber)
	{
		Real TargetVel = 0.0f;
		if ((RotationConstraints.GetMotionType(ConstraintIndex) == JointMotionType::Limited) && (RotationConstraints.ConstraintRestitution[ConstraintIndex] != 0.0f))
		{
			const Real InitVel = InitConstraintAxisAngularVelocities[ConstraintIndex];
			TargetVel = InitVel > kJointAngularVelocityThresholdToApplyRestitution ?
				-RotationConstraints.ConstraintRestitution[ConstraintIndex] * InitVel : 0.0f;
		}
		SolveAngularVelocityConstraint(ConstraintIndex, TargetVel);
	}
}

/** INIT POSITION DRIVES *********************************************************************************/

void CachedJointSolver::InitPositionDrives(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	PositionDrives.SetValidDatas(0, false);
	PositionDrives.SetValidDatas(1, false);
	PositionDrives.SetValidDatas(2, false);

	if (SolverSettings.enable_drives)
	{
		Bool3 bDriven =
		{
			(JointSettings.linear_position_drive_enabled[0] || JointSettings.linear_velocity_drive_enabled[0]) && (JointSettings.linear_motion_types[0] != JointMotionType::Locked),
			(JointSettings.linear_position_drive_enabled[1] || JointSettings.linear_velocity_drive_enabled[1]) && (JointSettings.linear_motion_types[1] != JointMotionType::Locked),
			(JointSettings.linear_position_drive_enabled[2] || JointSettings.linear_velocity_drive_enabled[2]) && (JointSettings.linear_motion_types[2] != JointMotionType::Locked),
		};

		PositionDrives.bAccelerationMode = GetLinearDriveAccelerationMode(SolverSettings, JointSettings);

		// Rectangular position drives
		if (bDriven[0] || bDriven[1] || bDriven[2])
		{
			const Rotation3& R0M = ConnectorRs[0];
			const Vec3 XTarget = ConnectorXs[0] + ConnectorRs[0] * JointSettings.linear_drive_position_target;
			const Vec3 VTarget = ConnectorRs[0] * JointSettings.linear_drive_velocity_target;
			const Vec3 CX = ConnectorXs[1] - XTarget;

			const Vec3 ConstraintArm0 = ConnectorXs[1] - CurrentPs[0];
			const Vec3 ConstraintArm1 = ConnectorXs[1] - CurrentPs[1];
			SetInitConstraintVelocity(ConstraintArm0, ConstraintArm1);

			for (int32_t AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
			{
				if (bDriven[AxisIndex])
				{
					PositionDrives.InitDatas(AxisIndex, true, GetLinearDriveStiffness(SolverSettings, JointSettings, AxisIndex),
						GetLinearDriveDamping(SolverSettings, JointSettings, AxisIndex), 0);
					const Vec3 Axis = rotation_axis(R0M, AxisIndex);

					if ((abs_r(dot(CX, Axis)) > PositionTolerance) || (PositionDrives.Data.ConstraintSoftDamping[AxisIndex] > 0.0f))
					{
						InitAxisPositionDrive(AxisIndex, Axis, CX, VTarget, Dt);
					}

					PositionDrives.SetMaxForce(AxisIndex, JointSettings.linear_drive_max_force[AxisIndex], Dt);
				}
			}
		}
	}
}

void CachedJointSolver::InitAxisPositionDrive(
	const int32_t ConstraintIndex,
	const Vec3& ConstraintAxis,
	const Vec3& DeltaPosition,
	const Vec3& DeltaVelocity,
	const Real Dt)
{
	const Vec3 ConstraintArm0 = ConnectorXs[0] - CurrentPs[0];
	const Vec3 ConstraintArm1 = ConnectorXs[1] - CurrentPs[1];

	PositionDrives.UpdateDatas(ConstraintIndex, ConstraintAxis, dot(DeltaPosition, ConstraintAxis),
		0.0f, true, ConstraintArm0, ConstraintArm1,
		dot(DeltaVelocity, ConstraintAxis));

	InitPositionDatasMass(PositionDrives, ConstraintIndex, Dt);
}
/** APPLY POSITION PROJECTIONS *********************************************************************************/

void CachedJointSolver::ApplyProjections(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings,
	const bool bLastIteration)
{
	if (!JointSettings.projection_enabled)
	{
		return;
	}

	if (!IsDynamic(1))
	{
		// If child is kinematic, return. 
		return;
	}

	SolverStiffness = 1;

	if (SolverSettings.solve_position_last)
	{
		ApplyRotationProjection(Dt, SolverSettings, JointSettings);
		ApplyPositionProjection(Dt, SolverSettings, JointSettings);
	}
	else
	{
		ApplyPositionProjection(Dt, SolverSettings, JointSettings);
		ApplyRotationProjection(Dt, SolverSettings, JointSettings);
	}

	if (bLastIteration)
	{
		// Add velocity correction from the net projection motion
		// @todo(chaos): this should be a joint setting?
		if (kJointVelProjectionAlpha > 0.0f)
		{
			const SolverReal VelocityScale = kJointVelProjectionAlpha / static_cast<SolverReal>(Dt);
			const Vec3 DV1 = Body1().dp() * Real(VelocityScale);
			const Vec3 DW1 = Body1().dq() * Real(VelocityScale);

			Body(1).apply_velocity_delta(DV1, DW1);
		}
	}
}

void CachedJointSolver::ApplyRotationProjection(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	const Real AngularProjection = GetAngularProjection(SolverSettings, JointSettings);
	if (AngularProjection == 0)
	{
		return;
	}
	const JointMotionType (&LinearMotion)[3] = JointSettings.linear_motion_types;
	const bool bLinearLocked = (LinearMotion[0] == JointMotionType::Locked) && (LinearMotion[1] == JointMotionType::Locked) && (LinearMotion[2] == JointMotionType::Locked);
	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			ApplyAxisRotationProjection(AngularProjection, bLinearLocked, ConstraintIndex);
		}
	
}

void CachedJointSolver::ApplyAxisRotationProjection(
	const Real AngularProjection,
	const bool bLinearLocked,
	const int32_t ConstraintIndex)
{
	if (RotationConstraints.GetValidDatas(ConstraintIndex) && !RotationConstraints.GetSoftLimit(ConstraintIndex))
	{
		Real DeltaAngle = RotationConstraints.Data.ConstraintCX[ConstraintIndex] +
			dot(Body(1).dq() - Body(0).dq(), RotationConstraints.Data.ConstraintAxis[ConstraintIndex]);

		bool NeedsSolve = false;
		if (RotationConstraints.GetLimitsCheck(ConstraintIndex))
		{
			if (DeltaAngle > RotationConstraints.Data.ConstraintLimits[ConstraintIndex])
			{
				DeltaAngle -= RotationConstraints.Data.ConstraintLimits[ConstraintIndex];
				NeedsSolve = true;
			}
			else if (DeltaAngle < -RotationConstraints.Data.ConstraintLimits[ConstraintIndex])
			{
				DeltaAngle += RotationConstraints.Data.ConstraintLimits[ConstraintIndex];
				NeedsSolve = true;

			}
		}

		if (!RotationConstraints.GetLimitsCheck(ConstraintIndex) || (RotationConstraints.GetLimitsCheck(ConstraintIndex) && NeedsSolve && abs_r(DeltaAngle) > AngleTolerance))
		{
			const Real IM = -dot(RotationConstraints.Data.ConstraintAxis[ConstraintIndex], RotationConstraints.Data.ConstraintDRAxis[ConstraintIndex][1]);
			const Real DeltaLambda = SolverStiffness * RotationConstraints.Data.ConstraintHardStiffness[ConstraintIndex] * DeltaAngle / IM;

			const Vec3 DR1 = AngularProjection * RotationConstraints.Data.ConstraintDRAxis[ConstraintIndex][1] * DeltaLambda;
			ApplyRotationDelta(1, DR1);

			if (bLinearLocked)
			{
				Vec3 PositionConstraintsArms1;
				PositionConstraintsArms1 = PositionConstraints.Data.ConstraintArms[ConstraintIndex][1];
				
				const Vec3 DP1 = -AngularProjection * cross(DR1, PositionConstraintsArms1);
				ApplyPositionDelta(1, DP1);
			}
		}
	}
}

void CachedJointSolver::ApplyPositionProjection(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	const Real LinearProjection = GetLinearProjection(SolverSettings, JointSettings);
	if (LinearProjection == 0)
	{
		return;
	}

	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			ApplyAxisPositionProjection(LinearProjection, ConstraintIndex);
		}
	
}

void CachedJointSolver::ApplyAxisPositionProjection(
	const Real LinearProjection,
	const int32_t ConstraintIndex)
{
	if (PositionConstraints.GetValidDatas(ConstraintIndex) && !PositionConstraints.GetSoftLimit(ConstraintIndex))
	{
		const Vec3 CX = Body(1).dp() - Body(0).dp() +
			cross(Body(1).dq(), PositionConstraints.Data.ConstraintArms[ConstraintIndex][1]) -
			cross(Body(0).dq(), PositionConstraints.Data.ConstraintArms[ConstraintIndex][0]);

		Real DeltaPosition = PositionConstraints.Data.ConstraintCX[ConstraintIndex] + dot(CX, PositionConstraints.Data.ConstraintAxis[ConstraintIndex]);

		bool NeedsSolve = false;
		if (PositionConstraints.GetLimitsCheck(ConstraintIndex))
		{
			if (DeltaPosition > PositionConstraints.Data.ConstraintLimits[ConstraintIndex])
			{
				DeltaPosition -= PositionConstraints.Data.ConstraintLimits[ConstraintIndex];
				NeedsSolve = true;
			}
			else if (DeltaPosition < -PositionConstraints.Data.ConstraintLimits[ConstraintIndex])
			{
				DeltaPosition += PositionConstraints.Data.ConstraintLimits[ConstraintIndex];
				NeedsSolve = true;
			}
		}
		if (!PositionConstraints.GetLimitsCheck(ConstraintIndex) || (PositionConstraints.GetLimitsCheck(ConstraintIndex) && NeedsSolve && abs_r(DeltaPosition) > PositionTolerance))
		{
			const Vec3 AngularAxis1 = cross(PositionConstraints.Data.ConstraintArms[ConstraintIndex][1], PositionConstraints.Data.ConstraintAxis[ConstraintIndex]);
			const Real IM = InvM(1) - dot(AngularAxis1, PositionConstraints.Data.ConstraintDRAxis[ConstraintIndex][1]);
			const Real DeltaLambda = SolverStiffness * PositionConstraints.Data.ConstraintHardStiffness[ConstraintIndex] * DeltaPosition / IM;

			const Vec3 DX = PositionConstraints.Data.ConstraintAxis[ConstraintIndex] * DeltaLambda;

			const Vec3 DP1 = -LinearProjection * InvM(1) * DX;
			const Vec3 DR1 = LinearProjection * PositionConstraints.Data.ConstraintDRAxis[ConstraintIndex][1] * DeltaLambda;

			ApplyPositionDelta(1, DP1);
			ApplyRotationDelta(1, DR1);
		}
	}
}

void CachedJointSolver::ApplyTeleports(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	ApplyRotationTeleport(Dt, SolverSettings, JointSettings);
	ApplyPositionTeleport(Dt, SolverSettings, JointSettings);
}

void CachedJointSolver::ApplyPositionTeleport(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	if (JointSettings.teleport_distance <= 0)
	{
		return;
	}
	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			ApplyAxisPositionTeleport(JointSettings.teleport_distance, ConstraintIndex);
		}
	
}

void CachedJointSolver::ApplyAxisPositionTeleport(
	const Real TeleportDistance,
	const int32_t ConstraintIndex)
{

	if (PositionConstraints.GetValidDatas(ConstraintIndex) && !PositionConstraints.GetSoftLimit(ConstraintIndex))
	{
		Real DeltaPosition = PositionConstraints.Data.ConstraintCX[ConstraintIndex];

		bool NeedsSolve = false;
		if (PositionConstraints.GetLimitsCheck(ConstraintIndex))
		{
			if (DeltaPosition > PositionConstraints.Data.ConstraintLimits[ConstraintIndex])
			{
				DeltaPosition -= PositionConstraints.Data.ConstraintLimits[ConstraintIndex];
				NeedsSolve = true;
			}
			else if (DeltaPosition < -PositionConstraints.Data.ConstraintLimits[ConstraintIndex])
			{
				DeltaPosition += PositionConstraints.Data.ConstraintLimits[ConstraintIndex];
				NeedsSolve = true;
			}
		}
		if (!PositionConstraints.GetLimitsCheck(ConstraintIndex) || (PositionConstraints.GetLimitsCheck(ConstraintIndex) && NeedsSolve))
		{
			if (abs_r(DeltaPosition) > TeleportDistance)
			{
				const Vec3 DP1 = -DeltaPosition * PositionConstraints.Data.ConstraintAxis[ConstraintIndex];
				ApplyPositionDelta(1, DP1);
			}
		}
	}
}

void CachedJointSolver::ApplyRotationTeleport(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	if (JointSettings.teleport_angle <= 0)
	{
		return;
	}
}

/** APPLY POSITION  DRIVES *********************************************************************************/

void CachedJointSolver::ApplyPositionDrives(
	const Real Dt)
{
	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
	{
		if (PositionDrives.GetValidDatas(ConstraintIndex))
		{
			ApplyAxisPositionDrive(ConstraintIndex, Dt);
		}
	}
}

void CachedJointSolver::ApplyAxisPositionDrive(
	const int32_t ConstraintIndex,
	const Real Dt)
{
	const Real Stiffness = PositionDrives.Data.ConstraintSoftStiffness[ConstraintIndex];
	const Real Damping = PositionDrives.Data.ConstraintSoftDamping[ConstraintIndex];
	const Real IM = PositionDrives.Data.ConstraintSoftIM[ConstraintIndex];

	const Vec3 Delta0 = Body(0).dp() + cross(Body(0).dq(), PositionDrives.Data.ConstraintArms[ConstraintIndex][0]);
	const Vec3 Delta1 = Body(1).dp() + cross(Body(1).dq(), PositionDrives.Data.ConstraintArms[ConstraintIndex][1]);
	const Real CX = PositionDrives.Data.ConstraintCX[ConstraintIndex] + dot(Delta1 - Delta0, PositionDrives.Data.ConstraintAxis[ConstraintIndex]);

	Real CVDt = 0;
	if (Damping > kKindaSmallNumber)
	{
		const Vec3 V0Dt = velocity_between(InitConnectorXs[0], ConnectorXs[0] + Delta0, 1.0f);
		const Vec3 V1Dt = velocity_between(InitConnectorXs[1], ConnectorXs[1] + Delta1, 1.0f);
		const Real TargetVDt = PositionDrives.ConstraintVX[ConstraintIndex] * Dt;
		CVDt = TargetVDt + dot(V0Dt - V1Dt, PositionDrives.Data.ConstraintAxis[ConstraintIndex]);
	}

	Real Lambda = PositionDrives.Data.ConstraintLambda[ConstraintIndex];
	Real DeltaLambda = SolverStiffness * (Stiffness * CX - Damping * CVDt - Lambda) / IM;
	Lambda += DeltaLambda;

	PositionDrives.ApplyMaxLambda(ConstraintIndex, DeltaLambda, Lambda);
	PositionDrives.Data.ConstraintLambda[ConstraintIndex] = Lambda;

	SolvePositionConstraintDelta(ConstraintIndex, DeltaLambda, PositionDrives);
}

void CachedJointSolver::ApplyPositionVelocityDrives(
	const Real Dt)
{
	if (bUsePositionBasedDrives)
	{
		return;
	}

	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
	{
		if (PositionDrives.GetValidDatas(ConstraintIndex))
		{
			ApplyAxisPositionVelocityDrive(ConstraintIndex, Dt);
		}
	}
}

void CachedJointSolver::ApplyAxisPositionVelocityDrive(
	const int32_t ConstraintIndex,
	const Real Dt)
{
	// NOTE: Using the actual damping, not the PBD modified value
	const Real Damping = PositionDrives.SettingsSoftDamping[ConstraintIndex] * Dt;
	if (Damping < kSmallNumber)
	{
		return;
	}

	const Real MassScale = PositionDrives.bAccelerationMode ? (Real(1) / PositionDrives.Data.ConstraintHardIM[ConstraintIndex]) : Real(1);
	const Real IM = MassScale * Damping * PositionDrives.Data.ConstraintHardIM[ConstraintIndex] + (Real)1;

	// Velocity error to correct
	const Vec3 V0 = V(0) + cross(W(0), PositionDrives.Data.ConstraintArms[ConstraintIndex][0]);
	const Vec3 V1 = V(1) + cross(W(1), PositionDrives.Data.ConstraintArms[ConstraintIndex][1]);
	const Real VRel = dot(V1 - V0, PositionDrives.Data.ConstraintAxis[ConstraintIndex]);
	const Real TargetV = PositionDrives.ConstraintVX[ConstraintIndex];
	const Real CV = (VRel - TargetV);

	// Implicit scheme: F(t) = -D x V(t+dt)
	Real& LambdaVel = PositionDrives.ConstraintLambdaVelocity[ConstraintIndex];
	Real DeltaLambdaVel = SolverStiffness * (MassScale * Damping * CV - LambdaVel) / IM;

	// Apply limits and accumulate total impulse 
	// (NOTE: Limits and net impulses are position based, not velocity based)
	Real DeltaLambda = DeltaLambdaVel * Dt;
	Real Lambda = PositionDrives.Data.ConstraintLambda[ConstraintIndex] + DeltaLambda;
	PositionDrives.ApplyMaxLambda(ConstraintIndex, DeltaLambda, Lambda);
	PositionDrives.Data.ConstraintLambda[ConstraintIndex] = Lambda;
	DeltaLambdaVel = DeltaLambda / Dt;

	LambdaVel += DeltaLambdaVel;
	const Vec3 Impulse = DeltaLambdaVel * PositionDrives.Data.ConstraintAxis[ConstraintIndex];

	if (Body(0).is_dynamic())
	{
		const Vec3 DV0 = InvM(0) * Impulse;
		const Vec3 DW0 = PositionDrives.Data.ConstraintDRAxis[ConstraintIndex][0] * DeltaLambdaVel;

		Body(0).apply_velocity_delta(DV0, DW0);
	}
	if (Body(1).is_dynamic())
	{
		const Vec3 DV1 = -InvM(1) * Impulse;
		const Vec3 DW1 = PositionDrives.Data.ConstraintDRAxis[ConstraintIndex][1] * DeltaLambdaVel;

		Body(1).apply_velocity_delta(DV1, DW1);
	}
}

/** INIT ROTATION DRIVES *********************************************************************************/

void CachedJointSolver::InitRotationDrives(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	RotationDrives.SetValidDatas(0, false);
	RotationDrives.SetValidDatas(1, false);
	RotationDrives.SetValidDatas(2, false);

	bool bHasRotationDrives =
		JointSettings.angular_twist_position_drive_enabled
		|| JointSettings.angular_twist_velocity_drive_enabled
		|| JointSettings.angular_swing_position_drive_enabled
		|| JointSettings.angular_swing_velocity_drive_enabled
		|| JointSettings.angular_slerp_position_drive_enabled
		|| JointSettings.angular_slerp_velocity_drive_enabled;
	if (!bHasRotationDrives)
	{
		return;
	}

	if (SolverSettings.enable_drives)
	{
		JointMotionType TwistMotion = JointSettings.angular_motion_types[(int32_t)JointAngularConstraintIndex::Twist];
		JointMotionType Swing1Motion = JointSettings.angular_motion_types[(int32_t)JointAngularConstraintIndex::Swing1];
		JointMotionType Swing2Motion = JointSettings.angular_motion_types[(int32_t)JointAngularConstraintIndex::Swing2];
		bool bTwistLocked = TwistMotion == JointMotionType::Locked;
		bool bSwing1Locked = Swing1Motion == JointMotionType::Locked;
		bool bSwing2Locked = Swing2Motion == JointMotionType::Locked;

		// No SLerp drive if we have a locked rotation (it will be grayed out in the editor in this case, but could still have been set before the rotation was locked)
		// @todo(ccaulfield): setting should be cleaned up before being passed to the solver
		if ((JointSettings.angular_slerp_position_drive_enabled || JointSettings.angular_slerp_velocity_drive_enabled) && !bTwistLocked && !bSwing1Locked && !bSwing2Locked)
		{
			InitSLerpDrive(Dt, SolverSettings, JointSettings);
		}
		else
		{
			const bool bTwistDriveEnabled = ((JointSettings.angular_twist_position_drive_enabled || JointSettings.angular_twist_velocity_drive_enabled) && !bTwistLocked);
			const bool bSwingDriveEnabled = (JointSettings.angular_swing_position_drive_enabled || JointSettings.angular_swing_velocity_drive_enabled);
			const bool bSwing1DriveEnabled = bSwingDriveEnabled && !bSwing1Locked;
			const bool bSwing2DriveEnabled = bSwingDriveEnabled && !bSwing2Locked;
			if (bTwistDriveEnabled || bSwing1DriveEnabled || bSwing2DriveEnabled)
			{
				InitSwingTwistDrives(Dt, SolverSettings, JointSettings, bTwistDriveEnabled, bSwing1DriveEnabled, bSwing2DriveEnabled);
			}
		}
	}
}

void CachedJointSolver::InitRotationConstraintDrive(
	const int32_t ConstraintIndex,
	const Vec3& ConstraintAxis,
	const Real Dt,
	const Real DeltaAngle)
{
	RotationDrives.UpdateDatas(ConstraintIndex, ConstraintAxis, DeltaAngle, 0.0f);

	InitRotationDatasMass(RotationDrives, ConstraintIndex, Dt);
}

void CachedJointSolver::InitSwingTwistDrives(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings,
	const bool bTwistDriveEnabled,
	const bool bSwing1DriveEnabled,
	const bool bSwing2DriveEnabled)
{
	Rotation3 R1Target = ConnectorRs[0] * JointSettings.angular_drive_position_target;
	shortest_arc(R1Target, ConnectorRs[1]);
	Rotation3 R1Error = R1Target.inverse() * ConnectorRs[1];
	Vec3 R1TwistAxisError = R1Error * JointConstants::twist_axis();

	// Angle approximation Angle ~= Sin(Angle) for small angles, underestimates for large angles
	const Real DTwistAngle = 2.0f * R1Error.x;
	const Real DSwing1Angle = R1TwistAxisError.y;
	const Real DSwing2Angle = -R1TwistAxisError.z;

	const int32_t TW = (int32_t)JointAngularConstraintIndex::Twist;
	const int32_t S1 = (int32_t)JointAngularConstraintIndex::Swing1;
	const int32_t S2 = (int32_t)JointAngularConstraintIndex::Swing2;

	// TODO this could be removed if bUseSimd
	RotationDrives.InitDatas(TW, true, GetAngularTwistDriveStiffness(SolverSettings, JointSettings),
		GetAngularTwistDriveDamping(SolverSettings, JointSettings), 0.0);
	RotationDrives.InitDatas(S1, true, GetAngularSwingDriveStiffness(SolverSettings, JointSettings),
		GetAngularSwingDriveDamping(SolverSettings, JointSettings), 0.0);
	RotationDrives.InitDatas(S2, true, GetAngularSwingDriveStiffness(SolverSettings, JointSettings),
		GetAngularSwingDriveDamping(SolverSettings, JointSettings), 0.0);

	RotationDrives.bAccelerationMode = GetAngularDriveAccelerationMode(SolverSettings, JointSettings);

	const bool bUseTwistDrive = bTwistDriveEnabled && (((abs_r(DTwistAngle) > AngleTolerance) && (RotationDrives.Data.ConstraintSoftStiffness[TW] > 0.0f)) || (RotationDrives.Data.ConstraintSoftDamping[TW] > 0.0f));
	const bool bUseSwing1Drive = bSwing1DriveEnabled && (((abs_r(DSwing1Angle) > AngleTolerance) && (RotationDrives.Data.ConstraintSoftStiffness[S1] > 0.0f)) || (RotationDrives.Data.ConstraintSoftDamping[S1] > 0.0f));
	const bool bUseSwing2Drive = bSwing2DriveEnabled && (((abs_r(DSwing2Angle) > AngleTolerance) && (RotationDrives.Data.ConstraintSoftStiffness[S2] > 0.0f)) || (RotationDrives.Data.ConstraintSoftDamping[S2] > 0.0f));

	if (bUseTwistDrive)
		{
			InitRotationConstraintDrive(TW, ConnectorRs[1] * JointConstants::twist_axis(), Dt, DTwistAngle);
			RotationDrives.ConstraintVX[TW] = JointSettings.angular_drive_velocity_target[TW];
			RotationDrives.SetMaxForce(TW, JointSettings.angular_drive_max_torque[TW], Dt);
		}
		if (bUseSwing1Drive)
		{
			InitRotationConstraintDrive(S1, ConnectorRs[1] * JointConstants::swing1_axis(), Dt, DSwing1Angle);
			RotationDrives.ConstraintVX[S1] = JointSettings.angular_drive_velocity_target[S1];
			RotationDrives.SetMaxForce(S1, JointSettings.angular_drive_max_torque[S1], Dt);
		}
		if (bUseSwing2Drive)
		{
			InitRotationConstraintDrive(S2, ConnectorRs[1] * JointConstants::swing2_axis(), Dt, DSwing2Angle);
			RotationDrives.ConstraintVX[S2] = JointSettings.angular_drive_velocity_target[S2];
			RotationDrives.SetMaxForce(S2, JointSettings.angular_drive_max_torque[S2], Dt);
		}
	
}

void CachedJointSolver::InitSLerpDrive(
	const Real Dt,
	const JointSolverSettings& SolverSettings,
	const JointSettings& JointSettings)
{
	for (int32_t AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
	{
		RotationDrives.InitDatas(AxisIndex, true, GetAngularSLerpDriveStiffness(SolverSettings, JointSettings),
			GetAngularSLerpDriveDamping(SolverSettings, JointSettings), 0.0);
	}
	RotationDrives.bAccelerationMode = GetAngularDriveAccelerationMode(SolverSettings, JointSettings);

	const Rotation3 R01 = ConnectorRs[0].inverse() * ConnectorRs[1];
	Rotation3 TargetAngPos = JointSettings.angular_drive_position_target;
	shortest_arc(TargetAngPos, R01);
	const Rotation3 R1Error = TargetAngPos.inverse() * R01;

	Vec3 AxisAngles =
	{
		2.0f * asin_r(R1Error.x),
		2.0f * asin_r(R1Error.y),
		2.0f * asin_r(R1Error.z)
	};

	Vec3 Axes[3];
	Axes[0] = rotation_axis(ConnectorRs[1], 0);
	Axes[1] = rotation_axis(ConnectorRs[1], 1);
	Axes[2] = rotation_axis(ConnectorRs[1], 2);

	InitRotationConstraintDrive(0, Axes[0], Dt, AxisAngles[0]);
		InitRotationConstraintDrive(1, Axes[1], Dt, AxisAngles[1]);
		InitRotationConstraintDrive(2, Axes[2], Dt, AxisAngles[2]);
	

	RotationDrives.SetMaxForce(0, JointSettings.angular_drive_max_torque[0], Dt);
	RotationDrives.SetMaxForce(1, JointSettings.angular_drive_max_torque[1], Dt);
	RotationDrives.SetMaxForce(2, JointSettings.angular_drive_max_torque[2], Dt);

	// @todo(chaos): pass constraint target velocity into InitRotationConstraintDrive (it currently sets it ConstraintVX to 0)
	if (!nearly_zero(JointSettings.angular_drive_velocity_target))
	{
		const Vec3 TargetAngVel = ConnectorRs[0] * JointSettings.angular_drive_velocity_target;
		RotationDrives.ConstraintVX[0] = dot(TargetAngVel, Axes[0]);
		RotationDrives.ConstraintVX[1] = dot(TargetAngVel, Axes[1]);
		RotationDrives.ConstraintVX[2] = dot(TargetAngVel, Axes[2]);
	}
}

/** APPLY ROTATION DRIVES *********************************************************************************/

void CachedJointSolver::ApplyRotationDrives(
	const Real Dt)
{
	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
		{
			if (RotationDrives.GetValidDatas(ConstraintIndex))
			{
				ApplyAxisRotationDrive(ConstraintIndex, Dt);
			}
		}
	
}

void CachedJointSolver::ApplyAxisRotationDrive(
	const int32_t ConstraintIndex,
	const Real Dt)
{
	const Real Stiffness = RotationDrives.Data.ConstraintSoftStiffness[ConstraintIndex];
	const Real Damping = RotationDrives.Data.ConstraintSoftDamping[ConstraintIndex];
	const Real IM = RotationDrives.Data.ConstraintSoftIM[ConstraintIndex];

	// Stiffness position delta
	Real CX = 0;
	if (Stiffness > kKindaSmallNumber)
	{
		const Real DX = dot(Body(1).dq() - Body(0).dq(), RotationDrives.Data.ConstraintAxis[ConstraintIndex]);
		const Real TargetX = RotationDrives.Data.ConstraintCX[ConstraintIndex];
		CX = TargetX + DX;
	}

	// Damping angular velocity delta
	Real CVDt = 0;
	if (Damping > kKindaSmallNumber)
	{
		const Vec3 W0Dt = Vec3(Body(0).dq()) + ConnectorWDts[0];
		const Vec3 W1Dt = Vec3(Body(1).dq()) + ConnectorWDts[1];
		const Real TargetW = RotationDrives.ConstraintVX[ConstraintIndex];
		CVDt = (TargetW * Dt) + dot(RotationDrives.Data.ConstraintAxis[ConstraintIndex], W0Dt - W1Dt);
	}

	Real Lambda = RotationDrives.Data.ConstraintLambda[ConstraintIndex];
	Real DeltaLambda = SolverStiffness * (Stiffness * CX - Damping * CVDt - Lambda) / IM;
	Lambda += DeltaLambda;

	RotationDrives.ApplyMaxLambda(ConstraintIndex, DeltaLambda, Lambda);
	RotationDrives.Data.ConstraintLambda[ConstraintIndex] = Lambda;

	SolveRotationConstraintDelta(ConstraintIndex, DeltaLambda, true, RotationDrives);
}

void CachedJointSolver::ApplyRotationVelocityDrives(
	const Real Dt)
{
	if (bUsePositionBasedDrives)
	{
		return;
	}

	for (int32_t ConstraintIndex = 0; ConstraintIndex < 3; ++ConstraintIndex)
	{
		if (RotationDrives.GetValidDatas(ConstraintIndex))
		{
			ApplyAxisRotationVelocityDrive(ConstraintIndex, Dt);
		}
	}
}

void CachedJointSolver::ApplyAxisRotationVelocityDrive(
	const int32_t ConstraintIndex,
	const Real Dt)
{
	// NOTE: Using the actual damping, not the PBD modified value
	const Real Damping = RotationDrives.SettingsSoftDamping[ConstraintIndex] * Dt;
	if (Damping < kSmallNumber)
	{
		return;
	}

	const Real MassScale = RotationDrives.bAccelerationMode ? (Real(1) / RotationDrives.Data.ConstraintHardIM[ConstraintIndex]) : Real(1);
	const Real IM = MassScale * Damping * RotationDrives.Data.ConstraintHardIM[ConstraintIndex] + (Real)1;

	// Angular velocity error to correct
	const Real WRel = dot(W(1) - W(0), RotationDrives.Data.ConstraintAxis[ConstraintIndex]);
	const Real TargetW = RotationDrives.ConstraintVX[ConstraintIndex];
	const Real CV = (WRel - TargetW);

	// Implicit scheme: F(t) = -D x W(t+dt)
	Real& LambdaVel = RotationDrives.ConstraintLambdaVelocity[ConstraintIndex];
	Real DeltaLambdaVel = SolverStiffness * (MassScale * Damping * CV - LambdaVel) / IM;

	// Apply limits and accumulate total impulse 
	// (NOTE: Limits and net impulses are position based, not velocity based)
	Real DeltaLambda = DeltaLambdaVel * Dt;
	Real Lambda = RotationDrives.Data.ConstraintLambda[ConstraintIndex] + DeltaLambda;
	RotationDrives.ApplyMaxLambda(ConstraintIndex, DeltaLambda, Lambda);
	RotationDrives.Data.ConstraintLambda[ConstraintIndex] = Lambda;
	DeltaLambdaVel = DeltaLambda / Dt;

	LambdaVel += DeltaLambdaVel;
	const Vec3 Impulse = DeltaLambdaVel * RotationDrives.Data.ConstraintAxis[ConstraintIndex];

	if (Body(0).is_dynamic())
	{
		const Vec3 DW0 = RotationDrives.Data.ConstraintDRAxis[ConstraintIndex][0] * DeltaLambdaVel;
		Body(0).apply_angular_velocity_delta(DW0);
	}
	if (Body(1).is_dynamic())
	{
		const Vec3 DW1 = RotationDrives.Data.ConstraintDRAxis[ConstraintIndex][1] * DeltaLambdaVel;
		Body(1).apply_angular_velocity_delta(DW1);
	}
}

// Joint utilities

void CachedJointSolver::ApplyPositionDelta(
	const int32_t BodyIndex,
	const Vec3& DP)
{
	Body(BodyIndex).apply_position_delta(DP);
}

void CachedJointSolver::ApplyRotationDelta(
	const int32_t BodyIndex,
	const Vec3& DR)
{
	Body(BodyIndex).apply_rotation_delta(DR);
}

void AxisConstraintData::InitDatas(
	const int32_t ConstraintIndex,
	const bool bHasSoftLimits,
	const Real SoftStiffness,
	const Real SoftDamping,
	const Real HardStiffness,
	const bool bResetLambdas)
{
	SetSoftLimit(ConstraintIndex, bHasSoftLimits);
	Data.ConstraintHardStiffness[ConstraintIndex] = HardStiffness;
	Data.ConstraintSoftStiffness[ConstraintIndex] = SoftStiffness;
	Data.ConstraintSoftDamping[ConstraintIndex] = SoftDamping;
	ConstraintMaxLambda[ConstraintIndex] = 0;
	SettingsSoftStiffness[ConstraintIndex] = SoftStiffness;
	SettingsSoftDamping[ConstraintIndex] = SoftDamping;
	SetValidDatas(ConstraintIndex, false);
	SetLimitsCheck(ConstraintIndex, true);
	SetMotionType(ConstraintIndex, JointMotionType::Free);
	if (bResetLambdas)
	{
		Data.ConstraintLambda = vec3_zero();
		ConstraintLambdaVelocity = vec3_zero();
		Data.ConstraintLimits = vec3_zero();
	}
}

void AxisConstraintData::UpdateDatas(
	const int32_t ConstraintIndex,
	const Vec3& DatasAxis,
	const Real DatasCX,
	const Real DatasRestitution,
	const bool bCheckLimit,
	const Vec3& DatasArm0,
	const Vec3& DatasArm1,
	const Real DatasVX)
{
	SetValidDatas(ConstraintIndex, true);
	SetLimitsCheck(ConstraintIndex, bCheckLimit);

	Data.ConstraintCX[ConstraintIndex] = DatasCX;
	ConstraintVX[ConstraintIndex] = DatasVX;
	ConstraintRestitution[ConstraintIndex] = DatasRestitution;
	Data.ConstraintArms[ConstraintIndex][0] = DatasArm0;
	Data.ConstraintArms[ConstraintIndex][1] = DatasArm1;
	Data.ConstraintAxis[ConstraintIndex] = DatasAxis;
}

void AxisConstraintData::UpdateMass(
	const int32_t ConstraintIndex,
	const Vec3& DatasIA0,
	const Vec3& DatasIA1,
	const Real DatasIM,
	const Real Dt,
	const bool bUsePositionBasedDrives)
{
	Data.ConstraintHardIM[ConstraintIndex] = DatasIM;

	Data.ConstraintDRAxis[ConstraintIndex][0] = DatasIA0;
	Data.ConstraintDRAxis[ConstraintIndex][1] = -DatasIA1;

	if (GetSoftLimit(ConstraintIndex))
	{
		// If bUsePositionBasedDrives is false, we apply the velocity drive in the velocity solver phase so we don't include in the PBD settings
		const Real SpringMassScale = (bAccelerationMode) ? (Real)1 / (Data.ConstraintHardIM[ConstraintIndex]) : (Real)1;
		Data.ConstraintSoftStiffness[ConstraintIndex] = SpringMassScale * SettingsSoftStiffness[ConstraintIndex] * Dt * Dt;
		Data.ConstraintSoftDamping[ConstraintIndex] = (bUsePositionBasedDrives) ? SpringMassScale * SettingsSoftDamping[ConstraintIndex] * Dt : 0;
		Data.ConstraintSoftIM[ConstraintIndex] = (Data.ConstraintSoftStiffness[ConstraintIndex] + Data.ConstraintSoftDamping[ConstraintIndex]) * Data.ConstraintHardIM[ConstraintIndex] + (Real)1;
	}
}

void AxisConstraintData::SetMaxForce(
	const int32_t ConstraintIndex,
	const Real InMaxForce,
	const Real Dt)
{
	// We use 0 to disable max force clamping. See ApplyMaxLambda
	ConstraintMaxLambda[ConstraintIndex] = 0;

	if ((InMaxForce > 0) && (InMaxForce < kFloatMax))
	{
		// Convert from force/torque to position/angle impulse
		Real MaxLambda = InMaxForce * Dt * Dt;
		if (bAccelerationMode)
		{
			Real ConstraintIM = Data.ConstraintHardIM[ConstraintIndex];
			
			if (ConstraintIM > kSmallNumber)
			{
				MaxLambda /= ConstraintIM;
			}
		}
		ConstraintMaxLambda[ConstraintIndex] = MaxLambda;
	}
}

void AxisConstraintData::ApplyMaxLambda(
	const int32_t ConstraintIndex,
	Real& DeltaLambda,
	Real& Lambda)
{
	if (ConstraintMaxLambda[ConstraintIndex] > 0)
	{
		if (Lambda > ConstraintMaxLambda[ConstraintIndex])
		{
			DeltaLambda = ConstraintMaxLambda[ConstraintIndex] - Data.ConstraintLambda[ConstraintIndex];
			Lambda = ConstraintMaxLambda[ConstraintIndex];
		}
		else if (Lambda < -ConstraintMaxLambda[ConstraintIndex])
		{
			DeltaLambda = -ConstraintMaxLambda[ConstraintIndex] - Data.ConstraintLambda[ConstraintIndex];
			Lambda = -ConstraintMaxLambda[ConstraintIndex];
		}
	}
}


}  // namespace joint
}  // namespace phys
}  // namespace ages
