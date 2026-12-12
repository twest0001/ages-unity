// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace VirtualGeometry
{
    /// <summary>
    /// Small stand-ins bound as global buffers under every VG buffer name. A pass binds the real buffers through its
    /// property block; a draw that reaches the GPU without them (a shader's first use, a camera VG did not set up) would
    /// otherwise log "Shader requires a compute buffer ... but none provided" and skip the draw. Property blocks win over globals.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class VGDummyBuffers
    {
        static GraphicsBuffer s_Structured, s_Raw;

        /// <summary>Binds the stand-ins (once; cheap to call every frame).</summary>
        public static void Bind()
        {
            if (s_Structured == null && s_Raw == null)
            {
#if UNITY_EDITOR
                UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Release;
                UnityEditor.EditorApplication.quitting += Release;
#else
                Application.quitting += Release;
#endif
            }
            if (s_Structured == null)
            {
                s_Structured = new GraphicsBuffer(GraphicsBuffer.Target.Structured, 16, 144) { name = "VG dummy structured" };
                s_Structured.SetData(new byte[16 * 144]);
            }
            if (s_Raw == null)
            {
                s_Raw = new GraphicsBuffer(GraphicsBuffer.Target.Raw, 256, 4) { name = "VG dummy raw" };
                s_Raw.SetData(new uint[256]);
            }
            Shader.SetGlobalBuffer(VGShaderIds.Clusters, s_Structured);
            Shader.SetGlobalBuffer(VGShaderIds.Vertices, s_Structured);
            Shader.SetGlobalBuffer(VGShaderIds.Triangles, s_Structured);
            Shader.SetGlobalBuffer(VGShaderIds.Instances, s_Structured);
            Shader.SetGlobalBuffer(VGShaderIds.Materials, s_Structured);
            Shader.SetGlobalBuffer(VGShaderIds.SwClusters, s_Structured);
            Shader.SetGlobalBuffer(VGShaderIds.HwClusters, s_Structured);
            Shader.SetGlobalBuffer(VGShaderIds.Counters, s_Raw);
            Shader.SetGlobalBuffer(VGShaderIds.VisBuffer, s_Raw);
        }

        /// <summary>Frees the stand-ins before a domain reload or quit; the next Bind makes them again.</summary>
        public static void Release()
        {
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload -= Release;
            UnityEditor.EditorApplication.quitting -= Release;
#else
            Application.quitting -= Release;
#endif
            s_Structured?.Release();
            s_Raw?.Release();
            s_Structured = s_Raw = null;
        }
    }
}
