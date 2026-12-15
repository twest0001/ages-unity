// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.Hair.Components;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;
using HairColliderData = Ages.Hair.AgesHairCollider;
using HairColliderComponent = Ages.Hair.Components.AgesHairCollider;

namespace Ages.Hair
{
    /// <summary>
    /// Runs every AgesHair of the scene once per frame, after animation: registers
    /// assets, skins the roots, simulates the guides in a job and uploads the result.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class AgesHairWorld
    {
        static readonly List<AgesHair> s_Hair = new List<AgesHair>();
        // An asset id is the blob's content hash: the same after a hot swap (instances in
        // the state refer to it) and after a script reload (the library stays loaded).
        static readonly HashSet<ulong> s_Registered = new HashSet<ulong>();
        const int ContentHashOffset = 16; // ages_asset_header.content_hash
        static uint s_Generation;
        static bool s_Hooked;
        static HairDriver s_Driver;

        /// <summary>Counters of the last frame.</summary>
        public static AgesHairStats Stats { get; private set; }

        internal static void Add(AgesHair hair)
        {
            if (!s_Hair.Contains(hair)) s_Hair.Add(hair);
            hair.ResetRequested = true;
            if (s_Driver == null)
            {
                var go = new GameObject("AGES Hair World") { hideFlags = HideFlags.HideAndDontSave };
                s_Driver = go.AddComponent<HairDriver>();
            }
        }

        internal static void Remove(AgesHair hair)
        {
            s_Hair.Remove(hair);
            Release(hair);
        }

        static void Release(AgesHair hair)
        {
            if (hair.Instance.id != 0 && HairSystem.Handle.IsAttached)
            {
                HairSystem.Handle.Complete();
                HairSystem.Handle.Api.instance_destroy(HairSystem.Handle.Context, hair.Instance);
                Unregister(hair.BindingBlob);
                Unregister(hair.GroomBlob);
            }
            hair.GroomBlob = hair.BindingBlob = null;
            hair.Instance = default;
            if (hair.Deltas.IsCreated) hair.Deltas.Dispose();
            if (hair.RootVertices.IsCreated) hair.RootVertices.Dispose();
            hair.Skin?.Dispose();
            hair.Skin = null;
            hair.Renderer?.Dispose();
            hair.Renderer = null;
            hair.DeltaBuffer?.Release();
            hair.DeltaBuffer = null;
            hair.PhysicsJson = null;
        }

        // Refused while another instance uses the asset, which is what we want.
        static void Unregister(byte[] blob)
        {
            if (blob == null) return;
            ulong id = BitConverter.ToUInt64(blob, ContentHashOffset);
            if (HairSystem.Handle.Api.asset_unregister(HairSystem.Handle.Context, id) == AgesAbiH.AGES_OK)
                s_Registered.Remove(id);
        }

        static ulong Register(SystemHandle<AgesHairApi> handle, byte[] blob)
        {
            ulong id = BitConverter.ToUInt64(blob, ContentHashOffset);
            if (s_Registered.Contains(id)) return id;
            fixed (byte* p = blob)
            {
                int r = handle.Api.asset_register(handle.Context, id, p, (ulong)blob.Length);
                if (r != AgesAbiH.AGES_ERR_STATE) AgesCore.Check(r, "asset_register"); // STATE: still there
            }
            s_Registered.Add(id);
            return id;
        }

        static bool Prepare(SystemHandle<AgesHairApi> handle, AgesHair hair)
        {
            var groom = hair.groom;
            byte[] groomBlob = groom != null ? groom.Cooked : null;
            if (groomBlob == null || groomBlob.Length == 0) return false;
            byte[] bindingBlob = hair.binding != null && hair.binding.Cooked != null && hair.binding.Cooked.Length > 0
                ? hair.binding.Cooked : null;
            if (hair.Instance.id != 0 && (hair.GroomBlob != groomBlob || hair.BindingBlob != bindingBlob)) Release(hair);

            ulong groomId = Register(handle, groomBlob);
            ulong bindingId = bindingBlob != null ? Register(handle, bindingBlob) : 0;
            var api = handle.Api;
            void* ctx = handle.Context;

            if (hair.Instance.id == 0)
            {
                var desc = new AgesHairInstanceDesc
                {
                    size = (uint)sizeof(AgesHairInstanceDesc), version = AgesHairH.AGES_HAIR_STRUCT_VERSION,
                    groom = groomId, binding = bindingId,
                };
                AgesHairInstance instance;
                AgesCore.Check(api.instance_create(ctx, &desc, &instance), "instance_create");
                hair.Instance = instance;
                hair.GroomBlob = groomBlob;
                hair.BindingBlob = bindingBlob;
                hair.ResetRequested = true;

                var info = new AgesHairInstanceInfo
                {
                    size = (uint)sizeof(AgesHairInstanceInfo), version = AgesHairH.AGES_HAIR_STRUCT_VERSION,
                };
                AgesCore.Check(api.instance_info(ctx, instance, &info), "instance_info");
                hair.PointsPerGuide = (int)info.points_per_guide;
                int count = (int)info.guide_point_count;
                hair.Deltas = new NativeArray<AgesHairGpuGuideDelta>(count, Allocator.Persistent);
                hair.DeltaBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, count, sizeof(AgesHairGpuGuideDelta));
                if (bindingBlob != null)
                {
                    int[] unique = HairBlob.UniqueVertices(bindingBlob);
                    hair.Skin = new HairSkin(hair.binding.mesh, unique);
                    hair.RootVertices = new NativeArray<Vector3>(unique.Length, Allocator.Persistent);
                }
                hair.Renderer = new HairRenderer(groomBlob, bindingBlob, hair.PointsPerGuide);
            }

            string json = hair.physics != null ? JsonUtility.ToJson(hair.physics) : "";
            if (json != hair.PhysicsJson)
            {
                var p = new AgesHairParams { size = (uint)sizeof(AgesHairParams), version = AgesHairH.AGES_HAIR_PARAMS_VERSION };
                AgesCore.Check(api.default_params(ctx, &p), "default_params");
                if (hair.physics != null) hair.physics.Apply(ref p);
                AgesCore.Check(api.instance_set_params(ctx, hair.Instance, &p), "instance_set_params");
                hair.PhysicsJson = json;
            }
            return true;
        }

