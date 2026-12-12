// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Plugins/Experimental/GameplayTargetingSystem: Tasks/*.h (task properties and shapes)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Gameplay
{
    public enum AreaShape { Box = 0, Cylinder = 1, Sphere = 2, Capsule = 3, SourceCollider = 4 }

    public enum TraceShape { Line = 0, Sphere = 1, Capsule = 2, Box = 3 }

    [Serializable]
    public abstract class TargetingTask
    {
        internal abstract AgesGplayTargetTaskDef Def(List<uint> tags);

        protected static uint Flag(bool on, uint flag) => on ? flag : 0u;
    }

    /// <summary>Vectors are (right, up, forward) as authored, cooked as (forward, right, up).</summary>
    [Serializable]
    public abstract class SelectionTask : TargetingTask
    {
        public int collisionFilter;
        public bool ignoreSource;
        public bool ignoreInstigator;
        public bool complexCollision;
        public Vector3 offset;
        [Tooltip("Area selections only in the original: the offset follows the source's rotation.")]
        public bool offsetInSourceFrame;
        [Tooltip("Euler angles added to the shape's frame, as Quaternion.Euler takes them.")]
        public Vector3 rotation;

        protected unsafe AgesGplayTargetTaskDef Base(uint type)
        {
            var d = new AgesGplayTargetTaskDef
            {
                type = type,
                filter_id = (uint)collisionFilter,
                flags = Flag(ignoreSource, AgesGplayDefsH.AGES_GPLAY_TASKF_IGNORE_SOURCE)
                    | Flag(ignoreInstigator, AgesGplayDefsH.AGES_GPLAY_TASKF_IGNORE_INSTIGATOR)
                    | Flag(complexCollision, AgesGplayDefsH.AGES_GPLAY_TASKF_COMPLEX)
                    | Flag(offsetInSourceFrame, AgesGplayDefsH.AGES_GPLAY_TASKF_RELATIVE_OFFSET),
            };
            d.offset[0] = offset.z;
            d.offset[1] = offset.x;
            d.offset[2] = offset.y;
            // Yaw, pitch, roll in radians. Positive pitch and roll are nose up
            // and right side down, the reverse of Unity's x and z angles.
            d.rotation[0] = rotation.y * Mathf.Deg2Rad;
            d.rotation[1] = -rotation.x * Mathf.Deg2Rad;
            d.rotation[2] = -rotation.z * Mathf.Deg2Rad;
            return d;
        }
    }

    [Serializable]
    public class AreaSelection : SelectionTask
    {
        public AreaShape shape = AreaShape.Sphere;
        public Vector3 halfExtents = Vector3.one;
        public float radius = 5f;
        public float halfHeight = 1f;
        [Tooltip("Source collider shape: the component tag to look for.")]
        public string sourceComponent;

        internal override unsafe AgesGplayTargetTaskDef Def(List<uint> tags)
        {
            var d = Base(AgesGplayDefsH.AGES_GPLAY_TASK_SELECT_AOE);
            d.shape = (uint)shape;
            d.half_extents[0] = halfExtents.z;
            d.half_extents[1] = halfExtents.x;
            d.half_extents[2] = halfExtents.y;
            d.radius = radius;
            d.half_height = halfHeight;
            if (shape == AreaShape.SourceCollider) d.host_kind = AgesCore.NameId(sourceComponent);
            return d;
        }
    }

    [Serializable]
    public class TraceSelection : SelectionTask
    {
        public TraceShape shape = TraceShape.Line;
        public bool allHits;
        public float length = 20f;
        [Tooltip("Zero: along the request's aim.")]
        public Vector3 direction;
        public Vector3 halfExtents = Vector3.one * 0.25f;
        public float radius = 0.25f;
        public float halfHeight = 0.5f;

        internal override unsafe AgesGplayTargetTaskDef Def(List<uint> tags)
        {
            var d = Base(AgesGplayDefsH.AGES_GPLAY_TASK_SELECT_TRACE);
            d.shape = (uint)shape;
            d.flags |= Flag(allHits, AgesGplayDefsH.AGES_GPLAY_TASKF_MULTI);
            d.length = length;
            d.direction[0] = direction.z;
            d.direction[1] = direction.x;
            d.direction[2] = direction.y;
            d.half_extents[0] = halfExtents.z;
            d.half_extents[1] = halfExtents.x;
            d.half_extents[2] = halfExtents.y;
            d.radius = radius;
            d.half_height = halfHeight;
            return d;
        }
    }

    [Serializable]
    public class SourceSelection : TargetingTask
    {
        internal override AgesGplayTargetTaskDef Def(List<uint> tags) =>
            new AgesGplayTargetTaskDef { type = AgesGplayDefsH.AGES_GPLAY_TASK_SELECT_SOURCE };
    }

    [Serializable]
    public class ClassFilter : TargetingTask
    {
        public string[] required = new string[0];
        public string[] ignored = new string[0];

        internal override AgesGplayTargetTaskDef Def(List<uint> tags)
        {
            var d = new AgesGplayTargetTaskDef { type = AgesGplayDefsH.AGES_GPLAY_TASK_FILTER_CLASS };
            d.required_begin = (uint)tags.Count;
            foreach (var t in required) tags.Add(AgesCore.TagId(t));
            d.required_count = (uint)required.Length;
            d.ignored_begin = (uint)tags.Count;
            foreach (var t in ignored) tags.Add(AgesCore.TagId(t));
            d.ignored_count = (uint)ignored.Length;
            return d;
        }
    }

    public enum HostStep { Select = 4, Filter = 6, Sort = 8 }

    /// <summary>A step the project's IHostTargetTask answers.</summary>
    [Serializable]
    public class HostTaskStep : TargetingTask
    {
        public HostStep step = HostStep.Filter;
        public string kind;
        public bool ascending = true;

        internal override AgesGplayTargetTaskDef Def(List<uint> tags) => new AgesGplayTargetTaskDef
        {
            type = (uint)step,
            host_kind = AgesCore.NameId(kind),
            flags = Flag(ascending, AgesGplayDefsH.AGES_GPLAY_TASKF_ASCENDING),
        };
    }

    [Serializable]
    public class DistanceSort : TargetingTask
    {
        public bool ascending = true;
        public bool toCollider;

        internal override AgesGplayTargetTaskDef Def(List<uint> tags) => new AgesGplayTargetTaskDef
        {
            type = AgesGplayDefsH.AGES_GPLAY_TASK_SORT_DISTANCE,
            flags = Flag(ascending, AgesGplayDefsH.AGES_GPLAY_TASKF_ASCENDING)
                | Flag(toCollider, AgesGplayDefsH.AGES_GPLAY_TASKF_DISTANCE_TO_COLLIDER),
        };
    }

    /// <summary>Select, filter and sort targets: the tasks run in order.</summary>
    [CreateAssetMenu(menuName = "AGES/Gameplay/Targeting Preset")]
    public class TargetingPresetAsset : GameplayAsset
    {
        [SerializeReference] public List<TargetingTask> tasks = new List<TargetingTask>();

        protected override byte[] Cook()
        {
            if (tasks.Count < 1 || tasks.Count > AgesGplayH.AGES_GPLAY_MAX_TARGET_TASKS || tasks.Contains(null))
                throw new InvalidOperationException($"{name}: a preset needs 1 to {AgesGplayH.AGES_GPLAY_MAX_TARGET_TASKS} tasks");
            var tags = new List<uint>();
            var defs = new List<AgesGplayTargetTaskDef>();
            foreach (var t in tasks) defs.Add(t.Def(tags));
            var blob = new List<byte>();
            BlobBytes.Add(blob, new AgesGplayTargetHeader
            {
                magic = AgesGplayDefsH.AGES_GPLAY_TARGET_MAGIC,
                version = AgesGplayDefsH.AGES_GPLAY_ASSET_VERSION,
                task_count = (uint)defs.Count,
                tag_count = (uint)tags.Count,
            });
            foreach (var d in defs) BlobBytes.Add(blob, d);
            foreach (var t in tags) BlobBytes.Add(blob, t);
            return BlobBytes.Finish(blob);
        }
    }
}
