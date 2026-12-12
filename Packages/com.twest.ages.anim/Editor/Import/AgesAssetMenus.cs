// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Anim;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Anim.EditorTools
{
    /// <summary>Create-from-selection commands, Cook All / Validate All and cook-on-save.</summary>
    public static class AgesAssetMenus
    {
        public const string Package = "com.twest.ages.anim";

        static IEnumerable<T> Selected<T>() where T : Object => Selection.objects.OfType<T>();

        static GameObject SelectedModel() => Selection.objects.OfType<GameObject>().FirstOrDefault(g => g.transform.childCount > 0);

        /// <summary>A skeleton asset next to the model, cooked.</summary>
        public static AgesSkeleton CreateSkeleton(GameObject model, string path = null)
        {
            if (path == null)
            {
                string source = AssetDatabase.GetAssetPath(model);
                string folder = Ages.EditorKit.AgesPaths.NextTo(source, "Animation");
                path = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{model.name} Skeleton.asset");
            }
            var skeleton = ScriptableObject.CreateInstance<AgesSkeleton>();
            skeleton.source = model;
            var animator = model.GetComponent<Animator>();
            if (animator != null) skeleton.avatar = animator.avatar;
            AssetDatabase.CreateAsset(skeleton, path);
            AgesCooker.Cook(skeleton);
            AssetDatabase.SaveAssetIfDirty(skeleton);
            return skeleton;
        }

        public static AgesClip CreateClip(AnimationClip source, AgesSkeleton skeleton, string path = null)
        {
            if (path == null)
            {
                string folder = Path.GetDirectoryName(AssetDatabase.GetAssetPath(skeleton));
                path = AssetDatabase.GenerateUniqueAssetPath($"{folder}/{source.name}.asset");
            }
            var clip = ScriptableObject.CreateInstance<AgesClip>();
            clip.source = source;
            clip.skeleton = skeleton;
            AssetDatabase.CreateAsset(clip, path);
            AgesCooker.Cook(clip);
            AssetDatabase.SaveAssetIfDirty(clip);
            return clip;
        }

        [MenuItem("Assets/AGES/Animation Core/Create Skeleton From Model")]
        static void SkeletonFromSelection()
        {
            var skeleton = CreateSkeleton(SelectedModel());
            Selection.activeObject = skeleton;
            EditorGUIUtility.PingObject(skeleton);
        }

        [MenuItem("Assets/AGES/Animation Core/Create Skeleton From Model", true)]
        static bool CanCreateSkeleton() => SelectedModel() != null;

        [MenuItem("Assets/AGES/Animation Core/Create AGES Clips")]
        static void ClipsFromSelection()
        {
            var skeleton = Selected<AgesSkeleton>().First();
            var made = Selected<AnimationClip>().Select(c => (Object)CreateClip(c, skeleton)).ToArray();
            Selection.objects = made;
        }

        [MenuItem("Assets/AGES/Animation Core/Create AGES Clips", true)]
        static bool CanCreateClips() => Selected<AgesSkeleton>().Count() == 1 && Selected<AnimationClip>().Any();

        [MenuItem("GameObject/AGES/Animation Core/Animation World", false, 10)]
        static void CreateWorld(MenuCommand command)
        {
            var go = new GameObject("AGES Animation World", typeof(AgesAnimationWorld));
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            Undo.RegisterCreatedObjectUndo(go, "Create Animation World");
            Selection.activeObject = go;
        }

        public static IEnumerable<AgesCookedAsset> AllAssets() => AssetDatabase.FindAssets("t:" + nameof(AgesCookedAsset))
            .Select(AssetDatabase.GUIDToAssetPath).Select(AssetDatabase.LoadAssetAtPath<AgesCookedAsset>).Where(a => a != null);

        /// <summary>Cooks every stale asset; returns how many failed.</summary>
        [MenuItem("Tools/AGES/Animation Core/Cook All")]
        [AgesTool(Package, "Cook All", Description = "Cook every stale animation asset in the project.", Order = 10)]
        public static void CookAll()
        {
            var assets = AllAssets().ToList();
            int cooked = 0, failed = 0;
            int progress = Progress.Start("AGES: cooking animation assets");
            for (int i = 0; i < assets.Count; i++)
            {
                Progress.Report(progress, i / (float)Mathf.Max(1, assets.Count), assets[i].name);
                if (!AgesCooker.IsStale(assets[i])) continue;
                if (AgesCooker.Cook(assets[i])) cooked++;
                else failed++;
            }
            Progress.Finish(progress, failed == 0 ? Progress.Status.Succeeded : Progress.Status.Failed);
            AssetDatabase.SaveAssets();
            Debug.Log($"[ages] cooked {cooked} of {assets.Count} animation assets, {failed} failed");
        }

        [MenuItem("Tools/AGES/Animation Core/Validate All")]
        [AgesTool(Package, "Validate All", Description = "Report stale, uncooked and failed animation assets.", Order = 11)]
        public static void ValidateAll()
        {
            int bad = 0;
            foreach (var a in AllAssets())
            {
                if (!a.IsCooked) Debug.LogWarning($"[ages] {a.name}: not cooked {a.CookError}", a);
                else if (AgesCooker.IsStale(a)) Debug.LogWarning($"[ages] {a.name}: stale, cook it again", a);
                else continue;
                bad++;
            }
            Debug.Log(bad == 0 ? "[ages] all animation assets are cooked and current" : $"[ages] {bad} animation asset(s) need attention");
        }

        /// <summary>Cooking on save: a saved asset never carries a stale blob.</summary>
        sealed class CookOnSave : AssetModificationProcessor
        {
            static string[] OnWillSaveAssets(string[] paths)
            {
                foreach (string path in paths)
                {
                    if (AssetDatabase.GetMainAssetTypeAtPath(path) == null) continue;
                    var asset = AssetDatabase.LoadMainAssetAtPath(path) as AgesCookedAsset;
                    if (asset == null || !Complete(asset) || !AgesCooker.IsStale(asset)) continue;
                    AgesCooker.Cook(asset);
                }
                return paths;
            }

            /// <summary>Half-filled assets are left alone; their inspector says what is missing.</summary>
            static bool Complete(AgesCookedAsset a) => a switch
            {
                AgesSkeleton s => s.source != null,
                AgesClip c => c.source != null && c.skeleton != null,
                AgesBoneMask m => m.skeleton != null,
                _ => true,
            };
        }
    }
}
