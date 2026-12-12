// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace Ages.Post.Editor
{
    /// <summary>
    /// Ready-made post-processing looks, one click each (GameObject > AGES > Post): a global volume
    /// with its own profile asset (under the AGES generated-files folder), the renderer feature
    /// added if the active URP asset lacks it. Every value stays editable on the volume.
    /// </summary>
    public static class PostPresetMenus
    {
        public const string Package = "com.twest.ages.post";

        [MenuItem("GameObject/AGES/Post/Cinematic", false, 40)]
        [AgesPreset(Package, "Post", "Cinematic", Order = 0,
            Description = "Shallow depth of field, soft bloom, filmic tone mapping, a little grain and vignette, slightly muted color.")]
        public static void Cinematic() => Look("Cinematic", profile =>
        {
            var dof = Add<AgesDepthOfField>(profile);
            dof.enable.Override(true);
            dof.focalDistance.Override(8f);
            dof.aperture.Override(2.2f);
            Tone(profile, TonemappingMode.ACES);
            var bloom = Add<Bloom>(profile);
            bloom.threshold.Override(1f);
            bloom.intensity.Override(0.55f);
            bloom.scatter.Override(0.75f);
            var color = Add<ColorAdjustments>(profile);
            color.contrast.Override(14f);
            color.saturation.Override(-10f);
            color.postExposure.Override(-0.1f);
            var vignette = Add<Vignette>(profile);
            vignette.intensity.Override(0.32f);
            vignette.smoothness.Override(0.45f);
            var grain = Add<FilmGrain>(profile);
            grain.type.Override(FilmGrainLookup.Thin1);
            grain.intensity.Override(0.22f);
            var fringe = Add<ChromaticAberration>(profile);
            fringe.intensity.Override(0.08f);
        });

        [MenuItem("GameObject/AGES/Post/Game Default", false, 41)]
        [AgesPreset(Package, "Post", "Game Default", Order = 1,
            Description = "A clean, safe look: automatic exposure, gentle bloom, neutral tone mapping, a touch of saturation and vignette.")]
        public static void GameDefault() => Look("Game Default", profile =>
        {
            Tone(profile, TonemappingMode.Neutral);
            var bloom = Add<Bloom>(profile);
            bloom.threshold.Override(1.1f);
            bloom.intensity.Override(0.25f);
            bloom.scatter.Override(0.6f);
            var color = Add<ColorAdjustments>(profile);
            color.saturation.Override(6f);
            color.contrast.Override(6f);
            var vignette = Add<Vignette>(profile);
            vignette.intensity.Override(0.14f);
        });

        [MenuItem("GameObject/AGES/Post/Stylized", false, 42)]
        [AgesPreset(Package, "Post", "Stylized", Order = 2,
            Description = "Saturated, bright and bloomy with warm color: a painted, cartoon-like picture.")]
        public static void Stylized() => Look("Stylized", profile =>
        {
            Tone(profile, TonemappingMode.Neutral);
            var bloom = Add<Bloom>(profile);
            bloom.threshold.Override(0.85f);
            bloom.intensity.Override(0.9f);
            bloom.scatter.Override(0.82f);
            var color = Add<ColorAdjustments>(profile);
            color.saturation.Override(32f);
            color.contrast.Override(22f);
            color.postExposure.Override(0.25f);
            var balance = Add<WhiteBalance>(profile);
            balance.temperature.Override(12f);
            balance.tint.Override(-4f);
            var vignette = Add<Vignette>(profile);
            vignette.intensity.Override(0.24f);
            vignette.smoothness.Override(0.6f);
        });

        static T Add<T>(VolumeProfile profile) where T : VolumeComponent
        {
            var component = profile.Add<T>(false);
            AssetDatabase.AddObjectToAsset(component, profile);
            return component;
        }

        static void Tone(VolumeProfile profile, TonemappingMode mode) => Add<Tonemapping>(profile).mode.Override(mode);

        static void Look(string name, Action<VolumeProfile> fill)
        {
            PostSetup.InstallFeature();
            var go = new GameObject("AGES Post - " + name);
            var volume = go.AddComponent<Volume>();
            volume.isGlobal = true;
            var profile = ScriptableObject.CreateInstance<VolumeProfile>();
            AgesPaths.Create(profile, AgesPaths.Shared("Post"), "AgesPost" + name.Replace(" ", ""));
            // Exposure first: every look keeps the automatic exposure of a new post volume.
            var exposure = Add<AgesAutoExposure>(profile);
            exposure.enable.Override(true);
            fill(profile);
            EditorUtility.SetDirty(profile);
            AssetDatabase.SaveAssets();
            volume.sharedProfile = profile;
            Undo.RegisterCreatedObjectUndo(go, "Add " + name);
            Selection.activeGameObject = go;
        }
    }
}
