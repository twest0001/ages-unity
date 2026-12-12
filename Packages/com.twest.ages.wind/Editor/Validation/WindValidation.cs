// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEngine;

namespace Ages.Wind.Editor.Validation
{
    /// <summary>
    /// Batch checks: -executeMethod Ages.Wind.Editor.Validation.WindValidation.Run.
    /// Cooks a generated grass blade and drives the library directly. Rendering,
    /// hot-swap and editor-window checks are not written yet.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class WindValidation
    {
        static int s_Failures;

        static void Check(bool ok, string name, string detail = "")
        {
            if (ok) Debug.Log($"AGES-PASS {name} {detail}");
            else
            {
                s_Failures++;
                Debug.LogError($"AGES-FAIL {name} {detail}");
            }
        }

        public static void Run()
        {
            int failures = RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>Runs every check and returns the number of failures.</summary>
        public static int RunChecks()
        {
            s_Failures = 0;
            try
            {
                Layout();
                if (WindSystem.TryGetBackend(out var b)) Simulation(b);
                else Check(false, "wind.load", WindSystem.Error);
            }
            catch (Exception e)
            {
                Check(false, "wind.exception", e.ToString());
            }
            return s_Failures;
        }

        static void Layout()
        {
            var wrong = new List<string>();
            foreach (var (name, type, size) in AgesWindH.Structs)
                // Size 0: a function table, whose size the generator does not record.
                if (size != 0 && UnsafeUtility.SizeOf(type) != size) wrong.Add(name);
            Check(wrong.Count == 0, "wind.layout", string.Join(", ", wrong));
        }

        static Mesh Blade()
        {
            var vertices = new List<Vector3>();
            var triangles = new List<int>();
            for (int i = 0; i <= 8; i++)
            {
                float y = i / 8f;
                vertices.Add(new Vector3(-0.03f, y, 0));
                vertices.Add(new Vector3(0.03f, y, 0));
                if (i == 0) continue;
                int v = vertices.Count - 4;
                triangles.AddRange(new[] { v, v + 2, v + 1, v + 1, v + 2, v + 3 });
            }
            var mesh = new Mesh { name = "blade" };
            mesh.SetVertices(vertices);
            mesh.SetTriangles(triangles, 0);
            mesh.RecalculateBounds();
            return mesh;
        }

        static void Simulation(in WindBackend b)
        {
            var species = ScriptableObject.CreateInstance<WindSpecies>();
            species.grassMesh = Blade();
            species.assetId = 0x57494E4456414C31UL;
            var blob = WindSpeciesCooker.Bake(species, WindRig.FromGrass(species.grassMesh, species.grassBones));
            Check(blob.Length > 0, "wind.bake", $"{blob.Length} bytes");
            fixed (byte* p = blob) AgesCore.Check(b.api.asset_register(b.ctx, species.assetId, p, (ulong)blob.Length), "asset_register");

            var worldDesc = new AgesWindWorldDesc { size = (uint)sizeof(AgesWindWorldDesc), version = AgesWindH.AGES_WIND_STRUCT_VERSION };
            AgesWindWorld world;
            AgesCore.Check(b.api.world_create(b.ctx, &worldDesc, &world), "world_create");
            try
            {
                var speciesDesc = new AgesWindSpeciesDesc
                {
                    size = (uint)sizeof(AgesWindSpeciesDesc),
                    version = AgesWindH.AGES_WIND_STRUCT_VERSION,
                    asset_id = species.assetId,
                };
                AgesWindSpecies handle;
                AgesCore.Check(b.api.species_create(b.ctx, world, &speciesDesc, &handle), "species_create");
                var transform = WindMath.ToNative(Vector3.zero, Quaternion.identity, Vector3.one);
                AgesWindInstance instance;
                AgesCore.Check(b.api.instances_create(b.ctx, world, handle, &transform, 1, &instance), "instances_create");

                var wind = new AgesWindParams { size = (uint)sizeof(AgesWindParams), version = AgesWindH.AGES_WIND_STRUCT_VERSION };
                AgesCore.Check(b.api.default_wind(b.ctx, &wind), "default_wind");
                wind.speed_mps = 0f;
                AgesCore.Check(b.api.set_wind(b.ctx, world, &wind), "set_wind");
                // The speed slews towards its target.
                float still = Run(b, world, 240, out _);
                Check(still < 0.5f, "wind.calm", $"largest bone angle {still:F3} deg");

                wind.speed_mps = 15f;
                AgesCore.Check(b.api.set_wind(b.ctx, world, &wind), "set_wind");
                float windy = Run(b, world, 240, out _);
                Check(windy > 1f, "wind.bends", $"largest bone angle {windy:F2} deg");

                var force = new AgesWindForceDesc { size = (uint)sizeof(AgesWindForceDesc), version = AgesWindH.AGES_WIND_STRUCT_VERSION };
                AgesCore.Check(b.api.default_force(b.ctx, AgesWindH.AGES_WIND_FORCE_RADIAL, &force), "default_force");
                force.origin = new AgesVec3 { x = 1f, y = 0.5f };
                AgesWindForce forceHandle;
                AgesCore.Check(b.api.force_create(b.ctx, world, &force, &forceHandle), "force_create");
                Run(b, world, 2, out var info);
                Check(info.promoted_count == 1, "wind.promotion", $"{info.promoted_count} own tracks");
            }
            finally
            {
                b.api.world_destroy(b.ctx, world);
                b.api.asset_unregister(b.ctx, species.assetId);
                UnityEngine.Object.DestroyImmediate(species.grassMesh);
                UnityEngine.Object.DestroyImmediate(species);
            }
        }

        // Steps the world; returns the largest bone rotation of the last frame in degrees.
        static float Run(in WindBackend b, AgesWindWorld world, int frames, out AgesWindUpdateInfo info)
        {
            float largest = 0f;
            info = default;
            for (int frame = 0; frame < frames; frame++)
            {
                var current = new AgesWindUpdateInfo { size = (uint)sizeof(AgesWindUpdateInfo), version = AgesWindH.AGES_WIND_STRUCT_VERSION };
                AgesCore.Check(b.api.update_begin(b.ctx, world, 1f / 60f, &current), "update_begin");
                var bones = new NativeArray<AgesWindBoneXform>((int)current.bone_count, Allocator.TempJob);
                var view = AgesCore.View(bones);
                AgesCore.Check(b.api.simulate(b.ctx, world, 0, current.cardinal_count, &view), "simulate shared");
                AgesCore.Check(b.api.simulate(b.ctx, world, current.cardinal_count, current.track_count - current.cardinal_count, &view), "simulate own");
                AgesCore.Check(b.api.update_end(b.ctx, world), "update_end");
                if (frame == frames - 1)
                    for (int i = 0; i < bones.Length; i++)
                        largest = Mathf.Max(largest, 2f * Mathf.Acos(Mathf.Clamp01(Mathf.Abs(bones[i].rot.w))) * Mathf.Rad2Deg);
                bones.Dispose();
                info = current;
            }
            return largest;
        }
    }
}
