// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Public/Chaos/Joint/PBDJointCachedSolverGaussSeidel.h
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#ifndef AGES_PHYS_CACHED_SOLVER_HPP
#define AGES_PHYS_CACHED_SOLVER_HPP

#include "ages/phys/joint_settings.hpp"
#include "joint_math.hpp"

namespace ages {
namespace phys {
namespace joint {

/** Cached axis joint datas that will be used during the apply */
struct AxisConstraintData
{
	AxisConstraintData() {}
	AxisConstraintData(const AxisConstraintData&) = delete;
	AxisConstraintData& operator=(const AxisConstraintData&) = delete;
	AxisConstraintData(AxisConstraintData&&) = delete;
	AxisConstraintData& operator=(AxisConstraintData&&) = delete;

	/** Init the axis joint datas with stiffness / damping */
	void InitDatas(
		const int32_t ConstraintIndex,
		const bool bHasSoftLimits,
		const Real SoftStiffness,
		const Real SoftDamping,
		const Real HardStiffness,
		const bool bResetLambdas = true);

	/** Initialize the max force ( force is modified for acceleration mode and converted to positional impulse limit) */
	void SetMaxForce(
		const int32_t ConstraintIndex,
		const Real InMaxForce,
		const Real Dt);

	/** Update the axis joint datas with axis, limits, arms... */
	void UpdateDatas(
		const int32_t ConstraintIndex,
		const Vec3& DatasAxis,
		const Real DatasCX,
		const Real DatasRestitution,
		const bool bCheckLimit = true,
		const Vec3& DatasArm0 = vec3_zero(),
		const Vec3& DatasArm1 = vec3_zero(),
		const Real DatasVX = 0.0);

	/** Update the mass dependent datas */
	void UpdateMass(
		const int32_t ConstraintIndex,
		const Vec3& DatasIA0,
		const Vec3& DatasIA1,
		const Real DatasIM,
		const Real Dt,
		const bool bUsePositionBasedDrives);

	/** Apply the impulse limits to the impulse delta and net impulse */
	void ApplyMaxLambda(
		const int32_t ConstraintIndex,
		Real& DeltaLambda, 
		Real& Lambda);

	/** Apply the impulse limits to the impulse delta and net impulse in SIMD */
	
	

	struct Values
	{
		Vec3 ConstraintHardStiffness;
		Vec3 ConstraintSoftStiffness;
		Vec3 ConstraintSoftDamping;
		Vec3 ConstraintArms[3][2];
		Vec3 ConstraintAxis[3];
		Vec3 ConstraintLimits;
		Vec3 ConstraintSoftIM;
		Vec3 ConstraintHardIM;
		Vec3 ConstraintDRAxis[3][2];
		Vec3 ConstraintCX;
		Vec3 ConstraintLambda;
	};

	Values Data;

	Vec3 ConstraintMaxLambda;
	Vec3 SettingsSoftDamping;
	Vec3 SettingsSoftStiffness;
	Vec3 ConstraintVX;

	Vec3 ConstraintRestitution;
	Vec3 ConstraintLambdaVelocity;
	
	uint8_t bValidDatas0 : 1;
	uint8_t bValidDatas1 : 1;
	uint8_t bValidDatas2 : 1;
	uint8_t bLimitsCheck0 : 1;
	uint8_t bLimitsCheck1 : 1;
	uint8_t bLimitsCheck2 : 1;
	uint8_t bSoftLimit0 : 1;
	uint8_t bSoftLimit1 : 1;
	uint8_t bSoftLimit2 : 1;
	uint8_t bAccelerationMode : 1;
	uint8_t MotionType0 : 2;
	uint8_t MotionType1 : 2;
	uint8_t MotionType2 : 2;

	inline bool GetValidDatas(int32_t Index) const 
	{
		switch (Index)
		{
		case 0: return bValidDatas0;
		case 1: return bValidDatas1;
		case 2: return bValidDatas2;
		default: ;return false;
		}
	}

