// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.SceneManagement;
#if UNITY_EDITOR
using UnityEditor.SceneManagement;
#endif

namespace Ages.Stream
{
    static class SceneUnloading
    {
        /// <summary>Removes a loaded scene in whatever way the current mode allows.</summary>
        public static AsyncOperation Close(Scene scene)
        {
#if UNITY_EDITOR
            if (!Application.isPlaying)
            {
                EditorSceneManager.CloseScene(scene, true);
                return null;
            }
#endif
            return SceneManager.UnloadSceneAsync(scene);
        }
    }

    /// <summary>
    /// Cells as additive scenes, loaded by path. Players need them in Build
    /// Settings; the editor does not. Outside Play Mode loads are synchronous
    /// (OpenScene), which is what the manual Tick path uses.
    /// </summary>
    public sealed class SceneCellLoader : CellLoaderBase
    {
        // Lost on a script reload; the operations themselves finish regardless, and
        // PollLoad / PollUnload then go by what the scene manager says.
        readonly Dictionary<int, AsyncOperation> _ops = new Dictionary<int, AsyncOperation>();

        public SceneCellLoader(IReadOnlyList<CellEntry> cells, CellLoaderState state = null) : base(cells, state) { }

        protected override bool HasContent(CellEntry entry) => !string.IsNullOrEmpty(entry.scenePath);

        static bool Exists(string path)
        {
#if UNITY_EDITOR
            return UnityEditor.AssetDatabase.LoadAssetAtPath<UnityEditor.SceneAsset>(path) != null;
#else
            return SceneUtility.GetBuildIndexByScenePath(path) >= 0;
#endif
        }

        protected override bool BeginLoad(int cell, CellEntry entry)
        {
            _ops.Remove(cell);
            var existing = SceneManager.GetSceneByPath(entry.scenePath);
            if (existing.IsValid()) return true; // already open: PollLoad picks it up
            if (!Exists(entry.scenePath))
            {
                Debug.LogWarning($"[ages stream] cell {cell}: no scene at '{entry.scenePath}'" +
                                 (Application.isEditor ? "" : " in Build Settings"));
                return false;
            }
#if UNITY_EDITOR
            if (!Application.isPlaying)
                return EditorSceneManager.OpenScene(entry.scenePath, OpenSceneMode.Additive).IsValid();
            var op = EditorSceneManager.LoadSceneAsyncInPlayMode(entry.scenePath, new LoadSceneParameters(LoadSceneMode.Additive));
#else
            var op = SceneManager.LoadSceneAsync(entry.scenePath, LoadSceneMode.Additive);
#endif
            if (op == null) return false;
            op.priority = LoadPriority;
            _ops[cell] = op;
            return true;
        }

        protected override bool PollLoad(int cell, CellEntry entry, out Scene scene)
        {
            scene = default;
            if (_ops.TryGetValue(cell, out var op) && !op.isDone) return false;
            scene = SceneManager.GetSceneByPath(entry.scenePath);
            if (scene.IsValid() && !scene.isLoaded) return false; // still on its way
            _ops.Remove(cell);
            return true;
        }

        protected override bool BeginUnload(int cell, CellEntry entry, GameObject root)
        {
            _ops.Remove(cell);
            var scene = root.scene;
            var op = SceneUnloading.Close(scene);
            if (op != null) _ops[cell] = op;
            return op != null || !Application.isPlaying;
        }

        protected override bool PollUnload(int cell, GameObject root)
        {
            if (_ops.TryGetValue(cell, out var op) && !op.isDone) return false;
            if (root != null && root.scene.isLoaded && !_ops.ContainsKey(cell)) return false;
            _ops.Remove(cell);
            return true;
        }

        protected override void Abandon(int cell, CellEntry entry)
        {
            if (!_ops.TryGetValue(cell, out var op) || entry == null) return;
            string path = entry.scenePath;
            op.completed += _ =>
            {
                var scene = SceneManager.GetSceneByPath(path);
                if (scene.isLoaded) SceneUnloading.Close(scene);
            };
        }
    }
}
