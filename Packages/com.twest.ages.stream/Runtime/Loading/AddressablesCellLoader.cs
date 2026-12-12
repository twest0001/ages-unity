// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#if AGES_STREAM_ADDRESSABLES
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.AddressableAssets;
using UnityEngine.ResourceManagement.AsyncOperations;
using UnityEngine.ResourceManagement.ResourceProviders;
using UnityEngine.SceneManagement;

namespace Ages.Stream
{
    /// <summary>
    /// Cells as Addressables scenes, loaded by address. Outside Play Mode, and for
    /// scenes whose handle was lost in a script reload, it goes by scene path.
    /// </summary>
    public sealed class AddressablesCellLoader : CellLoaderBase
    {
        readonly Dictionary<int, AsyncOperationHandle<SceneInstance>> _loaded = new Dictionary<int, AsyncOperationHandle<SceneInstance>>();
        readonly Dictionary<int, AsyncOperationHandle<SceneInstance>> _unloading = new Dictionary<int, AsyncOperationHandle<SceneInstance>>();
        readonly Dictionary<int, AsyncOperation> _plain = new Dictionary<int, AsyncOperation>();

        public AddressablesCellLoader(IReadOnlyList<CellEntry> cells, CellLoaderState state = null) : base(cells, state) { }

        protected override bool HasContent(CellEntry entry) => !string.IsNullOrEmpty(entry.address);

        protected override bool BeginLoad(int cell, CellEntry entry)
        {
            if (!Application.isPlaying)
            {
#if UNITY_EDITOR
                return !string.IsNullOrEmpty(entry.scenePath) &&
                       UnityEditor.SceneManagement.EditorSceneManager.OpenScene(
                           entry.scenePath, UnityEditor.SceneManagement.OpenSceneMode.Additive).IsValid();
#else
                return false;
#endif
            }
            var handle = Addressables.LoadSceneAsync(entry.address, LoadSceneMode.Additive, true, LoadPriority);
            if (!handle.IsValid()) return false;
            _loaded[cell] = handle;
            return true;
        }

        protected override bool PollLoad(int cell, CellEntry entry, out Scene scene)
        {
            scene = default;
            if (_loaded.TryGetValue(cell, out var handle))
            {
                if (!handle.IsDone) return false;
                if (handle.Status == AsyncOperationStatus.Succeeded) scene = handle.Result.Scene;
                else
                {
                    Debug.LogWarning($"[ages stream] cell {cell}: address '{entry.address}' failed to load");
                    Addressables.Release(handle);
                    _loaded.Remove(cell);
                }
                return true;
            }
            scene = SceneManager.GetSceneByPath(entry.scenePath);
            return !(scene.IsValid() && !scene.isLoaded);
        }

        protected override bool BeginUnload(int cell, CellEntry entry, GameObject root)
        {
            if (_loaded.TryGetValue(cell, out var handle) && handle.IsValid())
            {
                _loaded.Remove(cell);
                _unloading[cell] = Addressables.UnloadSceneAsync(handle);
                return true;
            }
            var op = SceneUnloading.Close(root.scene);
            if (op != null) _plain[cell] = op;
            return op != null || !Application.isPlaying;
        }

        protected override bool PollUnload(int cell, GameObject root)
        {
            if (_unloading.TryGetValue(cell, out var handle))
            {
                if (handle.IsValid() && !handle.IsDone) return false;
                _unloading.Remove(cell);
                return true;
            }
            if (_plain.TryGetValue(cell, out var op))
            {
                if (!op.isDone) return false;
                _plain.Remove(cell);
                return true;
            }
            return root == null || !root.scene.isLoaded;
        }

        protected override void Abandon(int cell, CellEntry entry)
        {
            if (!_loaded.TryGetValue(cell, out var handle) || !handle.IsValid()) return;
            _loaded.Remove(cell);
            handle.Completed += h =>
            {
                if (h.Status == AsyncOperationStatus.Succeeded) Addressables.UnloadSceneAsync(h);
            };
        }
    }
}
#endif
