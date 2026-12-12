// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Wind
{
    /// <summary>Instances of one wind species, drawn indirectly and skinned from the world's bone buffer.</summary>
    [ExecuteAlways, AddComponentMenu("AGES/Wind/Wind Foliage Renderer")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.wind/Editor/Icons/AgesWindComponent.png")]
    public class WindFoliageRenderer : MonoBehaviour
    {
        [Serializable]
        public struct Placement
        {
            [Tooltip("Position in world space, in meters.")]
            public Vector3 position;
            [Tooltip("Rotation in world space.")]
            public Quaternion rotation;
            [Tooltip("Uniform scale; 1 keeps the original size.")]
            public float scale;
        }

        struct InstanceData // matches AgesWindInstanceData in ages_wind_skin.hlsl
        {
            public Matrix4x4 objectToWorld;
            public uint boneOffset;
            public uint pad0, pad1, pad2;
        }

        [Tooltip("Wind species whose instances this renderer draws.")]
        public WindSpecies species;
        [Tooltip("A material using AGES/Wind/Foliage Lit.")]
        public Material material;
        [Tooltip("Whether the instances cast shadows: on, off, two sided, or shadows only.")]
        public ShadowCastingMode shadows = ShadowCastingMode.On;
        [Tooltip("World space.")]
        public List<Placement> instances = new();

        NativeArray<AgesWindInstance> m_Handles;
        NativeArray<uint> m_Offsets;
        NativeArray<InstanceData> m_Data;
        GraphicsBuffer m_InstanceBuffer, m_Arguments;
        MaterialPropertyBlock m_Properties;
        WindSpecies m_Species;
        WindWorld m_World;
        Bounds m_Bounds;
        int m_Epoch = -1;
        bool m_Dirty = true;

        public int Count => instances.Count;

        /// <summary>Call after changing <see cref="instances"/> or the species.</summary>
        public void Rebuild() => m_Dirty = true;

        public void SetInstances(IEnumerable<Placement> placements)
        {
            instances.Clear();
            instances.AddRange(placements);
            Rebuild();
        }

        void OnEnable()
        {
            m_Dirty = true;
            BindFallbackBuffers();
        }

        static GraphicsBuffer s_Fallback;

        // Passes that draw the foliage material without this renderer's buffers (previews, depth-only passes) read zeros.
        static void BindFallbackBuffers()
        {
            if (s_Fallback == null)
            {
                s_Fallback = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 64, 128) { name = "AGES wind fallback" };
                s_Fallback.SetData(new Vector4[64 * 8]);
                Application.quitting += () => { s_Fallback?.Release(); s_Fallback = null; };
#if UNITY_EDITOR
                UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += () => { s_Fallback?.Release(); s_Fallback = null; };
#endif
            }
            Shader.SetGlobalBuffer("_AgesWindBones", s_Fallback);
            Shader.SetGlobalBuffer("_AgesWindPreviousBones", s_Fallback);
            Shader.SetGlobalBuffer("_AgesWindInstances", s_Fallback);
        }
        void OnValidate() => m_Dirty = true;
        void OnDisable() => Release();

        void Release()
        {
            if (m_World != null && m_Handles.IsCreated && m_World.Epoch == m_Epoch) m_World.DestroyInstances(m_Handles);
            if (m_Handles.IsCreated) m_Handles.Dispose();
            if (m_Offsets.IsCreated) m_Offsets.Dispose();
            if (m_Data.IsCreated) m_Data.Dispose();
            m_InstanceBuffer?.Release();
            m_Arguments?.Release();
            m_InstanceBuffer = m_Arguments = null;
            m_World = null;
            m_Epoch = -1;
        }

        bool Create(WindWorld world)
        {
            Release();
            m_Dirty = false;
            m_Species = species;
            int n = instances.Count;
            if (n == 0) return false;

            var transforms = new NativeArray<AgesTransform>(n, Allocator.Temp);
            m_Handles = new NativeArray<AgesWindInstance>(n, Allocator.Persistent);
            m_Offsets = new NativeArray<uint>(n, Allocator.Persistent);
            m_Data = new NativeArray<InstanceData>(n, Allocator.Persistent);
            float reach = 0f;
            for (int i = 0; i < n; i++)
            {
                var p = instances[i];
                var scale = Vector3.one * p.scale;
                transforms[i] = WindMath.ToNative(p.position, p.rotation, scale);
                m_Data[i] = new InstanceData { objectToWorld = Matrix4x4.TRS(p.position, p.rotation, scale) };
                reach = Mathf.Max(reach, species.boundsRadius * p.scale);
                if (i == 0) m_Bounds = new Bounds(p.position, Vector3.zero);
                else m_Bounds.Encapsulate(p.position);
            }
            m_Bounds.Expand(2f * reach + 2f);

            bool created = world.CreateInstances(species, transforms, m_Handles);
            transforms.Dispose();
            if (!created)
            {
                m_Handles.Dispose();
                return false;
            }
            m_World = world;
            m_Epoch = world.Epoch;

            m_InstanceBuffer = new GraphicsBuffer(GraphicsBuffer.Target.Structured, n, 80);
            var mesh = species.renderMesh;
            m_Arguments = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments, mesh.subMeshCount,
                GraphicsBuffer.IndirectDrawIndexedArgs.size);
            var commands = new GraphicsBuffer.IndirectDrawIndexedArgs[mesh.subMeshCount];
            for (int s = 0; s < commands.Length; s++)
                commands[s] = new GraphicsBuffer.IndirectDrawIndexedArgs
                {
                    indexCountPerInstance = mesh.GetIndexCount(s),
                    instanceCount = (uint)n,
                    startIndex = mesh.GetIndexStart(s),
                    baseVertexIndex = mesh.GetBaseVertex(s),
                };
            m_Arguments.SetData(commands);
            return true;
        }

        void LateUpdate() // after WindWorld.LateUpdate (execution order -50)
        {
            var world = WindWorld.Main;
            if (!world || !species || !species.IsCooked || !material) return;
            if (m_Dirty || m_Species != species || m_World != world || m_Epoch != world.Epoch)
            {
                if (!world.IsRunning) return;
                if (!Create(world)) return;
            }
            if (world.Bones == null || !world.GetBoneOffsets(m_Handles, m_Offsets)) return;

            for (int i = 0; i < m_Data.Length; i++)
            {
                var d = m_Data[i];
                d.boneOffset = m_Offsets[i];
                m_Data[i] = d;
            }
            m_InstanceBuffer.SetData(m_Data);

            if (AgesGraphics.ShadersCompiling) return; // the placeholder shader has no buffers: draw next frame
            m_Properties ??= new MaterialPropertyBlock();
            m_Properties.SetBuffer("_AgesWindBones", world.Bones);
            m_Properties.SetBuffer("_AgesWindPreviousBones", world.PreviousBones);
            m_Properties.SetBuffer("_AgesWindInstances", m_InstanceBuffer);
            var parameters = new RenderParams(material)
            {
                worldBounds = m_Bounds,
                matProps = m_Properties,
                shadowCastingMode = shadows,
                receiveShadows = true,
                motionVectorMode = MotionVectorGenerationMode.Object,
                layer = gameObject.layer,
            };
            Graphics.RenderMeshIndirect(parameters, species.renderMesh, m_Arguments, species.renderMesh.subMeshCount);
        }
    }
}