	inline bool GetLimitsCheck(int32_t Index) const
	{
		switch (Index)
		{
		case 0: return bLimitsCheck0;
		case 1: return bLimitsCheck1;
		case 2: return bLimitsCheck2;
		default: ;return false;
		}
	}

	inline bool GetSoftLimit(int32_t Index) const
	{
		switch (Index)
		{
		case 0: return bSoftLimit0;
		case 1: return bSoftLimit1;
		case 2: return bSoftLimit2;
		default: ;return false;
		}
	}

	inline JointMotionType GetMotionType(int32_t Index) const
	{
		switch (Index)
		{
		case 0: return JointMotionType(MotionType0);
		case 1: return JointMotionType(MotionType1);
		case 2: return JointMotionType(MotionType2);
		default: ;return JointMotionType();
		}
	}

	inline void SetValidDatas(int32_t Index, bool bValue)
	{
		switch (Index)
		{
		case 0: bValidDatas0 = bValue; break;
		case 1: bValidDatas1 = bValue; break;
		case 2: bValidDatas2 = bValue; break;
		default: ;
		}
	}

	inline void SetLimitsCheck(int32_t Index, bool bValue)
	{
		switch (Index)
		{
		case 0: bLimitsCheck0 = bValue; break;
		case 1: bLimitsCheck1 = bValue; break;
		case 2: bLimitsCheck2 = bValue; break;
		default: ;
		}
	}

	inline void SetSoftLimit(int32_t Index, bool bValue)
	{
		switch (Index)
		{
		case 0: bSoftLimit0 = bValue; break;
		case 1: bSoftLimit1 = bValue; break;
		case 2: bSoftLimit2 = bValue; break;
		default: ;
		}
	}

    inline void SetMotionType(int32_t Index, JointMotionType Value)
	{
		switch (Index)
		{
		case 0: MotionType0 = uint8_t(Value); break;
		case 1: MotionType1 = uint8_t(Value); break;
		case 2: MotionType2 = uint8_t(Value); break;
		default: ;
		}
	}

};
	
	/**
	 * Calculate new positions and rotations for a pair of bodies connected by a joint.
	 *
	 * This solver treats of the 6 possible constraints (up to 3 linear and 3 angular)
	 * individually and resolves them in sequence.
	 *
	 * \see FJointSolverCholesky
	 */
	class CachedJointSolver
	{
	public:
		static const int32_t MaxConstrainedBodies = 2;

		// Access to the SolverBodies that the constraint is operating on.
		// \note SolverBodies are transient and exist only as long as we are in the Island's constraint solver loop
		inline SolverBodyRef& Body(int32_t BodyIndex)
		{

			return SolverBodies[BodyIndex];
		}

		inline const SolverBodyRef& Body(int32_t BodyIndex) const
		{

			return SolverBodies[BodyIndex];
		}

		inline SolverBodyRef& Body0()
		{
			return SolverBodies[0];
		}

		inline const SolverBodyRef& Body0() const
		{
			return SolverBodies[0];
		}

		inline SolverBodyRef& Body1()
		{
			return SolverBodies[1];
		}

		inline const SolverBodyRef& Body1() const
		{
			return SolverBodies[1];
		}

		inline const Vec3 X(int BodyIndex) const
		{
			return Body(BodyIndex).x();
		}

		inline const Rotation3 R(int BodyIndex) const
		{
			return Body(BodyIndex).r();
		}

		inline const Vec3 P(int BodyIndex) const
		{
			// NOTE: Joints always use the latest post-correction position and rotation. This makes the joint error calculations non-linear and more robust against explosion
			// but adds a cost because we need to apply the latest correction each time we request the latest transform
			return Body(BodyIndex).corrected_p();
		}

		inline const Rotation3 Q(int BodyIndex) const
		{
			// NOTE: Joints always use the latest post-correction position and rotation. This makes the joint error calculations non-linear and more robust against explosion
			// but adds a cost because we need to apply the latest correction each time we request the latest transform
			return Body(BodyIndex).corrected_q();
		}

