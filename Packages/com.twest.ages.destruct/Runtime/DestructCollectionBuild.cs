// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Physics;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Destruct
{
    /// <summary>
    /// Builds collections: replays a recipe through the fracture library, cooks the
    /// result and its hulls. Works in the editor, in a build step and in a player
    /// (source meshes must then be readable). Same mesh, recipe and settings give
    /// the same cooked bytes.
    /// </summary>
    public static unsafe partial class DestructCollectionBuild
    {
        /// <summary>What building a collection made.</summary>
        public sealed class Result
        {
            public byte[] cooked;
            public Mesh renderMesh;
            public DestructCollectionAsset.Hull[] hulls;
            /// <summary>Convex parts of concave leaves (node, part, blob).</summary>
            public DestructCollectionAsset.PartHull[] partHulls;
            public int nodeCount;
            public int[] submeshMaterials;
            public int interiorMaterialId;
            /// <summary>AGES_DESTRUCT_WARN_* of all fracture steps.</summary>
            public uint warnings;
        }

        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static readonly HashSet<Mesh> Made = new HashSet<Mesh>();
        static ref AgesDestructApi Api => ref DestructSystem.Api;
        static void* Ctx => DestructSystem.Context;

        /// <summary>A new collection from a mesh and a recipe, ready to use (not saved as an asset).</summary>
        public static DestructCollectionAsset Create(Mesh mesh, FractureRecipe recipe, Material material, Material interior = null,
                                                     DestructCookSettings settings = null)
        {
            var asset = ScriptableObject.CreateInstance<DestructCollectionAsset>();
            asset.name = (mesh != null ? mesh.name : "Collection") + " (built)";
            asset.sourceMesh = mesh;
            asset.recipe = recipe ?? new FractureRecipe();
            asset.material = material;
            asset.interiorMaterial = interior;
            if (settings != null) asset.settings = settings;
            Apply(asset, Run(asset));
            return asset;
        }

        /// <summary>Builds `asset` again and stores the result in it (runtime: no undo, not saved).</summary>
        public static void Rebuild(DestructCollectionAsset asset) => Apply(asset, Run(asset));

        public static void Apply(DestructCollectionAsset asset, Result r)
        {
            // Only meshes made here are freed: an imported one belongs to its asset file.
            var old = asset.renderMesh;
            if (old != null && old != r.renderMesh && Made.Remove(old))
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(old);
                else UnityEngine.Object.DestroyImmediate(old);
            }
            Made.Add(r.renderMesh);
            asset.cooked = r.cooked;
            asset.hulls = r.hulls;
            asset.partHulls = r.partHulls ?? Array.Empty<DestructCollectionAsset.PartHull>();
            asset.nodeCount = r.nodeCount;
            asset.renderMesh = r.renderMesh;
            asset.submeshMaterials = r.submeshMaterials;
            asset.interiorMaterialId = r.interiorMaterialId;
            asset.Invalidate();
        }

        /// <summary>Replays the recipe; `progress` (0..1, step name) is optional.</summary>
        public static Result Run(DestructCollectionAsset asset, Action<float, string> progress = null)
        {
            if (asset.sourceMesh == null) throw new InvalidOperationException("Assign a source mesh first.");
            DestructSystem.Open();
            PhysSystem.Open();
            var builder = CreateBuilder(asset, out int interiorId);
            try
            {
                uint warnings = 0;
                for (int i = 0; i < asset.recipe.steps.Count; i++)
                {
                    progress?.Invoke(i / (float)asset.recipe.steps.Count, asset.recipe.steps[i].kind.ToString());
                    warnings |= ApplyStep(builder, asset.recipe.steps[i], interiorId);
                }
                var render = ReadRender(builder);
                var cooked = Cook(builder, asset.settings);
                var renderMesh = MakeMesh(render, out var submeshMaterials);
                renderMesh.name = asset.name + " Pieces";
                ulong id = DestructSystem.Fnv64(cooked);
                DestructSystem.EnsureAsset(id, cooked);
                var hulls = Hulls(id, out int nodeCount, out var partHulls);
                return new Result
                {
                    cooked = cooked,
                    renderMesh = renderMesh,
                    hulls = hulls,
                    partHulls = partHulls,
                    nodeCount = nodeCount,
                    submeshMaterials = submeshMaterials,
                    interiorMaterialId = interiorId,
                    warnings = warnings,
                };
            }
            finally
            {
                AgesCore.Check(Api.builder_destroy(Ctx, builder), "builder_destroy");
            }
        }

        /// <summary>The source and its parts merged as the library takes them (read on the main thread).</summary>
        internal sealed class SourceData
        {
            public Vector3[] position, normal;
            public Vector2[] uv;
            public int[] index;
            public ushort[] material;
            public int interiorId;
            public string name;
        }

        static AgesDestructBuilder CreateBuilder(DestructCollectionAsset asset, out int interiorId)
        {
            var d = Gather(asset);
            interiorId = d.interiorId;
            return CreateBuilder(d);
        }

        // The source and its parts as one mesh. Material ids: the source's submeshes,
        // then each part's in order; cut faces get the next id.
        static SourceData Gather(DestructCollectionAsset asset)
        {
            var positions = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var indices = new List<int>();
            var materials = new List<ushort>();
            int nextMaterial = 0;
            void Append(Mesh mesh, Matrix4x4 m)
            {
                if (!mesh.isReadable)
                    throw new InvalidOperationException($"{mesh.name} is not readable: turn on Read/Write in its import settings.");
                int baseVertex = positions.Count;
                var p = mesh.vertices;
                var n = mesh.normals;
                var uv = mesh.uv;
                var normalMatrix = m.inverse.transpose;
                for (int i = 0; i < p.Length; i++)
                {
                    positions.Add(m.MultiplyPoint3x4(p[i]));
                    normals.Add(n.Length == p.Length ? normalMatrix.MultiplyVector(n[i]).normalized : Vector3.up);
                    uvs.Add(uv.Length == p.Length ? uv[i] : Vector2.zero);
                }
                bool mirrored = m.determinant < 0;
                for (int s = 0; s < mesh.subMeshCount; s++)
                {
                    if (mesh.GetTopology(s) == MeshTopology.Triangles)
                    {
                        var t = mesh.GetTriangles(s);
                        for (int i = 0; i + 2 < t.Length; i += 3)
                        {
                            indices.Add(baseVertex + t[i]);
                            indices.Add(baseVertex + (mirrored ? t[i + 2] : t[i + 1]));
                            indices.Add(baseVertex + (mirrored ? t[i + 1] : t[i + 2]));
                            materials.Add((ushort)nextMaterial);
                        }
                    }
                    nextMaterial++;
                }
            }
            Append(asset.sourceMesh, Matrix4x4.identity);
            if (asset.parts != null)
                foreach (var part in asset.parts)
                    if (part != null && part.mesh != null) Append(part.mesh, part.Matrix);
            return new SourceData
            {
                position = positions.ToArray(), normal = normals.ToArray(), uv = uvs.ToArray(),
                index = indices.ToArray(), material = materials.ToArray(), interiorId = nextMaterial, name = asset.sourceMesh.name,
            };
        }

        // MAIN: copies the arrays into a new builder.
        static AgesDestructBuilder CreateBuilder(SourceData d)
        {
            fixed (Vector3* p = d.position)
            fixed (Vector3* n = d.normal)
            fixed (Vector2* uv = d.uv)
            fixed (int* ix = d.index)
            fixed (ushort* m = d.material)
            {
                var desc = new AgesDestructMeshDesc
                {
                    size = (uint)sizeof(AgesDestructMeshDesc),
                    version = AgesDestructH.AGES_DESTRUCT_MESH_DESC_VERSION,
                    positions = View(p, d.position.Length, sizeof(Vector3)),
                    indices = View(ix, d.index.Length, sizeof(int)),
                    normals = View(n, d.normal.Length, sizeof(Vector3)),
                    uvs = View(uv, d.uv.Length, sizeof(Vector2)),
                    materials = View(m, d.material.Length, sizeof(ushort)),
                };
                AgesDestructBuilder builder;
                int r = Api.builder_create(Ctx, &desc, &builder);
                if (r == AgesDestructH.AGES_DESTRUCT_ERR_NOT_CLOSED)
                    throw new InvalidOperationException($"{d.name} (or a part) is not closed: it has open edges.");
                AgesCore.Check(r, "builder_create");
                return builder;
            }
        }

        static AgesCview View(void* data, int count, int stride) =>
            new AgesCview { data = data, count = (ulong)count, stride = (uint)stride };

        static uint ApplyStep(AgesDestructBuilder builder, FractureStep step, int interiorId)
        {
            var targets = Array.ConvertAll(step.targets ?? Array.Empty<int>(), t => (uint)t);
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
                            interior_material = interiorId,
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
                        return report.warnings;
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
                        return 0;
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
                        return 0;
                    }
                }
            }
        }

        /// <summary>A builder's render mesh as plain arrays (READ: safe on a worker beside OBJECT calls on other builders).</summary>
        internal sealed class RenderData
        {
            public Vector3[] positions, normals;
            public Vector2[] uvs;
            public uint[] nodes;
            public int[] indices;
            public AgesDestructSubmesh[] submeshes;
        }

        static RenderData ReadRender(AgesDestructBuilder builder)
        {
            var query = new AgesDestructRenderMesh
            {
                size = (uint)sizeof(AgesDestructRenderMesh),
                version = AgesDestructH.AGES_DESTRUCT_RENDER_MESH_VERSION,
            };
            AgesCore.Check(Api.builder_render_mesh(Ctx, builder, &query), "builder_render_mesh");
            var d = new RenderData
            {
                positions = new Vector3[query.vertex_count],
                normals = new Vector3[query.vertex_count],
                uvs = new Vector2[query.vertex_count],
                nodes = new uint[query.vertex_count],
                indices = new int[query.index_count],
                submeshes = new AgesDestructSubmesh[query.submesh_count],
            };
            fixed (Vector3* p = d.positions)
            fixed (Vector3* n = d.normals)
            fixed (Vector2* uv = d.uvs)
            fixed (uint* node = d.nodes)
            fixed (int* ix = d.indices)
            fixed (AgesDestructSubmesh* s = d.submeshes)
            {
                query.positions = new AgesView { data = p, count = (ulong)d.positions.Length, stride = (uint)sizeof(Vector3) };
                query.normals = new AgesView { data = n, count = (ulong)d.normals.Length, stride = (uint)sizeof(Vector3) };
                query.uvs = new AgesView { data = uv, count = (ulong)d.uvs.Length, stride = (uint)sizeof(Vector2) };
                query.vertex_nodes = new AgesView { data = node, count = (ulong)d.nodes.Length, stride = sizeof(uint) };
                query.indices = new AgesView { data = ix, count = (ulong)d.indices.Length, stride = sizeof(int) };
                query.submeshes = new AgesView { data = s, count = (ulong)d.submeshes.Length, stride = (uint)sizeof(AgesDestructSubmesh) };
                AgesCore.Check(Api.builder_render_mesh(Ctx, builder, &query), "builder_render_mesh");
            }
            return d;
        }

        /// <summary>The Unity mesh for render data (main thread).</summary>
        static Mesh MakeMesh(RenderData d, out int[] submeshMaterials)
        {
            var mesh = new Mesh { name = "Pieces", indexFormat = IndexFormat.UInt32 };
            mesh.vertices = d.positions;
            mesh.normals = d.normals;
            mesh.uv = d.uvs;
            mesh.SetUVs(3, Array.ConvertAll(d.nodes, v => new Vector2(v, 0)));
            // Each material id is one submesh, in ascending id order.
            mesh.subMeshCount = d.submeshes.Length;
            submeshMaterials = new int[d.submeshes.Length];
            for (int i = 0; i < d.submeshes.Length; i++)
            {
                var part = new int[d.submeshes[i].index_count];
                Array.Copy(d.indices, (int)d.submeshes[i].first_index, part, 0, part.Length);
                mesh.SetTriangles(part, i);
                submeshMaterials[i] = d.submeshes[i].material;
            }
            mesh.RecalculateBounds();
            return mesh;
        }

        static byte[] Cook(AgesDestructBuilder builder, DestructCookSettings settings)
        {
            AgesDestructCookDesc desc;
            AgesCore.Check(Api.default_cook(Ctx, &desc), "default_cook");
            settings ??= new DestructCookSettings();
            var v = settings.Resolved();
            if (v.density > 0) desc.density = v.density;
            if (v.thresholds != null && v.thresholds.Length > 0)
            {
                int n = Mathf.Min(v.thresholds.Length, (int)AgesDestructH.AGES_DESTRUCT_THRESHOLD_LEVELS);
                desc.threshold_count = (uint)n;
                for (int i = 0; i < n; i++) desc.thresholds[i] = Mathf.Max(0, v.thresholds[i]);
            }
            if (v.breakFactor >= 0) desc.break_factor = v.breakFactor;
            desc.crack_ratio = Mathf.Clamp(v.crackRatio, 0, 0.99f);
            if (v.hitPoints) desc.flags |= AgesDestructH.AGES_DESTRUCT_COOK_ACCUMULATE;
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

        /// <summary>Hulls of a registered collection, cooked for the physics engine (READ calls and PhysCooker: safe on workers).</summary>
        static DestructCollectionAsset.Hull[] Hulls(ulong id, out int nodeCount, out DestructCollectionAsset.PartHull[] partHulls)
        {
            AgesDestructAssetInfo info;
            AgesCore.Check(Api.asset_info(Ctx, id, &info), "asset_info");
            var nodes = new AgesDestructNode[info.node_count];
            uint found;
            fixed (AgesDestructNode* n = nodes) AgesCore.Check(Api.asset_nodes(Ctx, id, n, (uint)nodes.Length, &found), "asset_nodes");
            var hulls = new DestructCollectionAsset.Hull[info.node_count];
            var parts = new List<DestructCollectionAsset.PartHull>();
            var points = new Vector3[AgesDestructH.AGES_DESTRUCT_MAX_HULL_POINTS];
            byte[] Cook(uint node, uint part, bool whole)
            {
                uint count;
                fixed (Vector3* p = points)
                    AgesCore.Check(whole ? Api.asset_hull(Ctx, id, node, (AgesVec3*)p, (uint)points.Length, &count)
                                         : Api.asset_hull_part(Ctx, id, node, part, (AgesVec3*)p, (uint)points.Length, &count),
                                   "asset_hull");
                var own = new Vector3[count];
                Array.Copy(points, own, (int)count);
                return PhysCooker.CookConvexPoints(own);
            }
            for (uint node = 0; node < info.node_count; node++)
            {
                // A concave leaf's whole hull stands for it when its parts do not fit in a body.
                hulls[node] = new DestructCollectionAsset.Hull { blob = Cook(node, 0, true) };
                for (uint part = 0; nodes[node].hull_part_count >= 2 && part < nodes[node].hull_part_count; part++)
                    parts.Add(new DestructCollectionAsset.PartHull { node = (int)node, part = (int)part, blob = Cook(node, part, false) });
            }
            nodeCount = (int)info.node_count;
            partHulls = parts.ToArray();
            return hulls;
        }
    }
}
