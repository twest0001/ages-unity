// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using Ages.EditorKit;
using Ages.Post.Rendering;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Post.Editor
{
    /// <summary>The Hub's Set up for post: the renderer feature, a global volume with auto exposure and a quality asset.</summary>
    public sealed class PostSystemSetup : IAgesSystemSetup
    {
        public string Package => "com.twest.ages.post";

        public IEnumerable<AgesSetupStep> Steps()
        {
            yield return AgesSetupKit.RendererFeature("AgesPostRendererFeature", "Post");
            yield return new AgesSetupStep
            {
                Name = "Post volume",
                Detail = $"Adds a global Volume with auto exposure; its profile is saved in {AgesPaths.Shared("Post")}.",
                SceneScope = true,
                IsDone = () => Object.FindObjectsByType<Volume>(FindObjectsInactive.Include, FindObjectsSortMode.None)
                    .Any(v => v.sharedProfile != null && v.sharedProfile.Has<AgesAutoExposure>()),
                Apply = () => PostSetup.CreateVolume(new MenuCommand(null)),
            };
            yield return AgesSetupKit.DefaultAsset("AgesPostQualityAsset", "Post", "post quality");
        }
    }
}
