// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Linq;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Destruct.Editor
{
    /// <summary>
    /// Batch check: -executeMethod Ages.Destruct.Editor.DestructValidation.Run.
    /// Builds a collection from a cube and breaks it with a strain field, without
    /// physics or Play mode; then concave, compound, scale, replication, budget and
    /// two-way PhysX checks (DestructValidationGaps.cs). Prints AGES-PASS / AGES-FAIL lines.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe partial class DestructValidation
    {
        static int s_Failures;

        [MenuItem("Tools/AGES/Destruction/Run Validation")]
        public static void Run()
        {
            int failures = Checks();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>The checks without quitting; returns the number of failures.</summary>
        public static int Checks()
        {
            s_Failures = 0;
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = cube.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(cube);
            var asset = ScriptableObject.CreateInstance<DestructCollectionAsset>();
            asset.sourceMesh = mesh;
            asset.recipe.steps[0].pieces = 12;
            try
            {
                CollectionBuilder.Build(asset);
                Check(asset.IsBuilt && asset.nodeCount > 2, $"collection built, {asset.nodeCount} nodes");
                Check(asset.renderMesh != null && asset.renderMesh.vertexCount > 0 && asset.renderMesh.subMeshCount == 2,
                      "render mesh with outer and cut faces");
                var first = asset.cooked;
                CollectionBuilder.Build(asset);
                Check(first.SequenceEqual(asset.cooked), "same recipe, same bytes");
                asset.Register();
                Breaks(asset);
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                Check(false, "no exception");
            }
            finally
            {
                if (asset.renderMesh != null) Object.DestroyImmediate(asset.renderMesh);
                Object.DestroyImmediate(asset);
            }
            Gaps();
            return s_Failures;
        }

        static void Check(bool ok, string what)
        {
            if (ok) Debug.Log($"AGES-PASS destruct: {what}");
            else
            {
                s_Failures++;
                Debug.LogError($"AGES-FAIL destruct: {what}");
            }
        }

        static void Breaks(DestructCollectionAsset asset)
        {
            ref var api = ref DestructSystem.Api;
            var ctx = DestructSystem.Context;
            var worldDesc = new AgesDestructWorldDesc
            {
                size = (uint)sizeof(AgesDestructWorldDesc),
                version = AgesDestructH.AGES_DESTRUCT_WORLD_DESC_VERSION,
            };
            AgesDestructWorld world;
            AgesCore.Check(api.world_create(ctx, &worldDesc, &world), "world_create");
            try
            {
                var objectDesc = new AgesDestructObjectDesc
                {
                    size = (uint)sizeof(AgesDestructObjectDesc),
                    version = AgesDestructH.AGES_DESTRUCT_OBJECT_DESC_VERSION,
                    asset_id = asset.AssetId,
                    transform = DestructConvert.Pose(Vector3.zero, Quaternion.identity),
                };
                AgesDestructObject created;
                AgesCore.Check(api.object_create(ctx, world, &objectDesc, &created), "object_create");
                Check(CreatedBodies(world) == 1, "one body while intact");

                var node = new AgesDestructFieldNode
                {
                    type = AgesDestructH.AGES_DESTRUCT_FIELD_UNIFORM_SCALAR,
                    child_a = -1,
                    child_b = -1,
                    magnitude = 1e9f,
                    rotation = Quaternion.identity.ToAges(),
                };
                var command = new AgesDestructFieldCmd
                {
                    size = (uint)sizeof(AgesDestructFieldCmd),
                    version = AgesDestructH.AGES_DESTRUCT_FIELD_CMD_VERSION,
                    target = AgesDestructH.AGES_DESTRUCT_TARGET_STRAIN,
                    nodes = new AgesCview { data = &node, count = 1, stride = (uint)sizeof(AgesDestructFieldNode) },
                };
                AgesCore.Check(api.fields_apply(ctx, world, &command, 1), "fields_apply");
                var step = new AgesDestructStepDesc
                {
                    size = (uint)sizeof(AgesDestructStepDesc),
                    version = AgesDestructH.AGES_DESTRUCT_STEP_DESC_VERSION,
                    dt = 1f / 50f,
                };
                AgesCore.Check(api.step(ctx, world, &step), "step");
                int pieces = CreatedBodies(world);
                Check(pieces == asset.nodeCount - 1, $"every piece breaks off ({pieces} bodies)");
            }
            finally
            {
                AgesCore.Check(api.world_destroy(ctx, world), "world_destroy");
            }
        }

        static int CreatedBodies(AgesDestructWorld world)
        {
            var ops = new AgesDestructOp[64];
            int created = 0;
            uint count, remaining;
            do
            {
                fixed (AgesDestructOp* p = ops)
                    AgesCore.Check(DestructSystem.Api.ops_drain(DestructSystem.Context, world, p, (uint)ops.Length, &count, &remaining),
                                   "ops_drain");
                for (int i = 0; i < count; i++)
                    if (ops[i].kind == AgesDestructH.AGES_DESTRUCT_OP_BODY_CREATE) created++;
            } while (remaining > 0 && count > 0);
            return created;
        }
    }
}
