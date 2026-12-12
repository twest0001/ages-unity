// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Source/Runtime/Experimental/Chaos/Private/Chaos/PBDJointConstraintUtilities.cpp
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
//
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// ADAPT: the functions the cached solver and container use, as free functions;
// solver-settings override fields dropped.
#include "joint_utilities.hpp"

#pragma GCC diagnostic ignored "-Wunused-parameter"

#pragma GCC diagnostic ignored "-Wunused-parameter"

namespace ages {
namespace phys {
namespace joint {

	static Real GetSwingAngleY(const Rotation3& RSwing)
	{
		return 4.0f * atan2_r(RSwing.y, 1.0f + RSwing.w);
	}

	static Real GetSwingAngleZ(const Rotation3& RSwing)
	{
		return 4.0f * atan2_r(RSwing.z, 1.0f + RSwing.w);   // AGES-AXIS-OK: joint frame, swing1 is about frame Z
	}

	// Iterative find near point on ellipse. Point InP, Radii R.
	// https://www.geometrictools.com/Documentation/DistancePointEllipseEllipsoid.pdf
	static Vec2 NearPointOnEllipse(const Vec2& P, const Vec2& R, const int MaxIts = 20, const Real Tolerance = 1.e-4f)
	{
		// Map point into first quadrant
		Vec2 PAbs = abs2(P);

		// Check for point on minor axis
		const Real Epsilon = 1.e-6f;
		if (R.x >= R.y)
		{
			if (PAbs.y < Epsilon)
			{
				return Vec2((P.x > 0.0f) ? R.x : -R.x, 0.0f);
			}
		}
		else
		{
			if (PAbs.x < Epsilon)
			{
				return Vec2(0.0f, (P.y > 0.0f)? R.y : -R.y);
			}
		}

		// Iterate to find nearest point
		Vec2 R2 = R * R;
		Vec2 RP = R * PAbs;
		Real T = max_r(RP.x - R2.x, RP.y - R2.y);
		Vec2 D;
		for (int32_t It = 0; It < MaxIts; ++It)
		{
			D = Vec2(1.0f / (T + R2.x), 1 / (T + R2.y));
			Vec2 RPD = RP * D;

			Vec2 FV = RPD * RPD;
			Real F = FV.x + FV.y - 1.0f;

			if (F < Tolerance)
			{
				return (R2 * P) * D;
			}

			Real DF = -2.0f * dot2(FV, D);
			T = T - F / DF;
		}

		// Too many iterations - return current value clamped
		Vec2 S = (R2 * P) * D;
		Vec2 SN = S / R;	
		return S / SN.size();
	}

	static bool GetEllipticalAxisError(const Vec3& SwingAxisRot, const Vec3& EllipseNormal, const Vec3& TwistAxis, Vec3& AxisLocal, Real& Error)
	{
		const Real R2 = SwingAxisRot.size_squared();
		const Real A = 1.0f - R2;
		const Real B = 1.0f / (1.0f + R2);
		const Real B2 = B * B;
		const Real V1 = 2.0f * A * B2;
		const Vec3 V2 = Vec3(A, 2.0f * SwingAxisRot.z, -2.0f * SwingAxisRot.y);
		const Real RD = dot(SwingAxisRot, EllipseNormal);
		const Real DV1 = -4.0f * RD * (3.0f - R2) * B2 * B;
		const Vec3 DV2 = Vec3(-2.0f * RD, 2.0f * EllipseNormal.z, -2.0f * EllipseNormal.y);
		
		const Vec3 Line = V1 * V2 - Vec3(1, 0, 0);   // AGES-AXIS-OK: joint frame, twist axis
		Vec3 Normal = V1 * DV2 + DV1 * V2;
		if (normalize_safe(Normal))
		{
			AxisLocal = cross(Line, Normal);
			Error = -dot(cross(Line, AxisLocal), TwistAxis);
			return true;
		}
		return false;
	}

	void GetSphericalAxisDelta(
		const Vec3& X0,
		const Vec3& X1,
		Vec3& Axis,
		Real& Delta)
	{
		Axis = vec3_zero();
		Delta = 0;

		const Vec3 DX = X1 - X0;
		const Real DXLen = DX.size();
		if (DXLen > kKindaSmallNumber)
		{
			Axis = DX / DXLen;
			Delta = DXLen;
		}
	}

