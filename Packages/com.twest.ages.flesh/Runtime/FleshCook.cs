// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Flesh
{
    /// <summary>Managed front end of the native cooks. Main thread; allocates.</summary>
    public static unsafe class FleshCook
    {
        public static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };

        /// <summary>Pins arrays for the length of one native call.</summary>
        sealed class Pins : IDisposable
        {
            readonly List<GCHandle> _handles = new List<GCHandle>();

            public void* Pin(Array array)
            {
                if (array == null || array.Length == 0) return null;
                var h = GCHandle.Alloc(array, GCHandleType.Pinned);
                _handles.Add(h);
                return (void*)h.AddrOfPinnedObject();
            }

            public AgesCview View<T>(T[] array, int perElement = 1) where T : unmanaged
            {
                if (array == null || array.Length == 0) return default;
                return new AgesCview
                {
                    data = Pin(array),
                    count = (ulong)(array.Length / perElement),
                    stride = (uint)(sizeof(T) * perElement),
                };
            }

            public void Dispose()
            {
                foreach (var h in _handles) h.Free();
                _handles.Clear();
            }
        }

        static AgesTransform Transform(Matrix4x4 m)
        {
            var q = m.rotation;
            var s = m.lossyScale;
            return new AgesTransform
            {
                rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                pos = Vec(m.GetColumn(3)),
                scale = Vec(s),
            };
        }

        public static byte[] CookAsset(FleshAsset a)
        {
            if (a.positions.Length == 0 || a.tets.Length < 4 || a.tets.Length % 4 != 0)
                throw new InvalidOperationException("the asset has no tet mesh");
            if (a.kinematic.Length != 0 && a.kinematic.Length != a.positions.Length)
                throw new InvalidOperationException("kinematic needs one value per vertex");
            if (a.weights.Length != 0 && a.weights.Length != a.positions.Length)
                throw new InvalidOperationException("weights needs one entry per vertex");
            if (a.stiffnessMap.Length != 0 && a.stiffnessMap.Length != a.TetCount)
                throw new InvalidOperationException("stiffnessMap needs one value per tetrahedron");
            if (a.boneNames.Length != a.bindPoses.Length)
                throw new InvalidOperationException("boneNames and bindPoses differ in length");

            var tets = new uint[a.tets.Length];
            for (int i = 0; i < tets.Length; i++) tets[i] = (uint)a.tets[i]; // negative wraps and is refused

            var influences = new AgesFleshInfluence[a.weights.Length];
            for (int i = 0; i < influences.Length; i++)
            {
                var w = a.weights[i];
                var f = new AgesFleshInfluence();
                f.bones[0] = (ushort)w.boneIndex0; f.weights[0] = w.weight0;
                f.bones[1] = (ushort)w.boneIndex1; f.weights[1] = w.weight1;
                f.bones[2] = (ushort)w.boneIndex2; f.weights[2] = w.weight2;
                f.bones[3] = (ushort)w.boneIndex3; f.weights[3] = w.weight3;
                influences[i] = f;
            }

            var names = new uint[a.boneNames.Length];
            var bind = new AgesTransform[a.bindPoses.Length];
            for (int i = 0; i < names.Length; i++)
            {
                names[i] = AgesCore.NameId(a.boneNames[i]);
                bind[i] = Transform(a.bindPoses[i]);
            }

            var attachments = new AgesFleshAttachment[a.attachments.Count];
            for (int i = 0; i < attachments.Length; i++)
            {
                var x = a.attachments[i];
                attachments[i] = new AgesFleshAttachment
                {
                    vertex = (uint)x.vertex, bone = (uint)x.bone, stiffness = x.stiffness, damping = x.damping,
                };
            }

            uint[] tetMuscles = null;
            if (a.muscles.Count > 0)
            {
                tetMuscles = new uint[a.TetCount];
                for (int i = 0; i < tetMuscles.Length; i++) tetMuscles[i] = AgesFleshH.AGES_FLESH_INDEX_NONE;
                for (int m = 0; m < a.muscles.Count; m++)
                    foreach (int t in a.muscles[m].tets)
                        if (t >= 0 && t < tetMuscles.Length)
                            tetMuscles[t] = (uint)m;
            }

            using (var pins = new Pins())
            {
                var muscles = new AgesFleshMuscleDesc[a.muscles.Count];
                for (int i = 0; i < muscles.Length; i++)
                {
                    var m = a.muscles[i];
                    muscles[i] = new AgesFleshMuscleDesc
                    {
                        name_id = AgesCore.NameId(m.name),
                        fiber_length_ratio_at_max = m.fiberLengthRatioAtMax,
                        length_ratio_threshold = m.lengthRatioThreshold,
                        contraction_volume_scale = m.contractionVolumeScale,
                        inflation_volume_scale = m.inflationVolumeScale,
                        origin_vertices = pins.View(ToUInt(m.originVertices)),
                        insertion_vertices = pins.View(ToUInt(m.insertionVertices)),
                    };
                }

                var desc = new AgesFleshAssetCookDesc
                {
                    size = (uint)sizeof(AgesFleshAssetCookDesc),
                    version = AgesFleshH.AGES_FLESH_DESC_VERSION,
                    positions = pins.View(a.positions),
                    tets = pins.View(tets, 4),
                    kinematic = pins.View(a.kinematic),
                    influences = pins.View(influences),
                    stiffness_map = pins.View(a.stiffnessMap),
                    bone_name_ids = pins.View(names),
                    bind_pose = pins.View(bind),
                    tet_muscles = pins.View(tetMuscles),
                    attachments = pins.View(attachments),
                    muscles = (AgesFleshMuscleDesc*)pins.Pin(muscles),
                    muscle_count = (uint)muscles.Length,
                    material = new AgesFleshMaterial
                    {
                        youngs_modulus_pa = a.youngsModulus, poisson_ratio = a.poissonRatio, density_kg_m3 = a.density,
                    },
                };

                FleshSystem.Open();
                var system = FleshSystem.Handle;
                system.Complete();
                AgesFleshAssetCookDesc local = desc;
                return FleshSystem.CollectOutput("flesh asset_cook",
                    writer => { var d = local; return system.Api.asset_cook(system.Context, &d, writer); });
            }
        }

        static uint[] ToUInt(int[] a)
        {
            var r = new uint[a.Length];
            for (int i = 0; i < a.Length; i++) r[i] = (uint)a[i];
            return r;
        }

        /// <summary>Embeds a render mesh in a cooked asset.</summary>
        public static byte[] CookBinding(byte[] asset, Mesh mesh)
        {
            var positions = mesh.vertices;
            var normals = mesh.normals;
            var tangents = mesh.tangents;
            if (normals.Length != positions.Length) throw new InvalidOperationException("the render mesh has no normals");
            using (var pins = new Pins())
            {
                var desc = new AgesFleshBindingCookDesc
                {
                    size = (uint)sizeof(AgesFleshBindingCookDesc),
                    version = AgesFleshH.AGES_FLESH_DESC_VERSION,
                    asset_blob = pins.Pin(asset),
                    asset_blob_size = (ulong)asset.Length,
                    positions = pins.View(positions),
                    normals = pins.View(normals),
                    tangents = tangents.Length == positions.Length ? pins.View(tangents) : default,
                };
                FleshSystem.Open();
                var system = FleshSystem.Handle;
                system.Complete();
                AgesFleshBindingCookDesc local = desc;
                return FleshSystem.CollectOutput("flesh binding_cook",
                    writer => { var d = local; return system.Api.binding_cook(system.Context, &d, writer); });
            }
        }

        /// <summary>Fills a tet mesh from a closed triangle surface (lattice mesher).</summary>
        public static void Tetrahedralize(Vector3[] positions, int[] triangles, float cellSize, bool insideOnly,
            out Vector3[] outPositions, out int[] outTets)
        {
            var indices = ToUInt(triangles);
            using (var pins = new Pins())
            {
                var desc = new AgesFleshTetrahedralizeDesc
                {
                    size = (uint)sizeof(AgesFleshTetrahedralizeDesc),
                    version = AgesFleshH.AGES_FLESH_DESC_VERSION,
                    cell_size = cellSize,
                    flags = insideOnly ? AgesFleshH.AGES_FLESH_TETMESH_INSIDE_ONLY : 0u,
                    positions = pins.View(positions),
                    indices = pins.View(indices),
                };
                FleshSystem.Open();
                var system = FleshSystem.Handle;
                system.Complete();
                uint vertexCount = 0, tetCount = 0;
                // First call: empty outputs, counts only.
                AgesView noPositions = default, noTets = default;
                int r = system.Api.tetrahedralize(system.Context, &desc, &noPositions, &vertexCount, &noTets, &tetCount);
                if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "flesh tetrahedralize (count)");
                outPositions = new Vector3[vertexCount];
                var tets = new uint[tetCount * 4];
                var p = new AgesView { data = pins.Pin(outPositions), count = vertexCount, stride = (uint)sizeof(Vector3) };
                var t = new AgesView { data = pins.Pin(tets), count = tetCount, stride = 16 };
                AgesCore.Check(system.Api.tetrahedralize(system.Context, &desc, &p, &vertexCount, &t, &tetCount),
                    "flesh tetrahedralize");
                AgesHost.DrainLog();
                outTets = new int[tets.Length];
                for (int i = 0; i < tets.Length; i++) outTets[i] = (int)tets[i];
            }
        }
    }
}
