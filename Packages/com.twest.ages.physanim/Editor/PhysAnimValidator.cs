// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using Ages.Anim;
using Ages.Physics;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.PhysAnim.EditorTools
{
    /// <summary>
    /// Batch entry: -executeMethod Ages.PhysAnim.EditorTools.PhysAnimValidator.Run.
    /// Checks struct layouts, then cooks, registers and spawns a generated chain.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class PhysAnimValidator
    {
        static readonly StringBuilder s_Report = new StringBuilder();
        static int s_Failures;

        static void Check(bool ok, string what)
        {
            s_Report.AppendLine((ok ? "PASS " : "FAIL ") + what);
            if (!ok) s_Failures++;
        }

        [MenuItem("Window/AGES/Physics Animation/Validate", false, 3200)]
        public static void Run()
        {
            bool ok = Validate();
            if (Application.isBatchMode) EditorApplication.Exit(ok ? 0 : 1);
        }

        /// <summary>The checks without leaving the editor; writes Logs/ages-physanim-validator.txt.</summary>
        public static bool Validate()
        {
            s_Report.Clear();
            s_Failures = 0;
            try
            {
                Layouts();
                Chain();
            }
            catch (Exception e)
            {
                Check(false, e.ToString());
            }
            s_Report.AppendLine(s_Failures == 0 ? "AGES-PASS physanim validator" : $"AGES-FAIL physanim validator ({s_Failures})");
            Directory.CreateDirectory("Logs");
            File.WriteAllText("Logs/ages-physanim-validator.txt", s_Report.ToString());
            Debug.Log(s_Report.ToString());
            return s_Failures == 0;
        }

        static void Layouts()
        {
            foreach (var (cname, type, size) in AgesPhysanimH.Structs)
                if (size > 0) Check(UnsafeUtility.SizeOf(type) == size, $"layout {cname}");
        }

        static void Chain()
        {
            var skeleton = ScriptableObject.CreateInstance<AgesSkeleton>();
            var asset = ScriptableObject.CreateInstance<AgesRagdollAsset>();
            var root = new GameObject("physanim validator");
            var ground = new GameObject("physanim validator world").AddComponent<AgesPhysicsWorld>();
            try
            {
                const int Bones = 5;
                var names = new string[Bones];
                var paths = new string[Bones];
                var parents = new int[Bones];
                var rest = new AgesRestPose[Bones];
                var parent = root.transform;
                string path = "";
                for (int i = 0; i < Bones; i++)
                {
                    names[i] = i == 0 ? "root" : "link" + i;
                    parents[i] = i - 1;
                    rest[i] = new AgesRestPose
                    {
                        position = i == 0 ? Vector3.zero : new Vector3(0, i == 1 ? 2f : -0.3f, 0),
                        rotation = Quaternion.identity,
                        scale = Vector3.one,
                    };
                    if (i == 0) continue;
                    path = i == 1 ? names[i] : path + "/" + names[i];
                    paths[i] = path;
                    var bone = new GameObject(names[i]).transform;
                    bone.SetParent(parent, false);
                    bone.localPosition = rest[i].position;
                    parent = bone;
                }
                paths[0] = "";
                skeleton.boneNames = names;
                skeleton.bonePaths = paths;
                skeleton.parents = parents;
                skeleton.restPose = rest;

                asset.name = "validator";
                asset.skeleton = skeleton;
                for (int i = 1; i < Bones; i++)
                {
                    var body = new RagdollBody { bone = names[i], kinematic = i == 1 };
                    body.shapes.Add(new RagdollShape { kind = RagdollShapeKind.Sphere, radius = 0.06f });
                    asset.bodies.Add(body);
                    if (i < 2) continue;
                    asset.joints.Add(new RagdollJoint { bone = names[i], parentBone = names[i - 1] });
                    asset.controls.Add(new RagdollControl { name = names[i], bone = names[i], parentBone = names[i - 1] });
                }
                RagdollIssues.Cook(asset);
                Check(asset.IsCooked, "cook: " + asset.CookError);
                if (!asset.IsCooked) return;
                PhysAnimSystem.Ensure(asset);
                var info = new AgesPhysanimRagdollInfo
                {
                    size = (uint)sizeof(AgesPhysanimRagdollInfo),
                    version = AgesPhysanimH.AGES_PHYSANIM_RAGDOLL_INFO_VERSION,
                };
                Check(PhysAnimSystem.Api.ragdoll_info(PhysAnimSystem.Context, asset.Id, &info) == 0 && info.body_count == 4,
                      "ragdoll_info");
                Spawn(asset, Bones, info);
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(ground.gameObject);
                UnityEngine.Object.DestroyImmediate(root);
                UnityEngine.Object.DestroyImmediate(asset);
                UnityEngine.Object.DestroyImmediate(skeleton);
            }
        }

        // One instance through the main-thread spawn calls: sizes and body poses.
        static void Spawn(AgesRagdollAsset asset, int boneCount, AgesPhysanimRagdollInfo info)
        {
            var desc = new AgesPhysanimInstanceDesc
            {
                size = (uint)sizeof(AgesPhysanimInstanceDesc),
                version = AgesPhysanimH.AGES_PHYSANIM_INSTANCE_DESC_VERSION,
                ragdoll = asset.Id,
                sim_space = (int)RagdollSimSpace.World,
                scale = 1f,
            };
            AgesPhysanimInstance instance;
            int created = PhysAnimSystem.Api.instance_create(PhysAnimSystem.Context, &desc, &instance);
            Check(created == 0, "instance_create");
            if (created != 0) return;
            try
            {
                var layout = new AgesPhysanimLayout
                {
                    size = (uint)sizeof(AgesPhysanimLayout),
                    version = AgesPhysanimH.AGES_PHYSANIM_LAYOUT_VERSION,
                };
                bool ok = PhysAnimSystem.Api.instance_layout(PhysAnimSystem.Context, instance, &layout) == 0;
                // 4 bodies, a limit joint and a control for each of the 3 below the first.
                Check(ok && layout.bone_count == boneCount && layout.body_count == info.body_count
                      && layout.limit_joint_count == 3 && layout.control_count == 3 && layout.joint_total == 6,
                      "instance_layout");
                if (!ok) return;

                var pose = new AgesTransform[boneCount];
                for (int i = 0; i < boneCount; i++)
                    pose[i] = PhysAnimConvert.Native(new Vector3(0, i == 0 ? 0f : 2f - 0.3f * (i - 1), 0), Quaternion.identity);
                var component = PhysAnimConvert.Native(Vector3.zero, Quaternion.identity);
                var bodies = new AgesPhysBodyDesc[layout.body_count];
                var shapes = new AgesPhysShapeDesc[layout.shape_count];
                fixed (AgesTransform* pPose = pose)
                fixed (AgesPhysBodyDesc* pBodies = bodies)
                fixed (AgesPhysShapeDesc* pShapes = shapes)
                    ok = PhysAnimSystem.Api.instance_build_bodies(PhysAnimSystem.Context, instance, &component, pPose,
                        pBodies, layout.body_count, pShapes, layout.shape_count) == 0;
                Check(ok, "instance_build_bodies");
                for (int i = 0; ok && i < bodies.Length; i++)
                    Check(Mathf.Abs(bodies[i].transform.pos.y - (2f - 0.3f * i)) < 1e-4f, $"body {i} starts on its bone");
            }
            finally
            {
                PhysAnimSystem.Api.instance_destroy(PhysAnimSystem.Context, instance);
            }
        }
    }
}