	void GetCylindricalAxesDeltas(
		const Rotation3& R0,
		const Vec3& X0,
		const Vec3& X1,
		const int32_t CylinderAxisIndex,
		Vec3& CylinderAxis,
		Real& CylinderDelta,
		Vec3& RadialAxis,
		Real& RadialDelta)
	{
		CylinderAxis = vec3_zero();
		CylinderDelta = 0;
		RadialAxis = vec3_zero();
		RadialDelta = 0;

		Vec3 DX = X1 - X0;

		const Rotation3& R0M = R0;
		CylinderAxis = rotation_axis(R0M, CylinderAxisIndex);
		CylinderDelta = dot(DX, CylinderAxis);

		DX = DX - CylinderDelta * CylinderAxis;
		const Real DXLen = DX.size();
		if (DXLen > kKindaSmallNumber)
		{
			RadialAxis = DX / DXLen;
			RadialDelta = DXLen;
		}
	}

	void GetPlanarAxisDelta(
		const Rotation3& R0,
		const Vec3& X0,
		const Vec3& X1,
		const int32_t PlaneAxisIndex,
		Vec3& Axis,
		Real& Delta)
	{
		const Rotation3& R0M = R0;
		Axis = rotation_axis(R0M, PlaneAxisIndex);
		Delta = dot(X1 - X0, Axis);
	}

	void DecomposeSwingTwistLocal(const Rotation3& R0, const Rotation3& R1, Rotation3& R01Swing, Rotation3& R01Twist)
	{
		const Rotation3 R01 = R0.inverse() * R1;
		to_swing_twist_x(R01, R01Swing, R01Twist);
	}

	void GetSwingTwistAngles(const Rotation3& R0, const Rotation3& R1, Real& TwistAngle, Real& Swing1Angle, Real& Swing2Angle)
	{
		Rotation3 R01Twist, R01Swing;
		DecomposeSwingTwistLocal(R0, R1, R01Swing, R01Twist);
		TwistAngle = GetTwistAngle(R01Twist);
		// @todo(ccaulfield): makes assumptions about Swing1 and Swing2 axes - fix this
		Swing1Angle = GetSwingAngleZ(R01Swing);
		Swing2Angle = GetSwingAngleY(R01Swing);
	}

	Real GetTwistAngle(const Rotation3& InTwist)
	{
		Rotation3 Twist = normalized(InTwist);
		Real Angle = quat_angle(Twist);
		if (Angle > kPi)
		{
			Angle = Angle - (Real)2 * kPi;
		}
		if (Twist.x < 0.0f)
		{
			Angle = -Angle;
		}
		return Angle;
	}

	void GetTwistAxisAngle(
		const Rotation3& R0,
		const Rotation3& R1,
		Vec3& Axis,
		Real& Angle)
	{
		Rotation3 R01Twist, R01Swing;
		DecomposeSwingTwistLocal(R0, R1, R01Swing, R01Twist);

		Axis = R1 * JointConstants::twist_axis();
		Angle = GetTwistAngle(R01Twist);
	}

	void GetConeAxisAngleLocal(
		const Rotation3& R0,
		const Rotation3& R1,
		const Real AngleTolerance,
		Vec3& AxisLocal,
		Real& Angle)
	{
		// Decompose rotation of body 1 relative to body 0 into swing and twist rotations, assuming twist is X axis
		Rotation3 R01Twist, R01Swing;
		DecomposeSwingTwistLocal(R0, R1, R01Swing, R01Twist);

		to_axis_angle_safe(R01Swing, AxisLocal, Angle, JointConstants::swing1_axis(), AngleTolerance);
		if (Angle > kPi)
		{
			Angle = Angle - (Real)2 * kPi;
		}
	}