        internal static void Step(float dt)
        {
            if (s_Hair.Count == 0 || !HairSystem.TryOpen()) return;
            var handle = HairSystem.Handle;
            if (!s_Hooked)
            {
                s_Hooked = true;
                handle.Closed += () =>
                {
                    s_Registered.Clear();
                    foreach (var h in s_Hair) h.Instance = default;
                };
            }
            handle.Complete();
            if (handle.Generation != s_Generation)
            {
                // A swapped library keeps instances (state) but not assets.
                s_Generation = handle.Generation;
                s_Registered.Clear();
            }

            var colliders = new NativeArray<HairColliderData>(HairColliderComponent.Active.Count, Allocator.TempJob);
            for (int i = 0; i < colliders.Length; i++) colliders[i] = HairColliderComponent.Active[i].ToNative(dt);
            var inputs = new NativeList<AgesHairFrameInput>(s_Hair.Count, Allocator.TempJob);
            var active = new List<AgesHair>(s_Hair.Count);
            try
            {
                var skinning = default(JobHandle);
                foreach (var hair in s_Hair)
                {
                    try
                    {
                        if (!Prepare(handle, hair)) continue;
                    }
                    catch (Exception e)
                    {
                        Debug.LogError($"[ages:hair] {hair.name}: {e.Message}", hair);
                        hair.enabled = false;
                        break; // the list changed
                    }
                    if (hair.Skin != null)
                    {
                        var renderer = hair.GetComponent<Renderer>();
                        var job = hair.Skin.Schedule(renderer, hair.transform, hair.RootVertices);
                        skinning = JobHandle.CombineDependencies(skinning, job);
                    }
                    active.Add(hair);
                }
                skinning.Complete();
                // The size on the main camera decides the detail of every view.
                Camera camera = Camera.main;
#if UNITY_EDITOR
                if (!Application.isPlaying && UnityEditor.SceneView.lastActiveSceneView != null)
                    camera = UnityEditor.SceneView.lastActiveSceneView.camera;
#endif
                foreach (var hair in active)
                {
                    var lod = new AgesHairLod { size = (uint)sizeof(AgesHairLod), version = AgesHairH.AGES_HAIR_STRUCT_VERSION };
                    AgesCore.Check(handle.Api.lod_evaluate(handle.Context, hair.Instance,
                        hair.Renderer.ScreenPixels(camera, hair.transform), hair.lodBias, &lod), "lod_evaluate");
                    hair.Lod = lod;
                }
                foreach (var hair in active) inputs.Add(Input(hair, dt, colliders));
                if (inputs.Length == 0) return;

                var api = handle.Api;
                var info = new AgesHairFrameInfo
                {
                    size = (uint)sizeof(AgesHairFrameInfo), version = AgesHairH.AGES_HAIR_STRUCT_VERSION,
                };
                AgesCore.Check(api.frame_begin(handle.Context, (AgesHairFrameInput*)inputs.GetUnsafePtr(), (uint)inputs.Length, &info),
                    "frame_begin");
                var simulate = new HairSimulateJob().Schedule((int)info.item_count, 4);
                handle.AddDependency(simulate);
                handle.Complete();
                var stats = new AgesHairStats { size = (uint)sizeof(AgesHairStats), version = AgesHairH.AGES_HAIR_STRUCT_VERSION };
                AgesCore.Check(api.frame_end(handle.Context, &stats), "frame_end");
                Stats = stats;
                foreach (var hair in active)
                {
                    hair.DeltaBuffer.SetData(hair.Deltas);
                    hair.Renderer.Draw(hair.material, hair.transform, hair.DeltaBuffer, hair.RootVertices, hair.gameObject.layer,
                        (int)hair.Lod.curve_count, hair.Lod.width_scale, hair.HasLightProbe ? (UnityEngine.Rendering.SphericalHarmonicsL2?)hair.LightProbe : null);
                    hair.ResetRequested = false;
                }
            }
            finally
            {
                colliders.Dispose();
                inputs.Dispose();
            }
        }

