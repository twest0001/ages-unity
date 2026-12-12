// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.EditorTools
{
    /// <summary>
    /// The one-click graphics fix for the AGES GPU features (see <see cref="AgesGraphics"/>): a new
    /// Linux project starts on OpenGL Core, where they cannot run. <see cref="UseVulkanOnLinux"/>
    /// puts Vulkan first for Linux and restarts the editor on it.
    /// </summary>
    public static class AgesGraphicsSetup
    {
        /// <summary>True when this is a Linux editor whose Linux graphics APIs do not start with Vulkan.</summary>
        public static bool LinuxNeedsVulkan =>
            Application.platform == RuntimePlatform.LinuxEditor && !VulkanFirst(BuildTarget.StandaloneLinux64);

        static bool VulkanFirst(BuildTarget target) =>
            !PlayerSettings.GetUseDefaultGraphicsAPIs(target) &&
            PlayerSettings.GetGraphicsAPIs(target).FirstOrDefault() == GraphicsDeviceType.Vulkan;

        /// <summary>Sets Vulkan as the only Linux graphics API (OpenGL Core kept as a fallback), recorded for Undo.</summary>
        public static void SetVulkanFirst()
        {
            var target = BuildTarget.StandaloneLinux64;
            var player = Resources.FindObjectsOfTypeAll<PlayerSettings>().FirstOrDefault();
            if (player != null) Undo.RecordObject(player, "Use Vulkan on Linux");
            PlayerSettings.SetUseDefaultGraphicsAPIs(target, false);
            PlayerSettings.SetGraphicsAPIs(target, new[] { GraphicsDeviceType.Vulkan, GraphicsDeviceType.OpenGLCore });
            AssetDatabase.SaveAssets();
        }

#if UNITY_EDITOR_LINUX
        [MenuItem("Tools/AGES/Use Vulkan on Linux", false, 200)]
#endif
        public static void UseVulkanOnLinux()
        {
            SetVulkanFirst();
            if (SystemInfo.graphicsDeviceType == GraphicsDeviceType.Vulkan || Application.platform != RuntimePlatform.LinuxEditor)
            {
                Debug.Log("[ages] Linux now uses Vulkan.");
                return;
            }
            Debug.Log("[ages] Linux now uses Vulkan; restarting the editor so it runs on Vulkan.");
            if (EditorSceneManager.SaveCurrentModifiedScenesIfUserWantsTo())
                EditorApplication.OpenProject(Directory.GetCurrentDirectory());
            else
                Debug.Log("[ages] Restart the editor to run it on Vulkan.");
        }

#if UNITY_EDITOR_LINUX
        [MenuItem("Tools/AGES/Use Vulkan on Linux", true)]
        static bool UseVulkanOnLinuxValidate() => LinuxNeedsVulkan || AgesGraphics.IsOpenGL;
#endif
    }
}