	void GetCircularConeAxisErrorLocal(
		const Rotation3& R0,
		const Rotation3& R1,
		const Real SwingLimit,
		Vec3& AxisLocal,
		Real& Error)
	{
		Rotation3 R01Twist, R01Swing;
		DecomposeSwingTwistLocal(R0, R1, R01Swing, R01Twist);

		Real Angle = 0.0f;
		to_axis_angle_safe(R01Swing, AxisLocal, Angle, JointConstants::swing1_axis(), 1.e-6f);

		Error = 0.0f;
		if (Angle > SwingLimit)
		{
			Error = Angle - SwingLimit;
		}
		else if (Angle < -SwingLimit)
		{
			Error = Angle + SwingLimit;
		}
	}

	void GetEllipticalConeAxisErrorLocal(
		const Rotation3& R0,
		const Rotation3& R1,
		const Real SwingLimitY,
		const Real SwingLimitZ,
		Vec3& AxisLocal,
		Real& Error)
	{
		if (nearly_equal(SwingLimitY, SwingLimitZ, (Real)1.e-3))
		{ 
			GetCircularConeAxisErrorLocal(R0, R1, SwingLimitY, AxisLocal, Error);
			return;
		}

		AxisLocal = JointConstants::swing1_axis();
		Error = 0.;

		Rotation3 R01Twist, R01Swing;
		DecomposeSwingTwistLocal(R0, R1, R01Swing, R01Twist);

		const Vec2 SwingAngles = Vec2(GetSwingAngleY(R01Swing), GetSwingAngleZ(R01Swing));
		const Vec2 SwingLimits = Vec2(SwingLimitY, SwingLimitZ);

		// Transform onto a circle to see if we are within the ellipse
		const Vec2 CircleMappedAngles = SwingAngles / SwingLimits;
		if (CircleMappedAngles.size_squared() > 1.0f)
		{
			// Map the swing to a position on the elliptical limits
			const Vec2 ClampedSwingAngles = NearPointOnEllipse(SwingAngles, SwingLimits);

			// Get the ellipse normal
			const Vec2 ClampedNormal = ClampedSwingAngles / (SwingLimits * SwingLimits);

			// Calculate the axis and error
			const Vec3 TwistAxis = rotation_axis(R01Swing, 0);
			const Vec3 SwingRotAxis = Vec3(0.0f, tan_r(ClampedSwingAngles.x / 4.0f), tan_r(ClampedSwingAngles.y / 4.0f));
			const Vec3 EllipseNormal = Vec3(0.0f, ClampedNormal.x, ClampedNormal.y);
			GetEllipticalAxisError(SwingRotAxis, EllipseNormal, TwistAxis, AxisLocal, Error);
		}
	}

	void GetLockedSwingAxisAngle(
		const Rotation3& R0,
		const Rotation3& R1,
		const JointAngularConstraintIndex SwingConstraintIndex,
		Vec3& Axis,
		Real& Angle)
	{
		// NOTE: this differs from GetDualConeSwingAxisAngle in that it returns an axis with length Sin(SwingAngle)
		// and an Angle that is actually Sin(SwingAngle). This allows it to be used when we get closer to degenerate twist angles.
		Vec3 Twist1 = R1 * JointConstants::twist_axis();
		Vec3 Swing0 = R0 * OtherSwingAxis(SwingConstraintIndex);
		Axis = cross(Swing0, Twist1);
		Angle = -dot(Swing0, Twist1);
	}

	void GetDualConeSwingAxisAngle(
		const Rotation3& R0,
		const Rotation3& R1,
		const JointAngularConstraintIndex SwingConstraintIndex,
		Vec3& Axis,
		Real& Angle)
	{
		Vec3 Twist1 = R1 * JointConstants::twist_axis();
		Vec3 Swing0 = R0 * OtherSwingAxis(SwingConstraintIndex);
		Axis = cross(Swing0, Twist1);
		Angle = 0.0f;
		if (normalize_safe(Axis, kKindaSmallNumber))
		{
			Real SwingTwistDot = dot(Swing0, Twist1);
			Angle = asin_r(clamp_r(-SwingTwistDot, Real(-1), Real(1)));
		}
	}