		inline const Vec3 V(int BodyIndex) const
		{
			return Body(BodyIndex).v();
		}

		inline const Vec3 W(int BodyIndex) const
		{
			return Body(BodyIndex).w();
		}

		inline Real InvM(int32_t BodyIndex) const
		{
			return InvMs[BodyIndex];
		}

		inline Matrix33 InvI(int32_t BodyIndex) const
		{
			return InvIs[BodyIndex];
		}

		inline bool IsDynamic(int32_t BodyIndex) const
		{
			return (InvM(BodyIndex) > 0);
		}

		// NOTE: This is a positional impulse
		inline Vec3 GetNetLinearImpulse() const
		{
			Vec3 Impulse = vec3_zero();
			

			for (int32_t Axis = 0; Axis < 3; ++Axis)
			{
				if (PositionConstraints.GetValidDatas(Axis))
				{
					Impulse += PositionConstraints.Data.ConstraintLambda[Axis] * PositionConstraints.Data.ConstraintAxis[Axis];
				}
				if (PositionDrives.GetValidDatas(Axis))
				{
					Impulse += PositionDrives.Data.ConstraintLambda[Axis] * PositionDrives.Data.ConstraintAxis[Axis];
				}
			}
			return Impulse;
		}

		// NOTE: This is a positional impulse
		inline Vec3 GetNetAngularImpulse() const
		{
			Vec3 Impulse = vec3_zero();
			

			for (int32_t Axis = 0; Axis < 3; ++Axis)
			{
				if (RotationConstraints.GetValidDatas(Axis))
				{
					Impulse += RotationConstraints.Data.ConstraintLambda[Axis] * RotationConstraints.Data.ConstraintAxis[Axis];
				}
				if (RotationDrives.GetValidDatas(Axis))
				{
					Impulse += RotationDrives.Data.ConstraintLambda[Axis] * RotationDrives.Data.ConstraintAxis[Axis];
				}
			}
			return Impulse;
		}

		inline Real GetLinearViolationSq() const
		{
			return -1.f;
		}

		inline Real GetAngularViolation() const
		{
			return -1.f;
		}

		inline int32_t GetNumActiveConstraints() const
		{
			// We use -1 as unitialized, but that should not be exposed outside the solver
			return max_r(NumActiveConstraints, 0);
		}

		inline bool GetIsActive() const
		{
			return bIsActive;
		}
		
		CachedJointSolver()
		{
		}

		void SetSolverBodies(SolverBodyState* SolverBody0, SolverBodyState* SolverBody1)
		{
			SolverBodies[0].set(SolverBody0);
			SolverBodies[1].set(SolverBody1);
		}

		// Called once per frame to initialize the joint solver from the joint settings
		void Init(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings,
			const RigidTransform3& XL0,
			const RigidTransform3& XL1);

