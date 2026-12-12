// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Facerig
{
    /// <summary>
    /// A face rig built in code (rig_cook). Units and axes are the host's: parent-relative
    /// metres, rotation outputs in radians (q = qz * qy * qx), scale as additive deltas.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // one cached callback delegate
    public sealed class FaceRigDescription
    {
        public struct Joint
        {
            public string name;
            public int parent; // index of an earlier joint, or -1
            public Vector3 position;
            public Quaternion rotation;
            public Vector3 scale;
        }

        /// <summary>
        /// values[r * inputs.Length + c] * input c adds into outputs[r] (= joint * 9 + attribute).
        /// LOD l uses the first lodRowCounts[l] rows.
        /// </summary>
        public sealed class JointGroup
        {
            public ushort[] inputs, outputs, lodRowCounts;
            public float[] values;
        }

        public enum PoseDistance : byte { Euclidean, Quaternion, Swing, Twist }
        public enum PoseKernel : byte { Gaussian, Exponential, Linear, Cubic, Quintic }

        /// <summary>
        /// Compares some input-buffer values with one target per pose. Quaternion distances read
        /// the inputs in groups of four (x y z w). targets holds poses.Length rows of inputs.Length.
        /// </summary>
        public sealed class PoseSolver
        {
            public ushort[] inputs, poses;
            public float[] targets;
            public bool interpolative, alwaysNormalize, automaticRadius;
            public PoseDistance distance;
            public PoseKernel kernel = PoseKernel.Gaussian;
            public int twistAxis; // 0 X, 1 Y, 2 Z
            public float radius = 1f, weightThreshold;
        }

        /// <summary>
        /// Adds weight * weights[i] into outputs[i], a pose control: an input-buffer index from
        /// rawNames.Length + correctiveCount. The values of inputs multiply the weight.
        /// </summary>
        public sealed class DriverPose
        {
            public float scale = 1f;
            public ushort[] inputs = Array.Empty<ushort>();
            public ushort[] outputs = Array.Empty<ushort>();
            public float[] weights = Array.Empty<float>();
        }

        public int lodCount = 1;
        public Joint[] joints = Array.Empty<Joint>();
        public string[] guiNames = Array.Empty<string>();
        public string[] rawNames = Array.Empty<string>();
        public string[] blendShapeNames = Array.Empty<string>();
        public string[] animMapNames = Array.Empty<string>();
        public AgesFacerigMapRow[] guiRows = Array.Empty<AgesFacerigMapRow>();
        public int correctiveCount;
        public AgesFacerigCorrectiveTerm[] correctiveTerms = Array.Empty<AgesFacerigCorrectiveTerm>();
        public List<JointGroup> jointGroups = new List<JointGroup>();
        public AgesFacerigBlendBinding[] blendBindings = Array.Empty<AgesFacerigBlendBinding>();
        public uint[] lodBlendBindingCounts = Array.Empty<uint>();
        public AgesFacerigMapRow[] mapRows = Array.Empty<AgesFacerigMapRow>();
        public uint[] lodMapRowCounts = Array.Empty<uint>();
        public int poseControlCount;
        public List<PoseSolver> poseSolvers = new List<PoseSolver>(); // run in order
        public List<DriverPose> poses = new List<DriverPose>();
        public uint[] lodPoseSolverCounts = Array.Empty<uint>();      // leading solvers run per LOD
        public float[] rawDefaults = Array.Empty<float>();            // empty = zeros; a quaternion w is 1

        // Unmanaged copies that live for one cook.
        sealed unsafe class Arena : IDisposable
        {
            readonly List<IntPtr> _blocks = new List<IntPtr>();

            public T* Alloc<T>(int count) where T : unmanaged
            {
                var p = (T*)UnsafeUtility.Malloc(Math.Max(1, count) * (long)sizeof(T), 16, Allocator.Persistent);
                _blocks.Add((IntPtr)p);
                return p;
            }

            public T* Copy<T>(T[] source) where T : unmanaged
            {
                var p = Alloc<T>(source.Length);
                for (int i = 0; i < source.Length; i++) p[i] = source[i];
                return p;
            }

            public byte** Names(string[] names)
            {
                var p = (byte**)Alloc<IntPtr>(names.Length);
                for (int i = 0; i < names.Length; i++) p[i] = Copy(AgesCore.Utf8(names[i] ?? ""));
                return p;
            }

            public void Dispose()
            {
                foreach (var b in _blocks) UnsafeUtility.Free((void*)b, Allocator.Persistent);
                _blocks.Clear();
            }
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        unsafe delegate int WriteFn(void* user, void* data, ulong size);
        static readonly unsafe WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static unsafe int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e) // never let an exception cross into native code
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }

        /// <summary>The cooked blob. Throws AgesException when the description is invalid.</summary>
        public unsafe byte[] Cook()
        {
            var handle = AgesFacerigLibrary.Handle;
            using (var arena = new Arena())
            {
                var jointNames = new string[joints.Length];
                var parents = arena.Alloc<int>(joints.Length);
                var neutral = arena.Alloc<AgesTransform>(joints.Length);
                for (int j = 0; j < joints.Length; j++)
                {
                    var joint = joints[j];
                    jointNames[j] = joint.name;
                    parents[j] = joint.parent;
                    neutral[j] = new AgesTransform
                    {
                        pos = new AgesVec3 { x = joint.position.x, y = joint.position.y, z = joint.position.z },
                        rot = new AgesQuat { x = joint.rotation.x, y = joint.rotation.y, z = joint.rotation.z, w = joint.rotation.w },
                        scale = new AgesVec3 { x = joint.scale.x, y = joint.scale.y, z = joint.scale.z },
                    };
                }
                var groups = arena.Alloc<AgesFacerigJointGroup>(jointGroups.Count);
                for (int g = 0; g < jointGroups.Count; g++)
                {
                    var group = jointGroups[g];
                    if (group.lodRowCounts.Length != lodCount || group.values.Length != group.inputs.Length * group.outputs.Length)
                        throw new ArgumentException($"joint group {g}: array lengths do not match");
                    groups[g] = new AgesFacerigJointGroup
                    {
                        row_count = (uint)group.outputs.Length,
                        col_count = (uint)group.inputs.Length,
                        lod_row_counts = arena.Copy(group.lodRowCounts),
                        input_indices = arena.Copy(group.inputs),
                        output_indices = arena.Copy(group.outputs),
                        values = arena.Copy(group.values),
                    };
                }
                var solvers = arena.Alloc<AgesFacerigPoseSolver>(poseSolvers.Count);
                for (int i = 0; i < poseSolvers.Count; i++)
                {
                    var solver = poseSolvers[i];
                    if (solver.targets.Length != solver.poses.Length * solver.inputs.Length)
                        throw new ArgumentException($"pose solver {i}: targets must have one row of inputs per pose");
                    solvers[i] = new AgesFacerigPoseSolver
                    {
                        input_count = (uint)solver.inputs.Length,
                        pose_count = (uint)solver.poses.Length,
                        inputs = arena.Copy(solver.inputs),
                        poses = arena.Copy(solver.poses),
                        targets = arena.Copy(solver.targets),
                        solver_type = (byte)(solver.interpolative ? AgesFacerigH.AGES_FACERIG_POSE_INTERPOLATIVE
                            : AgesFacerigH.AGES_FACERIG_POSE_ADDITIVE),
                        distance_method = (byte)solver.distance,
                        weight_function = (byte)solver.kernel,
                        normalize_method = (byte)(solver.alwaysNormalize ? AgesFacerigH.AGES_FACERIG_NORMALIZE_ALWAYS
                            : AgesFacerigH.AGES_FACERIG_NORMALIZE_ABOVE_ONE),
                        twist_axis = checked((byte)solver.twistAxis),
                        automatic_radius = (byte)(solver.automaticRadius ? 1 : 0),
                        radius = solver.radius,
                        weight_threshold = solver.weightThreshold,
                    };
                }
                var driverPoses = arena.Alloc<AgesFacerigPose>(poses.Count);
                for (int i = 0; i < poses.Count; i++)
                {
                    var pose = poses[i];
                    if (pose.weights.Length != pose.outputs.Length)
                        throw new ArgumentException($"pose {i}: one weight per output");
                    driverPoses[i] = new AgesFacerigPose
                    {
                        scale = pose.scale,
                        input_count = (uint)pose.inputs.Length,
                        output_count = (uint)pose.outputs.Length,
                        inputs = arena.Copy(pose.inputs),
                        outputs = arena.Copy(pose.outputs),
                        weights = arena.Copy(pose.weights),
                    };
                }
                if (poseSolvers.Count > 0 && lodPoseSolverCounts.Length != lodCount)
                    throw new ArgumentException("lodPoseSolverCounts must have lodCount entries");
                // Native code reads raw_count defaults, so a short array must not reach it.
                bool hasDefaults = rawDefaults != null && rawDefaults.Length > 0;
                if (hasDefaults && rawDefaults.Length != rawNames.Length)
                    throw new ArgumentException("rawDefaults must be empty or have one value per raw control");
                if ((blendBindings.Length > 0 && lodBlendBindingCounts.Length != lodCount) ||
                    (mapRows.Length > 0 && lodMapRowCounts.Length != lodCount))
                    throw new ArgumentException("per-LOD counts must have lodCount entries");
                var desc = new AgesFacerigRigDesc
                {
                    size = (uint)sizeof(AgesFacerigRigDesc),
                    version = AgesFacerigH.AGES_FACERIG_RIG_DESC_VERSION,
                    lod_count = (uint)lodCount,
                    joint_count = (uint)joints.Length,
                    gui_count = (uint)guiNames.Length,
                    raw_count = (uint)rawNames.Length,
                    corrective_count = (uint)correctiveCount,
                    blend_shape_count = (uint)blendShapeNames.Length,
                    anim_map_count = (uint)animMapNames.Length,
                    gui_row_count = (uint)guiRows.Length,
                    corrective_term_count = (uint)correctiveTerms.Length,
                    joint_group_count = (uint)jointGroups.Count,
                    blend_binding_count = (uint)blendBindings.Length,
                    map_row_count = (uint)mapRows.Length,
                    joint_parents = parents,
                    joint_neutral = neutral,
                    gui_names = arena.Names(guiNames),
                    raw_names = arena.Names(rawNames),
                    joint_names = arena.Names(jointNames),
                    blend_shape_names = arena.Names(blendShapeNames),
                    anim_map_names = arena.Names(animMapNames),
                    gui_rows = arena.Copy(guiRows),
                    corrective_terms = arena.Copy(correctiveTerms),
                    joint_groups = groups,
                    blend_bindings = arena.Copy(blendBindings),
                    lod_blend_binding_counts = arena.Copy(lodBlendBindingCounts),
                    map_rows = arena.Copy(mapRows),
                    lod_map_row_counts = arena.Copy(lodMapRowCounts),
                    pose_control_count = (uint)poseControlCount,
                    pose_solver_count = (uint)poseSolvers.Count,
                    driver_pose_count = (uint)poses.Count,
                    pose_solvers = solvers,
                    poses = driverPoses,
                    lod_pose_solver_counts = arena.Copy(lodPoseSolverCounts),
                    raw_defaults = hasDefaults ? arena.Copy(rawDefaults) : null,
                };
                var stream = new MemoryStream();
                var pin = GCHandle.Alloc(stream);
                try
                {
                    var writer = new AgesWriter
                    {
                        user = (void*)GCHandle.ToIntPtr(pin),
                        write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                    };
                    int r = handle.Api.rig_cook(handle.Context, &desc, &writer);
                    AgesHost.DrainLog();
                    AgesCore.Check(r, "face rig rig_cook");
                    return stream.ToArray();
                }
                finally { pin.Free(); }
            }
        }
    }
}
