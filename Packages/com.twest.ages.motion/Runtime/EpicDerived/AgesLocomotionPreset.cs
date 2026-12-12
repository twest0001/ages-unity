// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Animation/PoseSearch/Source/Runtime/Private/PoseSearchFeatureChannel_{Trajectory,Pose}.cpp
//           (the default samples, flags and weights of a locomotion schema)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace Ages.Motion
{
    public sealed partial class AgesMotionSchema
    {
        /// <summary>The usual locomotion schema: past and future trajectory, and the feet.</summary>
        public void AddLocomotionChannels(string leftFoot, string rightFoot)
        {
            var trajectory = new AgesMotionChannel { kind = AgesChannelKind.Trajectory, weight = 7f };
            void Sample(float offset, float weight, AgesTrajectoryFeatures features) =>
                trajectory.samples.Add(new AgesMotionTrajectoryPoint { offset = offset, weight = weight, features = features });
            Sample(-0.4f, 0.4f, AgesTrajectoryFeatures.PositionHorizontal);
            Sample(0f, 2f, AgesTrajectoryFeatures.VelocityHorizontal | AgesTrajectoryFeatures.FacingHorizontal);
            Sample(0.35f, 0.7f, AgesTrajectoryFeatures.PositionHorizontal | AgesTrajectoryFeatures.FacingHorizontal);
            Sample(0.7f, 0.5f, AgesTrajectoryFeatures.VelocityHorizontal | AgesTrajectoryFeatures.PositionHorizontal |
                               AgesTrajectoryFeatures.FacingHorizontal);

            var pose = new AgesMotionChannel { kind = AgesChannelKind.Pose, weight = 1f };
            const AgesPoseFeatures feet = AgesPoseFeatures.Position | AgesPoseFeatures.Velocity;
            pose.bones.Add(new AgesMotionBone { bone = leftFoot, features = feet });
            pose.bones.Add(new AgesMotionBone { bone = rightFoot, features = feet });
            channels.Add(trajectory);
            channels.Add(pose);
        }
    }
}