	void GetSwingAxisAngle(
		const Rotation3& R0,
		const Rotation3& R1,
		const Real AngleTolerance,
		const JointAngularConstraintIndex SwingConstraintIndex,
		Vec3& Axis,
		Real& Angle)
	{
		// Decompose rotation of body 1 relative to body 0 into swing and twist rotations, assuming twist is X axis
		Rotation3 R01Twist, R01Swing;
		DecomposeSwingTwistLocal(R0, R1, R01Swing, R01Twist);
		const Real R01SwingYorZ = (AxisIndex(SwingConstraintIndex) == 2) ? R01Swing.z : R01Swing.y;	// Can't index a quat :(
		Angle = 4.0f * atan2_r(R01SwingYorZ, (Real)(1. + R01Swing.w));
		const Vec3& AxisLocal = (SwingConstraintIndex == JointAngularConstraintIndex::Swing1) ? JointConstants::swing1_axis() : JointConstants::swing2_axis();
		Axis = R0 * AxisLocal;
	}

	void GetLockedRotationAxes(const Rotation3& R0, const Rotation3& R1, Vec3& Axis0, Vec3& Axis1, Vec3& Axis2)
	{
		const Real W0 = R0.w;
		const Real W1 = R1.w;
		const Vec3 V0 = Vec3(R0.x, R0.y, R0.z);
		const Vec3 V1 = Vec3(R1.x, R1.y, R1.z);

		const Vec3 C = V1 * W0 + V0 * W1;
		const Real D0 = W0 * W1;
		const Real D1 = dot(V0, V1);
		const Real D = D0 - D1;

		Axis0 = 0.5f * (V0 * V1.x + V1 * V0.x + Vec3(D, C.z, -C.y));
		Axis1 = 0.5f * (V0 * V1.y + V1 * V0.y + Vec3(-C.z, D, C.x));
		Axis2 = 0.5f * (V0 * V1.z + V1 * V0.z + Vec3(C.y, -C.x, D));

		// Handle degenerate case of 180 deg swing
		if (abs_r(D0 + D1) < kSmallNumber)
		{
			const Real Epsilon = kSmallNumber;
			Axis0.x += Epsilon;
			Axis1.y += Epsilon;
			Axis2.z += Epsilon;
		}
	}
	

	Real GetConeAngleLimit(
		const JointSettings& JointSettings,
		const Vec3& SwingAxisLocal,
		const Real SwingAngle)
	{
		// Calculate swing limit for the current swing axis
		const Real Swing1Limit = JointSettings.angular_limits[(int32_t)JointAngularConstraintIndex::Swing1];
		const Real Swing2Limit = JointSettings.angular_limits[(int32_t)JointAngularConstraintIndex::Swing2];

		// Circular swing limit
		Real SwingAngleMax = Swing1Limit;

		// Elliptical swing limit
		// @todo(ccaulfield): do elliptical constraints properly (axis is still for circular limit)
		if (!nearly_equal(Swing1Limit, Swing2Limit, (Real)kKindaSmallNumber))
		{
			// Map swing axis to ellipse and calculate limit for this swing axis
			const Real DotSwing1 = abs_r(dot(SwingAxisLocal, JointConstants::swing1_axis()));
			const Real DotSwing2 = abs_r(dot(SwingAxisLocal, JointConstants::swing2_axis()));
			SwingAngleMax = sqrt_r(Swing1Limit * DotSwing1 * Swing1Limit * DotSwing1 + Swing2Limit * DotSwing2 * Swing2Limit * DotSwing2);
		}

		return SwingAngleMax;
	}

	bool GetSoftLinearLimitEnabled(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_linear_limits_enabled && !kJointDisableSoftLimits;
	}

	bool GetSoftTwistLimitEnabled(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_twist_limits_enabled && !kJointDisableSoftLimits;
	}

	bool GetSoftSwingLimitEnabled(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_swing_limits_enabled && !kJointDisableSoftLimits;
	}

	Real GetLinearStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.stiffness;
	}

	Real GetSoftLinearStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_linear_stiffness;
	}

	Real GetSoftLinearDamping(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_linear_damping;
	}

