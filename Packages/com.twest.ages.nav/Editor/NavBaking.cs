// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Nav.Editor
{
    /// <summary>Edit Mode baking: build the surface's tiles and keep them in a NavData asset.</summary>
    public static class NavBaking
    {
        public static bool Bake(NavSurface surface)
        {
            var world = surface.World;
            if (world == null || world.agentType == null)
            {
                Debug.LogError("[ages nav] the surface needs a NavWorld with an agent type", surface);
                return false;
            }
            bool created = !world.IsCreated;
            // A baked world starts empty: drop the old cooked data before building.
            var previous = world.data;
            if (created) world.data = null;
            try
            {
                world.Create();
                var result = surface.Bake();
                if (result.tiles_built == 0 || result.tiles_failed > 0)
                {
                    Debug.LogError(
                        $"[ages nav] bake: {result.tiles_built} tiles built, {result.tiles_failed} failed; nothing saved", surface);
                    return false;
                }
                world.data = previous;
                Save(world, world.Cook());
                return true;
            }
            finally
            {
                if (world.data == null) world.data = previous;
                if (created && !Application.isPlaying) world.Shutdown();
            }
        }

        static void Save(NavWorld world, byte[] cooked)
        {
            var data = world.data;
            if (data == null)
            {
                data = ScriptableObject.CreateInstance<NavData>();
                string scene = world.gameObject.scene.path;
                string path = Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.ForScenePath(scene, "Navigation"), $"{world.name}-NavData");
                AssetDatabase.CreateAsset(data, path);
                AgesUndo.Record(world, "Bake navigation");
                world.data = data;
                AgesUndo.Changed(world);
            }
            var info = world.Info;
            AgesUndo.Record(data, "Bake navigation");
            data.cooked = cooked;
            data.agentType = world.agentType;
            data.tileCount = (int)info.tile_count;
            data.polygonCount = (int)info.poly_count;
            AgesUndo.Changed(data);
            AssetDatabase.SaveAssetIfDirty(data);
        }
    }
}