        static AgesHairFrameInput Input(AgesHair hair, float dt, NativeArray<HairColliderData> colliders)
        {
            var t = hair.transform;
            Vector3 p = t.position, s = t.lossyScale, w = hair.wind;
            Quaternion q = t.rotation;
            var input = new AgesHairFrameInput
            {
                instance = hair.Instance,
                // Outside Play mode the strands follow the rest shape.
                flags = (Application.isPlaying && hair.Lod.simulate != 0 ? AgesHairH.AGES_HAIR_FRAME_SIMULATE : 0u) |
                        (hair.ResetRequested ? AgesHairH.AGES_HAIR_FRAME_RESET : 0u),
                dt = dt,
                transform = new AgesTransform
                {
                    rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                    pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                    scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
                },
                colliders = AgesCore.ReadView(colliders),
                wind_m_s = new AgesVec3 { x = w.x, y = w.y, z = w.z },
                out_deltas = AgesCore.View(hair.Deltas),
            };
            if (hair.Skin != null) input.skinned_vertices = AgesCore.ReadView(hair.RootVertices);
            return input;
        }

        internal static void DrawGuides(AgesHair hair)
        {
            if (hair.Instance.id == 0 || !HairSystem.Handle.IsAttached || !hair.Deltas.IsCreated) return;
            HairSystem.Handle.Complete();
            var points = new NativeArray<AgesHairDebugPoint>(hair.Deltas.Length, Allocator.Temp);
            uint count = 0;
            var view = AgesCore.View(points);
            if (HairSystem.Handle.Api.debug_guides(HairSystem.Handle.Context, hair.Instance, view, &count) >= 0)
            {
                Gizmos.color = new Color(1f, 0.75f, 0.2f);
                Gizmos.matrix = hair.transform.localToWorldMatrix;
                for (int i = 1; i < points.Length; i++)
                {
                    var a = points[i - 1];
                    var b = points[i];
                    if (a.guide != b.guide) continue;
                    Gizmos.DrawLine(new Vector3(a.position.x, a.position.y, a.position.z),
                                    new Vector3(b.position.x, b.position.y, b.position.z));
                }
            }
            points.Dispose();
        }

        [ExecuteAlways]
        [DefaultExecutionOrder(10000)]
        sealed class HairDriver : MonoBehaviour
        {
            void LateUpdate()
            {
                // A driver from before a script reload removes itself.
                if (s_Driver != this)
                {
                    DestroyImmediate(gameObject);
                    return;
                }
                Step(Application.isPlaying ? Time.deltaTime : 0f);
            }
        }
    }
}