	Real GetTwistStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.stiffness;
	}

	Real GetSoftTwistStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_twist_stiffness;
	}

	Real GetSoftTwistDamping(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_twist_damping;
	}

	Real GetSwingStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.stiffness;
	}

	Real GetSoftSwingStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_swing_stiffness;
	}

	Real GetSoftSwingDamping(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.soft_swing_damping;
	}

	Real GetLinearDriveStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings,
		const int32_t AxisIndex)
	{
		if (JointSettings.linear_position_drive_enabled[AxisIndex])
		{
			return JointSettings.linear_drive_stiffness[AxisIndex];
		}
		return 0.0f;
	}

	Real GetLinearDriveDamping(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings,
		const int32_t AxisIndex)
	{
		if (JointSettings.linear_velocity_drive_enabled[AxisIndex])
		{
			return JointSettings.linear_drive_damping[AxisIndex];
		}
		return 0.0f;
	}

	Real GetAngularTwistDriveStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		if (JointSettings.angular_twist_position_drive_enabled)
		{
			return JointSettings.angular_drive_stiffness[(int)JointAngularConstraintIndex::Twist];
		}
		return 0.0f;
	}

	Real GetAngularTwistDriveDamping(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		if (JointSettings.angular_twist_velocity_drive_enabled)
		{
			return JointSettings.angular_drive_damping[(int)JointAngularConstraintIndex::Twist];
		}
		return 0.0f;
	}

	Real GetAngularTwistDriveTorqueLimit(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		if (JointSettings.angular_twist_velocity_drive_enabled)
		{
			return JointSettings.angular_drive_max_torque[(int)JointAngularConstraintIndex::Twist];
		}
		return 0.0f;
	}

	Real GetAngularSwingDriveStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		if (JointSettings.angular_swing_position_drive_enabled)
		{
			return JointSettings.angular_drive_stiffness[(int)JointAngularConstraintIndex::Swing1];
		}
		return 0.0f;
	}

	Real GetAngularSwingDriveDamping(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		if (JointSettings.angular_swing_velocity_drive_enabled)
		{
			return JointSettings.angular_drive_damping[(int)JointAngularConstraintIndex::Swing1];
		}
		return 0.0f;
	}

	Real GetAngularSwingDriveTorqueLimit(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		if (JointSettings.angular_swing_velocity_drive_enabled)
		{
			return JointSettings.angular_drive_max_torque[(int)JointAngularConstraintIndex::Swing1];
		}
		return 0.0f;
	}

	Real GetAngularSLerpDriveStiffness(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		if (JointSettings.angular_slerp_position_drive_enabled)
		{
			return JointSettings.angular_drive_stiffness[(int)JointAngularConstraintIndex::Twist];
		}
		return 0.0f;
	}

	Real GetAngularSLerpDriveDamping(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		if (JointSettings.angular_slerp_velocity_drive_enabled)
		{
			return JointSettings.angular_drive_damping[(int)JointAngularConstraintIndex::Twist];
		}
		return 0.0f;
	}

	Real GetLinearProjection(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.linear_projection;
	}

	Real GetAngularProjection(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.angular_projection;
	}

	bool GetLinearSoftAccelerationMode(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.linear_soft_force_mode == JointForceMode::Acceleration;
	}

	bool GetAngularSoftAccelerationMode(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.angular_soft_force_mode == JointForceMode::Acceleration;
	}

	bool GetLinearDriveAccelerationMode(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.linear_drive_force_mode == JointForceMode::Acceleration;
	}

	bool GetAngularDriveAccelerationMode(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		return JointSettings.angular_drive_force_mode == JointForceMode::Acceleration;
	}

	Real GetShockPropagationInvMassScale(
		const JointSolverSettings& SolverSettings,
		const JointSettings& JointSettings)
	{
		// ShockProagation setting is a alpha. For an alpha of 0 we want an invmass scale of 1, and vice-versa
		return Real(1) - JointSettings.shock_propagation;
	}

	Vec3 ConditionInertia(const Vec3& InI, const Real MaxRatio)
	{
		Real IMin = min_component(InI);
		Real IMax = max_component(InI);
		if ((MaxRatio > 0) && (IMin > 0))
		{
			Real Ratio = IMax / IMin;
			if (Ratio > MaxRatio)
			{
				Real MinIMin = IMax / MaxRatio;
				return Vec3(
					lerp_r(MinIMin, IMax, (InI.x - IMin) / (IMax - IMin)),
					lerp_r(MinIMin, IMax, (InI.y - IMin) / (IMax - IMin)),
					lerp_r(MinIMin, IMax, (InI.z - IMin) / (IMax - IMin)));
			}
		}
		return InI;
	}

	
	Vec3 ConditionParentInertia(const Vec3& IParent, const Vec3& IChild, const Real MinRatio)
	{
		if (MinRatio > 0)
		{
			Real IParentMax = max_component(IParent);
			Real IChildMax = max_component(IChild);
			if ((IParentMax > 0) && (IChildMax > 0))
			{
				Real Ratio = IParentMax / IChildMax;
				if (Ratio < MinRatio)
				{
					Real Multiplier = MinRatio / Ratio;
					return IParent * Multiplier;
				}
			}
		}
		return IParent;
	}

	
	Real ConditionParentMass(const Real MParent, const Real MChild, const Real MinRatio)
	{
		if ((MinRatio > 0) && (MParent > 0) && (MChild > 0))
		{
			Real Ratio = MParent / MChild;
			if (Ratio < MinRatio)
			{
				Real Multiplier = MinRatio / Ratio;
				return MParent * Multiplier;
			}
		}
		return MParent;
	}

	
	// @todo(ccaulfield): should also take into account the length of the joint connector to prevent over-rotation
	void ConditionInverseMassAndInertia(
		const Real& InInvMParent,
		const Real& InInvMChild,
		const Vec3& InInvIParent,
		const Vec3& InInvIChild,
		const Real MinParentMassRatio,
		const Real MaxInertiaRatio,
		Real& OutInvMParent,
		Real& OutInvMChild,
		Vec3& OutInvIParent,
		Vec3& OutInvIChild)
	{
		Real MParent = 0.0f;
		Vec3 IParent = vec3_zero();
		Real MChild = 0.0f;
		Vec3 IChild = vec3_zero();

		// Set up inertia so that it is more uniform (reduce the maximum ratio of the inertia about each axis)
		if (InInvMParent > 0)
		{
			MParent = 1.0f / InInvMParent;
			IParent = ConditionInertia(Vec3(1.0f / InInvIParent.x, 1.0f / InInvIParent.y, 1.0f / InInvIParent.z), MaxInertiaRatio);
		}
		if (InInvMChild > 0)
		{
			MChild = 1.0f / InInvMChild;
			IChild = ConditionInertia(Vec3(1.0f / InInvIChild.x, 1.0f / InInvIChild.y, 1.0f / InInvIChild.z), MaxInertiaRatio);
		}

		// Set up relative mass and inertia so that the parent cannot be much lighter than the child
		if ((InInvMParent > 0) && (InInvMChild > 0))
		{
			MParent = ConditionParentMass(MParent, MChild, MinParentMassRatio);
			IParent = ConditionParentInertia(IParent, IChild, MinParentMassRatio);
		}

		// Map back to inverses
		if (InInvMParent > 0)
		{
			OutInvMParent = (Real)1 / MParent;
			OutInvIParent = Vec3((Real)1 / IParent.x, (Real)1 / IParent.y, (Real)1 / IParent.z);
		}
		else
		{
			OutInvMParent = 0.f;
			OutInvIParent = vec3_zero();
		}
		if (InInvMChild > 0)
		{
			OutInvMChild = (Real)1 / MChild;
			OutInvIChild = Vec3((Real)1 / IChild.x, (Real)1 / IChild.y, (Real)1 / IChild.z);
		}
		else
		{
			OutInvMChild = 0.f;
			OutInvIChild = vec3_zero();
		}
	}

	void ConditionInverseMassAndInertia(
		Real& InOutInvMParent,
		Real& InOutInvMChild,
		Vec3& InOutInvIParent,
		Vec3& InOutInvIChild,
		const Real MinParentMassRatio,
		const Real MaxInertiaRatio)
	{
		ConditionInverseMassAndInertia(InOutInvMParent, InOutInvMChild, InOutInvIParent, InOutInvIChild, MinParentMassRatio, MaxInertiaRatio, InOutInvMParent, InOutInvMChild, InOutInvIParent, InOutInvIChild);
	}

}  // namespace joint
}  // namespace phys
}  // namespace ages
