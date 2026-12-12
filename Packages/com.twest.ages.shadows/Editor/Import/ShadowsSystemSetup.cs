// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Shadows.Editor
{
    /// <summary>The Hub's Set up for virtual shadow maps: the renderer feature, rendering layers and a shadowed sun.</summary>
    public sealed class ShadowsSystemSetup : IAgesSystemSetup
    {
        public string Package => "com.twest.ages.shadows";

        const string VirtualGeometry = "com.twest.virtualgeometry";

        public IEnumerable<AgesSetupStep> Steps()
        {
            yield return new AgesSetupStep
            {
                Name = "Virtual geometry package",
                Detail = "Virtual shadow maps draw virtual geometry casters with a shader from com.twest.virtualgeometry, which won't compile without it. Installs it.",
                IsDone = () => UnityEditor.PackageManager.PackageInfo.FindForPackageName(VirtualGeometry) != null || AgesInstallRunner.Busy,
                Apply = InstallVirtualGeometry,
            };
            yield return new AgesSetupStep
            {
                Name = "Virtual shadow maps feature and layers",
                Detail = "Adds the feature to every renderer of every URP asset (each quality level, PC and Mobile alike) so every Game camera gets it, and turns on Use Rendering Layers.",
                IsDone = () => AgesShadowsSetup.ActivePipeline == null || AgesShadowsSetup.AllPipelines().TrueForAll(a => a.useRenderingLayers) &&
                               AgesShadowsSetup.AllRenderers().TrueForAll(r => AgesShadowsSetup.FindFeature(r) != null),
                Apply = () => AgesShadowsSetup.SetUpScene(),
            };
            yield return new AgesSetupStep
            {
                Name = "Shadowed sun",
                Detail = "Adds a Shadow Light to the scene's main directional light (a sun is made when the scene has none) and static caster hints.",
                SceneScope = true,
                IsDone = () => AgesShadowsSetup.ActivePipeline == null || AgesShadowsSetup.MainDirectionalLight()?.GetComponent<AgesShadowLight>() != null,
                Apply = () =>
                {
                    if (AgesShadowsSetup.MainDirectionalLight() == null) AgesSetupKit.EnsureSun();
                    AgesShadowsSetup.SetUpScene();
                },
            };
            yield return new AgesSetupStep
            {
                Name = "Sunlight reaches the scene",
                Detail = "When the AGES Sky's clouds cover the sun over the main camera, the scene is lit by the sky alone and shows no sun shadows. " +
                         $"Sets the sky light's Surface Shadow to {AgesShadowsSetup.CloudFixStrength:0.0}, so half the sun gets through; the clouds look the same.",
                SceneScope = true,
                IsDone = () =>
                {
                    var main = AgesShadowsSetup.MainDirectionalLight();
                    return main == null || Camera.main == null || !AgesShadowsSetup.CloudsHideSun(main, Camera.main, false);
                },
                Apply = () => AgesShadowsSetup.LetSunThroughClouds(AgesShadowsSetup.MainDirectionalLight()),
            };
        }

        static void InstallVirtualGeometry()
        {
            if (AgesInstallRunner.Busy) return;
            var catalog = AgesCatalog.LoadShipped();
            var plan = AgesInstaller.PlanInstall(catalog, new[] { VirtualGeometry }, AgesInstaller.ReadInstalled(), AgesPackageSource.Detect(),
                System.IO.Path.GetFullPath(System.IO.Path.Combine(Application.dataPath, "..", "Packages")));
            if (!plan.Ok)
            {
                Debug.LogError("[ages] shadows: cannot install virtual geometry: " + plan.Error);
                return;
            }
            if (!plan.IsEmpty) AgesInstallRunner.Start(catalog, plan);
        }
    }
}
