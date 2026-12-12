// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Retarget.EditorTools
{
    /// <summary>Cooks rigs and retargeters through ages_retarget.</summary>
    [InitializeOnLoad]
    public static unsafe class AgesRigCooker
    {
        static AgesRigCooker()
        {
            AgesCooker.RegisterCooker(typeof(AgesRig), a => CookRig((AgesRig)a));
            AgesCooker.RegisterCooker(typeof(AgesRetargeter), a => CookRetargeter((AgesRetargeter)a));
            AgesCooker.CustomInputHash += InputHash;
        }

        static string InputHash(AgesCookedAsset asset)
        {
            var text = new System.Text.StringBuilder(JsonUtility.ToJson(asset));
            switch (asset)
            {
                case AgesRig rig:
                    text.Append(rig.skeleton ? rig.skeleton.ContentHash : 0);
                    break;
                case AgesRetargeter r:
                    text.Append(r.sourceRig ? r.sourceRig.ContentHash : 0).Append('|').Append(r.targetRig ? r.targetRig.ContentHash : 0);
                    break;
                default:
                    return null;
            }
            return AgesCookedAsset.IdFromString(text.ToString()).ToString("x16");
        }

        static void CookRig(AgesRig rig)
        {
            if (rig.skeleton == null || !rig.skeleton.IsCooked)
                throw new InvalidOperationException("set Skeleton to a cooked AGES skeleton");
            var library = AgesRetargetLibrary.Handle;
            AgesAssets.Register(library, rig.skeleton);
            using var arena = new AgesArena();
            var context = new AgesPackContext { targetRig = rig, sourceRig = rig };

            var goals = arena.Alloc<AgesRigGoalDesc>(rig.goals.Count);
            for (int i = 0; i < rig.goals.Count; i++)
            {
                var g = rig.goals[i];
                if (string.IsNullOrEmpty(g.name)) throw new InvalidOperationException($"goal {i} needs a name");
                int bone = context.Bone(g.bone, AgesSide.Target, "goal " + g.name);
                if (bone < 0) throw new InvalidOperationException($"goal {g.name} needs a bone");
                goals[i] = new AgesRigGoalDesc { name = arena.Utf8(g.name), bone = bone };
            }

            var chains = arena.Alloc<AgesRigChainDesc>(rig.chains.Count);
            for (int i = 0; i < rig.chains.Count; i++)
            {
                var c = rig.chains[i];
                if (string.IsNullOrEmpty(c.name)) throw new InvalidOperationException($"chain {i} needs a name");
                string where = "chain " + c.name;
                int start = context.Bone(c.startBone, AgesSide.Target, where);
                int end = context.Bone(c.endBone, AgesSide.Target, where);
                if (start < 0 || end < 0) throw new InvalidOperationException($"{where} needs a start and an end bone");
                if (!string.IsNullOrEmpty(c.goal)) context.Goal(c.goal, where);
                chains[i] = new AgesRigChainDesc { name = arena.Utf8(c.name), start_bone = start, end_bone = end, goal = arena.Utf8(c.goal) };
            }

            var solvers = arena.Alloc<AgesRigSolverDesc>(rig.solvers.Count);
            for (int i = 0; i < rig.solvers.Count; i++)
            {
                var s = rig.solvers[i] ?? throw new InvalidOperationException($"solver {i} is missing its type");
                solvers[i] = new AgesRigSolverDesc { kind = s.Kind, enabled = s.disabled ? 0u : 1u, settings = AgesSettingsPacker.Pack(arena, s, context) };
            }

            var excluded = arena.Alloc<int>(rig.excludedBones.Count);
            for (int i = 0; i < rig.excludedBones.Count; i++)
                excluded[i] = context.Bone(rig.excludedBones[i], AgesSide.Target, "excluded bones");

            var desc = new AgesRigDesc
            {
                size = (uint)sizeof(AgesRigDesc),
                version = AgesRetargetH.AGES_RIG_DESC_VERSION,
                goals = goals,
                goal_count = (uint)rig.goals.Count,
                chains = chains,
                chain_count = (uint)rig.chains.Count,
                solvers = solvers,
                solver_count = (uint)rig.solvers.Count,
                retarget_root = context.Bone(rig.retargetRoot, AgesSide.Target, "retarget root"),
                excluded_bones = excluded,
                excluded_count = (uint)rig.excludedBones.Count,
            };
            ulong skeleton = rig.skeleton.Id;
            AgesRigDesc* d = &desc;
            var blob = AgesCook.Run("rig_cook", w => library.Api.rig_cook(library.Context, skeleton, d, w));
            AgesCooker.Store(rig, blob, library);
        }

        static void CookRetargeter(AgesRetargeter r)
        {
            if (r.sourceRig == null || r.targetRig == null || !r.sourceRig.IsCooked || !r.targetRig.IsCooked)
                throw new InvalidOperationException("set Source Rig and Target Rig to cooked rigs");
            var library = AgesRetargetLibrary.Handle;
            AgesAssets.Register(library, r.sourceRig);
            AgesAssets.Register(library, r.targetRig);
            using var arena = new AgesArena();
            var context = new AgesPackContext { retargeter = r, sourceRig = r.sourceRig, targetRig = r.targetRig };

            var map = arena.Alloc<AgesRetargetChainMap>(r.chainMap.Count);
            int mapped = 0;
            foreach (var m in r.chainMap)
            {
                if (string.IsNullOrEmpty(m.targetChain)) continue;
                map[mapped++] = new AgesRetargetChainMap
                {
                    target_chain = arena.Utf8(context.Chain(m.targetChain, AgesSide.Target, "chain map")),
                    source_chain = arena.Utf8(context.Chain(m.sourceChain, AgesSide.Source, "chain map")),
                };
            }

            var names = r.OpNames();
            var ops = arena.Alloc<AgesRetargetOpDesc>(r.ops.Count);
            for (int i = 0; i < r.ops.Count; i++)
            {
                var op = r.ops[i] ?? throw new InvalidOperationException($"op {i} is missing its type");
                if (op is RunIkOp run && run.rig != null) AgesAssets.Register(library, run.rig);
                int parent = -1;
                if (!string.IsNullOrEmpty(op.parent))
                {
                    parent = Array.IndexOf(names, op.parent, 0, i);
                    if (parent < 0) throw new InvalidOperationException($"{names[i]}: no earlier op named '{op.parent}'");
                }
                bool goalOp = op is IkChainsOp || op is SpeedPlantingOp || op is StrideWarpingOp || op is FloorConstraintOp
                    || op is BlendToSourceOp || op is OffsetGoalsOp || op is ScaleGoalsOp;
                if (goalOp && (parent < 0 || !(r.ops[parent] is RunIkOp)))
                    throw new InvalidOperationException($"{names[i]} changes IK goals: set its Parent to a Run IK op above it");
                if (!goalOp && parent >= 0)
                    throw new InvalidOperationException($"{names[i]} cannot have a Parent");
                ops[i] = new AgesRetargetOpDesc
                {
                    kind = op.Kind,
                    enabled = op.disabled ? 0u : 1u,
                    parent = parent,
                    lod_threshold = (uint)Mathf.Max(0, op.lodThreshold),
                    name = arena.Utf8(names[i]),
                    settings = AgesSettingsPacker.Pack(arena, op, context),
                };
            }

            var sourcePoses = Poses(arena, r.sourcePoses, r.sourceRig, out int sourceCount);
            var targetPoses = Poses(arena, r.targetPoses, r.targetRig, out int targetCount);
            var desc = new AgesRetargeterDesc
            {
                size = (uint)sizeof(AgesRetargeterDesc),
                version = AgesRetargetH.AGES_RETARGETER_DESC_VERSION,
                source_rig = r.sourceRig.Id,
                target_rig = r.targetRig.Id,
                source_poses = sourcePoses,
                source_pose_count = (uint)sourceCount,
                target_poses = targetPoses,
                target_pose_count = (uint)targetCount,
                source_pose_current = (uint)Mathf.Clamp(r.sourcePose, 0, Mathf.Max(0, sourceCount - 1)),
                target_pose_current = (uint)Mathf.Clamp(r.targetPose, 0, Mathf.Max(0, targetCount - 1)),
                chain_map = map,
                chain_map_count = (uint)mapped,
                ops = ops,
                op_count = (uint)r.ops.Count,
            };
            AgesRetargeterDesc* d = &desc;
            var blob = AgesCook.Run("retargeter_cook", w => library.Api.retargeter_cook(library.Context, d, w));
            AgesCooker.Store(r, blob, library);
        }

        /// <summary>Maps each target chain to the source chain of the same name.</summary>
        public static void MapChainsByName(AgesRetargeter r)
        {
            if (r.sourceRig == null || r.targetRig == null) return;
            r.chainMap.Clear();
            foreach (var chain in r.targetRig.chains)
                r.chainMap.Add(new AgesChainMapping
                {
                    targetChain = chain.name,
                    sourceChain = r.sourceRig.FindChain(chain.name) >= 0 ? chain.name : null,
                });
        }

        static AgesRetargetPoseDesc* Poses(AgesArena arena, List<AgesRetargetPose> poses, AgesRig rig, out int count)
        {
            count = poses.Count;
            var result = arena.Alloc<AgesRetargetPoseDesc>(count);
            var skeleton = rig.skeleton;
            for (int i = 0; i < count; i++)
            {
                var pose = poses[i];
                var offsets = arena.Alloc<AgesQuat>(skeleton.BoneCount);
                for (int b = 0; b < skeleton.BoneCount; b++) offsets[b] = AgesPose.Quat(Quaternion.identity);
                foreach (var rotation in pose.rotations)
                {
                    int b = skeleton.FindBone(rotation.bone);
                    if (b < 0) throw new InvalidOperationException($"pose {pose.name}: no bone '{rotation.bone}' in {skeleton.name}");
                    offsets[b] = AgesPose.Quat(rotation.offset.normalized);
                }
                result[i] = new AgesRetargetPoseDesc
                {
                    name = arena.Utf8(string.IsNullOrEmpty(pose.name) ? "Pose " + i : pose.name),
                    bone_rotation_offsets = offsets,
                    root_translation_offset = AgesPose.Vec((Vector3)pose.rootTranslationOffset),
                    bone_count = (uint)skeleton.BoneCount,
                };
            }
            return result;
        }
    }
}
