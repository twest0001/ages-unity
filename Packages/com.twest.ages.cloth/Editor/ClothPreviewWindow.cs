// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Cloth.EditorTools
{
    /// <summary>Edit-mode simulation of the scene's cloths in the SceneView.</summary>
    public sealed class ClothPreviewWindow : AgesWindow
    {
        ClothScheduler _scheduler;
        AnimationClip _clip;
        GameObject _animated;
        bool _running, _selectionOnly;
        float _time;
        Label _state;

        [MenuItem("Window/AGES/Cloth/Preview")]
        [AgesTool(ClothSystem.Package, "Live Preview", Description = "Simulate cloth in the Scene view without play mode", Order = 3)]
        public static void Open() => GetWindow<ClothPreviewWindow>("Cloth Preview");

        protected override string SystemName => ClothSystem.Name;
        protected override string SystemPackage => ClothSystem.Package;
        protected override string DocsUrl => "Packages/com.twest.ages.cloth/Documentation~/index.md";

        void OnEnable()
        {
            EditorApplication.update += Step;
            EditorApplication.playModeStateChanged += PlayModeChanged;
        }

        void OnDisable()
        {
            EditorApplication.update -= Step;
            EditorApplication.playModeStateChanged -= PlayModeChanged;
            Stop();
        }

        void PlayModeChanged(PlayModeStateChange change) => Stop();

        protected override void BuildContent(VisualElement content)
        {
            var selection = new Toggle("Selected cloths only") { value = _selectionOnly };
            selection.RegisterValueChangedCallback(e =>
            {
                _selectionOnly = e.newValue;
                Stop();
            });
            content.Add(selection);
            var animated = new ObjectField("Animated object") { objectType = typeof(GameObject), value = _animated };
            animated.RegisterValueChangedCallback(e => _animated = e.newValue as GameObject);
            content.Add(animated);
            var clip = new ObjectField("Animation clip") { objectType = typeof(AnimationClip), value = _clip };
            clip.RegisterValueChangedCallback(e => _clip = e.newValue as AnimationClip);
            content.Add(clip);

            var row = new VisualElement();
            row.AddToClassList("ages-row");
            row.Add(new Button(Play) { text = "Play" });
            row.Add(new Button(() => _running = false) { text = "Pause" });
            row.Add(new Button(Restart) { text = "Reset" });
            row.Add(new Button(Stop) { text = "Stop" });
            content.Add(row);
            _state = new Label("Stopped");
            content.Add(_state);
        }

        void Play()
        {
            if (EditorApplication.isPlayingOrWillChangePlaymode) return;
            if (_scheduler == null)
            {
                _scheduler = new ClothScheduler();
                foreach (var cloth in Cloths()) _scheduler.Add(cloth);
                _time = 0;
            }
            _running = true;
        }

        IEnumerable<AgesCloth> Cloths()
        {
            if (!_selectionOnly) return FindObjectsByType<AgesCloth>();
            var list = new List<AgesCloth>();
            foreach (var go in Selection.gameObjects) list.AddRange(go.GetComponentsInChildren<AgesCloth>());
            return list;
        }

        void Restart()
        {
            _time = 0;
            foreach (var cloth in Cloths()) cloth.Reset();
        }

        void Stop()
        {
            _running = false;
            _scheduler?.Dispose(); // restores the skinned renderers
            _scheduler = null;
            if (AnimationMode.InAnimationMode()) AnimationMode.StopAnimationMode();
            if (_state != null) _state.text = "Stopped";
            SceneView.RepaintAll();
        }

        void Step()
        {
            if (!_running || _scheduler == null) return;
            const float dt = 1f / 60f;
            _time += dt;
            if (_clip && _animated)
            {
                if (!AnimationMode.InAnimationMode()) AnimationMode.StartAnimationMode();
                AnimationMode.BeginSampling();
                AnimationMode.SampleAnimationClip(_animated, _clip, _clip.length > 0 ? _time % _clip.length : 0);
                AnimationMode.EndSampling();
            }
            _scheduler.Tick(dt, _time);
            _scheduler.Finish();
            _state.text = $"{_scheduler.ClothCount} cloths, {_time:0.0} s";
            EditorApplication.QueuePlayerLoopUpdate();
            SceneView.RepaintAll();
        }
    }
}
