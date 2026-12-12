// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages
{
    /// <summary>
    /// Whether the AGES GPU features (renderer features and compute passes) can run on the
    /// current graphics device. They are built and tested on Vulkan, Direct3D and Metal; on
    /// OpenGL their compute passes bind more resources than the driver allows, so they
    /// draw nothing and flood the Console. A renderer feature asks <see cref="CanRun"/> and
    /// stays off with one warning instead. On Linux, Window > AGES > Hub switches the project
    /// to Vulkan in one click.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class AgesGraphics
    {
        static bool s_Warned;

        /// <summary>True when the device is OpenGL Core or OpenGL ES.</summary>
        public static bool IsOpenGL =>
            SystemInfo.graphicsDeviceType == GraphicsDeviceType.OpenGLCore ||
            SystemInfo.graphicsDeviceType == GraphicsDeviceType.OpenGLES3;

        /// <summary>
        /// True in the Editor while Unity compiles shaders in the background. A draw that binds a compute
        /// buffer (instanced or indirect) would meet Unity's placeholder shader then and log "Shader requires
        /// a compute buffer ... but none provided" once, so those draws wait a frame instead. Always false in a player.
        /// </summary>
        public static bool ShadersCompiling =>
#if UNITY_EDITOR
            UnityEditor.ShaderUtil.anythingCompiling;
#else
            false;
#endif

        /// <summary>True when the AGES GPU features can run: compute shaders on a device other than OpenGL.</summary>
        public static bool GpuFeaturesSupported =>
            SystemInfo.supportsComputeShaders && !IsOpenGL && SystemInfo.graphicsDeviceType != GraphicsDeviceType.Null;

        /// <summary>
        /// True when the GPU feature of <paramref name="system"/> may run. Otherwise false, and the
        /// first call of the session logs one warning that says why and what to do.
        /// </summary>
        public static bool CanRun(string system)
        {
            if (GpuFeaturesSupported) return true;
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Null) return false; // batch mode without graphics: nothing to draw
            if (!s_Warned)
            {
                s_Warned = true;
                Debug.LogWarning(UnsupportedMessage(system));
            }
            return false;
        }

        /// <summary>The warning text for an unsupported device.</summary>
        public static string UnsupportedMessage(string system)
        {
            string apis = Application.platform == RuntimePlatform.OSXEditor ? "Metal"
                : Application.platform == RuntimePlatform.WindowsEditor ? "Direct3D 12 or Vulkan" : "Vulkan";
            string fix = Application.platform == RuntimePlatform.LinuxEditor
                ? " To use them, open Window > AGES > Hub and press Use Vulkan (or Tools > AGES > Use Vulkan on Linux)."
                : $" To use them, choose {apis} under Project Settings > Player > Other Settings > Graphics APIs.";
            string what = SystemInfo.supportsComputeShaders ? $"the {SystemInfo.graphicsDeviceType} graphics API" : "a graphics device without compute shaders";
            return $"[ages] AGES GPU features ({system} and others) are off: this editor runs {what}, and they need Vulkan, Direct3D or Metal." + fix;
        }

        /// <summary>For tests: forget that the warning was logged.</summary>
        internal static void ResetWarning() => s_Warned = false;
    }
}
