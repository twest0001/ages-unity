// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace Ages.Anim.EditorTools
{
    /// <summary>
    /// One command from a model to everything the native side plays: a cooked skeleton beside the model and one cooked
    /// clip for every animation clip inside it. Assets that exist already are reused, so running it again only adds
    /// what is new.
    /// </summary>
    public static class AgesModelSetup
    {
        public sealed class Result
        {
            public AgesSkeleton skeleton;
            public readonly List<AgesClip> clips = new List<AgesClip>();
            public int createdSkeletons, createdClips;
        }

        /// <summary>The animation clips stored in a model file (the hidden preview clips are left out).</summary>
        public static List<AnimationClip> ClipsOf(GameObject model)
        {
            string path = AssetDatabase.GetAssetPath(model);
            if (string.IsNullOrEmpty(path)) return new List<AnimationClip>();
            return AssetDatabase.LoadAllAssetsAtPath(path).OfType<AnimationClip>()
                .Where(c => !c.name.StartsWith("__preview__")).ToList();
        }

        static AgesSkeleton ExistingSkeleton(GameObject model) =>
            AgesAssetMenus.AllAssets().OfType<AgesSkeleton>().FirstOrDefault(s => s.source == model);

        static AgesClip ExistingClip(AnimationClip source, AgesSkeleton skeleton) =>
            AgesAssetMenus.AllAssets().OfType<AgesClip>().FirstOrDefault(c => c.source == source && c.skeleton == skeleton);

        /// <summary>Sets up one model. Pass clips to override the ones found in the model file.</summary>
        public static Result SetUp(GameObject model, IEnumerable<AnimationClip> clips = null)
        {
            var result = new Result { skeleton = ExistingSkeleton(model) };
            if (result.skeleton == null)
            {
                result.skeleton = AgesAssetMenus.CreateSkeleton(model);
                result.createdSkeletons++;
            }
            else if (AgesCooker.IsStale(result.skeleton)) AgesCooker.Cook(result.skeleton);
            foreach (var source in clips ?? ClipsOf(model))
            {
                var clip = ExistingClip(source, result.skeleton);
                if (clip == null)
                {
                    clip = AgesAssetMenus.CreateClip(source, result.skeleton);
                    result.createdClips++;
                }
                else if (AgesCooker.IsStale(clip)) AgesCooker.Cook(clip);
                result.clips.Add(clip);
            }
            AssetDatabase.SaveAssets();
            return result;
        }

        /// <summary>Sets up every model, with a progress bar.</summary>
        public static List<Result> SetUp(IEnumerable<GameObject> models)
        {
            var list = models.ToList();
            var results = new List<Result>();
            int progress = Progress.Start("AGES: setting up animation from models");
            try
            {
                for (int i = 0; i < list.Count; i++)
                {
                    Progress.Report(progress, i / (float)list.Count, list[i].name);
                    results.Add(SetUp(list[i]));
                }
            }
            finally { Progress.Finish(progress); }
            Debug.Log($"[ages] animation set up for {list.Count} model(s): " +
                      $"{results.Sum(r => r.createdSkeletons)} skeleton(s) and {results.Sum(r => r.createdClips)} clip(s) created.");
            return results;
        }

        [MenuItem("Assets/AGES/Animation Core/Set Up From Model")]
        static void FromSelection()
        {
            var results = SetUp(Selection.objects.OfType<GameObject>().Where(IsModel));
            Selection.objects = results.Select(r => (Object)r.skeleton).ToArray();
        }

        [MenuItem("Assets/AGES/Animation Core/Set Up From Model", true)]
        static bool CanSetUp() => Selection.objects.OfType<GameObject>().Any(IsModel);

        static bool IsModel(GameObject go) =>
            go != null && go.transform.childCount > 0 && AssetDatabase.Contains(go) && !PrefabUtility.IsPartOfNonAssetPrefabInstance(go);
    }
}