		void InitProjection(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		void Deinit();

		// @todo(chaos): this doesn't do much now we have SolverBodies - remove it
		void Update(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		// Run the position solve for the constraints
		void ApplyConstraints(
			const Real Dt,
			const Real InSolverStiffness,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		// Run the velocity solve for the constraints
		void ApplyVelocityConstraints(
			const Real Dt,
			const Real InSolverStiffness,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		// Apply projection (a position solve where the parent has infinite mass) for the constraints
		// @todo(chaos): this can be build into the Apply phase when the whole solver is PBD
		void ApplyProjections(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings,
			const bool bLastIteration);

		void ApplyPositionProjection(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		void ApplyAxisPositionProjection(
			const Real LinearProjection,
			const int32_t ConstraintIndex);

		void ApplyRotationProjection(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		void ApplyAxisRotationProjection(
			const Real AngularProjection,
			const bool bLinearLocked,
			const int32_t ConstraintIndex);

		void ApplyTeleports(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		void ApplyPositionTeleport(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		void ApplyAxisPositionTeleport(
			const Real TeleportDistance,
			const int32_t ConstraintIndex);

		void ApplyRotationTeleport(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		void SetShockPropagationScales(
			const Real InvMScale0,
			const Real InvMScale1,
			const Real Dt);

		void SetIsBroken(const bool bInIsBroken)
		{
			bIsBroken = bInIsBroken;
		}

		bool IsBroken() const
		{
			return bIsBroken;
		}

		void SetIsViolating(const bool bInIsViolating)
		{
			bIsViolating = bInIsViolating;
		}

		bool IsViolating() const
		{
			return bIsViolating;
		}

		bool RequiresSolve() const
		{
			return !IsBroken() && (IsDynamic(0) || IsDynamic(1));
		}

	private:

		// Initialize state dependent on particle positions
		void InitDerivedState();

		// Update state dependent on particle positions (after moving one or both of them)
		void UpdateDerivedState(const int32_t BodyIndex);
		void UpdateDerivedState();

		void UpdateMass0(const Real& InInvM, const Vec3& InInvIL);
		void UpdateMass1(const Real& InInvM, const Vec3& InInvIL);

		// Check to see if this constraint still needs further solved
		// @todo(chaos): the term "active" is used inconsistently with the meaning elsewhere. Active should
		// mean "contributed impusles". Should use "solved" rather than "active"
		bool UpdateIsActive();

		/** Common function to apply the lagrange multiplier update */
		
		void ApplyPositionDelta(
			const int32_t BodyIndex,
			const Vec3& DP);

		void ApplyRotationDelta(
			const int32_t BodyIndex,
			const Vec3& DR);

		/** Init Position constraints */
		
		void InitPositionConstraints(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings,
			const bool bResetLambdas);

		void InitPositionDatasMass(
			AxisConstraintData& PositionDatas,
			const int32_t ConstraintIndex,
			const Real Dt);
		
		void InitPositionConstraintDatas(
			const int32_t ConstraintIndex,
			const Vec3& ConstraintAxis,
			const Real& ConstraintDelta,
			const Real ConstraintRestitution,
			const Real Dt,
			const Real ConstraintLimit,
			const JointMotionType JointType,
			const Vec3& ConstraintArm0,
			const Vec3& ConstraintArm1);

		void InitLockedPositionConstraint(
			const JointSettings& JointSettings,
			const Real Dt,
			const JointMotionType (&LinearMotion)[3]);

		void InitSphericalPositionConstraint(
			const JointSettings& JointSettings,
			const Real Dt);
		
		void InitCylindricalPositionConstraint(
			const JointSettings& JointSettings,
			const Real Dt,
			const int32_t AxisIndex);

		void InitPlanarPositionConstraint(
			const JointSettings& JointSettings,
			const Real Dt,
			const int32_t AxisIndex);
		
		/** Apply Position constraints */

		void ApplyPositionConstraints(
			const Real Dt);
		
		void ApplyAxisPositionConstraint(
			const int32_t ConstraintIndex,
			const Real Dt);

		
		void SolvePositionConstraintDelta(
			const int32_t ConstraintIndex, 
			const Real DeltaLambda,
			const AxisConstraintData& ConstraintDatas);

		void SolvePositionConstraintHard(
			const int32_t ConstraintIndex,
			const Real DeltaConstraint);

		void SolvePositionConstraintSoft(
			const int32_t ConstraintIndex,
			const Real DeltaConstraint,
			const Real Dt,
			const Real TargetVel);
		
		/** Apply Linear Velocity constraints */
		
		void ApplyLinearVelocityConstraints();

		void ApplyAxisVelocityConstraint(
			const int32_t ConstraintIndex);

		void SolveLinearVelocityConstraint(
			const int32_t ConstraintIndex,
			const Real TargetVel);
		
		/** Init Rotation constraints */
		
		void InitRotationConstraints(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings,
			const bool bResetLambdas);

		void CorrectAxisAngleConstraint(
			const JointSettings& JointSettings,
			const int32_t ConstraintIndex,
			Vec3& ConstraintAxis,
			Real& ConstraintAngle) const;

		void InitRotationConstraintDatas(
			const JointSettings& JointSettings,
			const int32_t ConstraintIndex,
			const Vec3& ConstraintAxis,
			const Real ConstraintAngle,
			const Real ConstraintRestitution,
			const Real Dt,
			const bool bCheckLimit);

		void InitRotationDatasMass(
			AxisConstraintData& RotationDatas, 
			const int32_t ConstraintIndex,
			const Real Dt);
		
		void InitTwistConstraint(
			const JointSettings& JointSettings,
			const Real Dt);
		
		void InitConeConstraint(
			const JointSettings& JointSettings,
			const Real Dt);

		void InitPyramidSwingConstraint(
		   const JointSettings& JointSettings,
		   const Real Dt,
		   const bool bApplySwing1,
		   const bool bApplySwing2);

		// One Swing axis is free, and the other locked. This applies the lock: Body1 Twist axis is confined to a plane.
		void InitSingleLockedSwingConstraint(
			const JointSettings& JointSettings,
			const Real Dt,
			const JointAngularConstraintIndex SwingConstraintIndex);

		// One Swing axis is free, and the other limited. This applies the limit: Body1 Twist axis is confined to space between two cones.
		void InitDualConeSwingConstraint(
			const JointSettings& JointSettings,
			const Real Dt,
			const JointAngularConstraintIndex SwingConstraintIndex);

		// One swing axis is locked, the other limited or locked. This applies the Limited axis (ApplyDualConeSwingConstraint is used for the locked axis).
		void InitSwingConstraint(
			const JointSettings& JointSettings,
			const JointSolverSettings& SolverSettings,
			const Real Dt,
			const JointAngularConstraintIndex SwingConstraintIndex);

		void InitLockedRotationConstraints(
			const JointSettings& JointSettings,
			const Real Dt,
			const bool bApplyTwist,
			const bool bApplySwing1,
			const bool bApplySwing2);

		/** Apply Rotation constraints */

		void ApplyRotationConstraints(
			const Real Dt);
		
		void ApplyRotationConstraint(
			const int32_t ConstraintIndex,
			const Real Dt);

		void SolveRotationConstraintDelta(
			const int32_t ConstraintIndex, 
			const Real DeltaLambda,
			const bool bIsSoftConstraint,
			const AxisConstraintData& ConstraintDatas);

		void SolveRotationConstraintHard(
			const int32_t ConstraintIndex,
			const Real DeltaConstraint);

		void SolveRotationConstraintSoft(
			const int32_t ConstraintIndex,
			const Real DeltaConstraint,
			const Real Dt,
			const Real TargetVel);

		/** Apply Angular velocity  constraint */

		void ApplyAngularVelocityConstraints();

		void SolveAngularVelocityConstraint(
			const int32_t ConstraintIndex,
			const Real TargetVel);

		void ApplyAngularVelocityConstraint(
			const int32_t ConstraintIndex);

		/** Init Position Drives */
		
		void InitPositionDrives(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		void InitAxisPositionDrive(
            const int32_t ConstraintIndex,
            const Vec3& ConstraintAxis,
            const Vec3& DeltaPosition,
            const Vec3& DeltaVelocity,
            const Real Dt);

		/** Apply Position Drives */
		
		void ApplyPositionDrives(
			const Real Dt);
		
		void ApplyAxisPositionDrive(
			const int32_t ConstraintIndex,
			const Real Dt);

		void ApplyPositionVelocityDrives(
			const Real Dt);

		void ApplyAxisPositionVelocityDrive(
			const int32_t ConstraintIndex,
			const Real Dt);

		/** Init Rotation Drives */

		void InitRotationDrives(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		void InitRotationConstraintDrive(
			const int32_t ConstraintIndex,
			const Vec3& ConstraintAxis,
			const Real Dt,
			const Real DeltaAngle);

		
		void InitSwingTwistDrives(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings,
			const bool bTwistDriveEnabled,
			const bool bSwing1DriveEnabled,
			const bool bSwing2DriveEnabled);
		
		void InitSLerpDrive(
			const Real Dt,
			const JointSolverSettings& SolverSettings,
			const JointSettings& JointSettings);

		/** Apply Rotation Drives */
		
		void ApplyRotationDrives(
			const Real Dt);
		
		void ApplyAxisRotationDrive(
			const int32_t ConstraintIndex,
			const Real Dt);

		void ApplyRotationVelocityDrives(
			const Real Dt);

		void ApplyAxisRotationVelocityDrive(
			const int32_t ConstraintIndex,
			const Real Dt);

		void SetInitConstraintVelocity(
			const Vec3& ConstraintArm0,
			const Vec3& ConstraintArm1);

		
		// The cached body state on which the joint operates
		SolverBodyRef SolverBodies[MaxConstrainedBodies];

		// Local-space constraint settings
		RigidTransform3 LocalConnectorXs[MaxConstrainedBodies];	// Local(CoM)-space joint connector transforms

		// World-space constraint settings
		Vec3 ConnectorXs[MaxConstrainedBodies];			// World-space joint connector positions
		Rotation3 ConnectorRs[MaxConstrainedBodies];		// World-space joint connector rotations
		Vec3 ConnectorWDts[MaxConstrainedBodies];			// World-space joint connector angular velocities * dt

		// XPBD Initial iteration world-space body state
		Vec3 InitConnectorXs[MaxConstrainedBodies];		// World-space joint connector positions
		Rotation3 InitConnectorRs[MaxConstrainedBodies];	// World-space joint connector rotations
		Vec3 InitConstraintVelocity;						// Initial relative velocity at the constrained position

		// Inverse Mass and Inertia
		Real InvMs[MaxConstrainedBodies];
		Matrix33 InvIs[MaxConstrainedBodies];				// World-space
		
		// Solver stiffness - increased over iterations for stability
		// \todo(chaos): remove Stiffness from SolverSettings (because it is not a solver constant)
		Real SolverStiffness;

		// Tolerances below which we stop solving
		Real PositionTolerance;							// Distance error below which we consider a constraint or drive solved
		Real AngleTolerance;								// Angle error below which we consider a constraint or drive solved

		// Tracking whether the solver is resolved
		Vec3 LastDPs[MaxConstrainedBodies];				// Positions at the beginning of the iteration
		Vec3 LastDQs[MaxConstrainedBodies];				// Rotations at the beginning of the iteration
		Vec3 CurrentPs[MaxConstrainedBodies];				// Positions at the beginning of the iteration
		Rotation3 CurrentQs[MaxConstrainedBodies];			// Rotations at the beginning of the iteration
		Vec3 InitConstraintAxisLinearVelocities;			// Linear velocities along the constraint axes at the beginning of the frame, used by restitution
		Vec3 InitConstraintAxisAngularVelocities;			// Angular velocities along the constraint axes at the beginning of the frame, used by restitution
		int32_t NumActiveConstraints;							// The number of active constraints and drives in the last iteration (-1 initial value)
		bool bIsActive;										// Whether any constraints actually moved any bodies in last iteration
		bool bUsePositionBasedDrives;						// Whether to apply velocity drive in the PBD step of the VBD step
		
		AxisConstraintData PositionConstraints;
		AxisConstraintData RotationConstraints;

		AxisConstraintData PositionDrives;
		AxisConstraintData RotationDrives;

		bool bIsBroken;
		bool bIsViolating;

		// dummy indices
		static constexpr int32_t PointPositionConstraintIndex = 0;
		static constexpr int32_t SphericalPositionConstraintIndex = 0;
		static constexpr int32_t PlanarPositionConstraintIndex = 0;

	private :
		/** Compute the body and connector state
		 * @param BodyIndex Index of the body (0,1) on which the state will be updated
		 */
		void ComputeBodyState(const int32_t BodyIndex);
	};

}  // namespace joint
}  // namespace phys
}  // namespace ages

#endif  // AGES_PHYS_CACHED_SOLVER_HPP
