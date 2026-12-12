// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Physics;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Destruct.Editor
{
    /// <summary>Replays a collection's recipe through the fracture builder and stores the result.</summary>
    public static unsafe class CollectionBuilder
    {
        static ref AgesDestructApi Api => ref DestructSystem.Api;
        static void* Ctx => DestructSystem.Context;

        public static void Build(DestructCollectionAsset asset)
        {
            if (asset.sourceMesh == null) throw new InvalidOperationException("Assign a source mesh first.");
            DestructSystem.Open();
            PhysSystem.Open();
            var builder = CreateBuilder(asset.sourceMesh);
            int progress = Progress.Start("Fracture " + asset.name, null, Progress.Options.Synchronous);
            try
            {
                for (int i = 0; i < asset.recipe.steps.Count; i++)
                {
                    Progress.Report(progress, i / (float)asset.recipe.steps.Count, asset.recipe.steps[i].kind.ToString());
                    Apply(builder, asset.recipe.steps[i]);
                }
                var renderMesh = RenderMesh(builder);
                var cooked = Cook(builder, asset.settings);
                Store(asset, renderMesh, cooked);
            }
            finally
            {
                Progress.Remove(progress);
                AgesCore.Check(Api.builder_destroy(Ctx, builder), "builder_destroy");
            }
        }

        static AgesDestructBuilder CreateBuilder(Mesh mesh)
        {
            var positions = mesh.vertices;
            var normals = mesh.normals;
            var uvs = mesh.uv;
            var indices = new List<int>();
            var materials = new List<ushort>();
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                if (mesh.GetTopology(s) != MeshTopology.Triangles) continue;
                var t = mesh.GetTriangles(s);
                indices.AddRange(t);
                for (int i = 0; i < t.Length / 3; i++) materials.Add((ushort)s);
            }
            var index = indices.ToArray();
            var material = materials.ToArray();
            fixed (Vector3* p = positions)
            fixed (Vector3* n = normals)
            fixed (Vector2* uv = uvs)
            fixed (int* ix = index)
            fixed (ushort* m = material)
            {
                var desc = new AgesDestructMeshDesc
                {
                    size = (uint)sizeof(AgesDestructMeshDesc),
                    version = AgesDestructH.AGES_DESTRUCT_MESH_DESC_VERSION,
                    positions = View(p, positions.Length, sizeof(Vector3)),
                    indices = View(ix, index.Length, sizeof(int)),
                    normals = View(n, normals.Length, sizeof(Vector3)),
                    uvs = View(uv, uvs.Length, sizeof(Vector2)),
                    materials = View(m, material.Length, sizeof(ushort)),
                };
                AgesDestructBuilder builder;
                int r = Api.builder_create(Ctx, &desc, &builder);
                if (r == AgesDestructH.AGES_DESTRUCT_ERR_NOT_CLOSED)
                    throw new InvalidOperationException($"{mesh.name} is not closed: it has open edges.");
                if (r == AgesAbiH.AGES_ERR_UNSUPPORTED)
                    throw new InvalidOperationException($"{mesh.name} is concave. Only convex meshes can be fractured so far.");
                AgesCore.Check(r, "builder_create");
                return builder;
            }
        }

        static AgesCview View(void* data, int count, int stride) =>
            new AgesCview { data = data, count = (ulong)count, stride = (uint)stride };

        static void Apply(AgesDestructBuilder builder, FractureStep step)
        {
            var targets = Array.ConvertAll(step.targets, t => (uint)t);
            fixed (uint* t = targets)
            {
                var view = View(t, targets.Length, sizeof(uint));
                switch (step.kind)
                {
                    case FractureStepKind.Fracture:
                    {
                        var desc = new AgesDestructFractureDesc
                        {
                            size = (uint)sizeof(AgesDestructFractureDesc),
                            version = AgesDestructH.AGES_DESTRUCT_FRACTURE_DESC_VERSION,
                            method = (int)step.method,
                            seed = (ulong)step.seed,
                            targets = view,
                            site_count = (uint)step.pieces,
                            cluster_count = (uint)step.clusters,
                            cluster_radius = step.clusterRadius,
                            interior_material = 1,
                            jitter = step.jitter,
                            center = step.center.ToAges(),
                            radius = step.radius,
                            axis = step.axis.normalized.ToAges(),
                            radial_steps = (uint)Mathf.Max(0, step.radialSteps),
                            angular_steps = (uint)Mathf.Max(0, step.angularSteps),
                            brick_bond = step.stackBond ? AgesDestructH.AGES_DESTRUCT_BOND_STACK : AgesDestructH.AGES_DESTRUCT_BOND_STRETCHER,
                            brick_size = step.brickSize.ToAges(),
                            brick_rotation = Quaternion.identity.ToAges(),
                        };
                        desc.slices[0] = (uint)Mathf.Max(0, step.slices.x);
                        desc.slices[1] = (uint)Mathf.Max(0, step.slices.y);
                        desc.slices[2] = (uint)Mathf.Max(0, step.slices.z);
                        AgesDestructFractureReport report;
                        AgesCore.Check(Api.builder_fracture(Ctx, builder, &desc, &report), "builder_fracture");
                        break;
                    }
                    case FractureStepKind.Cluster:
                    {
                        var desc = new AgesDestructClusterDesc
                        {
                            size = (uint)sizeof(AgesDestructClusterDesc),
                            version = AgesDestructH.AGES_DESTRUCT_CLUSTER_DESC_VERSION,
                            cluster_count = (uint)step.clusters,
                            seed = (ulong)step.seed,
                            targets = view,
                        };
                        AgesCore.Check(Api.builder_cluster(Ctx, builder, &desc), "builder_cluster");
                        break;
                    }
                    default:
                    {
                        var desc = new AgesDestructEditDesc
                        {
                            size = (uint)sizeof(AgesDestructEditDesc),
                            version = AgesDestructH.AGES_DESTRUCT_EDIT_DESC_VERSION,
                            kind = step.kind == FractureStepKind.Delete ? AgesDestructH.AGES_DESTRUCT_EDIT_DELETE
                                                                       : AgesDestructH.AGES_DESTRUCT_EDIT_SET_FLAGS,
                            flags = step.kind == FractureStepKind.Anchor ? AgesDestructH.AGES_DESTRUCT_NODE_ANCHORED : 0u,
                            nodes = view,
                        };
                        AgesCore.Check(Api.builder_edit(Ctx, builder, &desc), "builder_edit");
                        break;
                    }
                }
            }
        }

        static Mesh RenderMesh(AgesDestructBuilder builder)
        {
            var query = new AgesDestructRenderMesh
            {
                size = (uint)sizeof(AgesDestructRenderMesh),
                version = AgesDestructH.AGES_DESTRUCT_RENDER_MESH_VERSION,
            };
            AgesCore.Check(Api.builder_render_mesh(Ctx, builder, &query), "builder_render_mesh");
            var positions = new Vector3[query.vertex_count];
            var normals = new Vector3[query.vertex_count];
            var uvs = new Vector2[query.vertex_count];
            var nodes = new uint[query.vertex_count];
            var indices = new int[query.index_count];
            var submeshes = new AgesDestructSubmesh[query.submesh_count];
            fixed (Vector3* p = positions)
            fixed (Vector3* n = normals)
            fixed (Vector2* uv = uvs)
            fixed (uint* node = nodes)
            fixed (int* ix = indices)
            fixed (AgesDestructSubmesh* s = submeshes)
            {
                query.positions = new AgesView { data = p, count = (ulong)positions.Length, stride = (uint)sizeof(Vector3) };
                query.normals = new AgesView { data = n, count = (ulong)normals.Length, stride = (uint)sizeof(Vector3) };
                query.uvs = new AgesView { data = uv, count = (ulong)uvs.Length, stride = (uint)sizeof(Vector2) };
                query.vertex_nodes = new AgesView { data = node, count = (ulong)nodes.Length, stride = sizeof(uint) };
                query.indices = new AgesView { data = ix, count = (ulong)indices.Length, stride = sizeof(int) };
                query.submeshes = new AgesView { data = s, count = (ulong)submeshes.Length, stride = (uint)sizeof(AgesDestructSubmesh) };
                AgesCore.Check(Api.builder_render_mesh(Ctx, builder, &query), "builder_render_mesh");
            }
            var mesh = new Mesh { name = "Pieces", indexFormat = IndexFormat.UInt32 };
            mesh.vertices = positions;
            mesh.normals = normals;
            mesh.uv = uvs;
            mesh.SetUVs(3, Array.ConvertAll(nodes, v => new Vector2(v, 0)));
            // Material ids become submeshes in order; interior faces use id 1.
            mesh.subMeshCount = submeshes.Length;
            for (int i = 0; i < submeshes.Length; i++)
            {
                var part = new int[submeshes[i].index_count];
                Array.Copy(indices, (int)submeshes[i].first_index, part, 0, part.Length);
                mesh.SetTriangles(part, i);
            }
            mesh.RecalculateBounds();
            return mesh;
        }

        static byte[] Cook(AgesDestructBuilder builder, DestructCookSettings settings)
        {
            AgesDestructCookDesc desc;
            AgesCore.Check(Api.default_cook(Ctx, &desc), "default_cook");
            if (settings.density > 0) desc.density = settings.density;
            if (settings.thresholds != null && settings.thresholds.Length > 0)
            {
                int n = Mathf.Min(settings.thresholds.Length, (int)AgesDestructH.AGES_DESTRUCT_THRESHOLD_LEVELS);
                desc.threshold_count = (uint)n;
                for (int i = 0; i < n; i++) desc.thresholds[i] = Mathf.Max(0, settings.thresholds[i]);
            }
            if (settings.breakFactor >= 0) desc.break_factor = settings.breakFactor;
            desc.removal_flags = (settings.removeOnSleep ? AgesDestructH.AGES_DESTRUCT_REMOVE_ON_SLEEP : 0u) |
                                 (settings.removeOnBreak ? AgesDestructH.AGES_DESTRUCT_REMOVE_ON_BREAK : 0u);
            desc.sleep_time[0] = settings.sleepTime.x;
            desc.sleep_time[1] = settings.sleepTime.y;
            desc.break_time[0] = settings.breakTime.x;
            desc.break_time[1] = settings.breakTime.y;
            desc.removal_duration[0] = settings.removalDuration.x;
            desc.removal_duration[1] = settings.removalDuration.y;
            var d = &desc;
            return DestructSystem.Collect("builder_cook", w => Api.builder_cook(Ctx, builder, d, w));
        }

        static void Store(DestructCollectionAsset asset, Mesh renderMesh, byte[] cooked)
        {
            ulong id = DestructSystem.Fnv64(cooked);
            DestructSystem.EnsureAsset(id, cooked);
            AgesDestructAssetInfo info;
            AgesCore.Check(Api.asset_info(Ctx, id, &info), "asset_info");
            var hulls = new DestructCollectionAsset.Hull[info.node_count];
            var points = new Vector3[AgesDestructH.AGES_DESTRUCT_MAX_HULL_POINTS];
            for (uint node = 0; node < info.node_count; node++)
            {
                uint count;
                fixed (Vector3* p = points)
                    AgesCore.Check(Api.asset_hull(Ctx, id, node, (AgesVec3*)p, (uint)points.Length, &count), "asset_hull");
                var own = new Vector3[count];
                Array.Copy(points, own, (int)count);
                hulls[node] = new DestructCollectionAsset.Hull { blob = PhysCooker.CookConvexPoints(own) };
            }

            Undo.RecordObject(asset, "Fracture");
            if (asset.renderMesh != null) Undo.DestroyObjectImmediate(asset.renderMesh);
            asset.cooked = cooked;
            asset.hulls = hulls;
            asset.nodeCount = (int)info.node_count;
            asset.renderMesh = renderMesh;
            asset.Invalidate();
            if (AssetDatabase.Contains(asset)) AssetDatabase.AddObjectToAsset(renderMesh, asset);
            EditorUtility.SetDirty(asset);
            AssetDatabase.SaveAssetIfDirty(asset);
        }
    }
}
