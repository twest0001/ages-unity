// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Cloth.Samples
{
    /// <summary>
    /// Put this on an empty GameObject (with a camera and a light in the scene) and press Play.
    /// Number keys are not needed: the buttons switch between the six samples.
    /// </summary>
    [AddComponentMenu("AGES/Cloth/Samples/Cloth Sample Scene")]
    public sealed class ClothSampleScene : MonoBehaviour
    {
        public ClothSampleKind kind = ClothSampleKind.CapeRun;

        ClothSample _sample;
        float _time;

        void Start() => Show(kind);

        void OnDestroy() => _sample?.Dispose();

        void Show(ClothSampleKind next)
        {
            _sample?.Dispose();
            kind = next;
            _time = 0;
            _sample = ClothSampleBuilder.Build(next);
            var camera = Camera.main;
            if (!camera) return;
            var target = _sample.Expected.center;
            camera.transform.position = target + new Vector3(4, 1.5f, -6);
            camera.transform.LookAt(target);
        }

        void Update()
        {
            _time += Time.deltaTime;
            _sample?.Animate(_time);
        }

        void OnGUI()
        {
            GUILayout.BeginArea(new Rect(10, 10, 260, 420), GUI.skin.box);
            foreach (ClothSampleKind k in System.Enum.GetValues(typeof(ClothSampleKind)))
                if (GUILayout.Button((k == kind ? "> " : "") + k))
                    Show(k);

            var world = AgesClothWorld.Instance;
            bool step = GUILayout.Toggle(world.schedule == ClothSchedule.Step, "Library step (off: Burst jobs)");
            world.schedule = step ? ClothSchedule.Step : ClothSchedule.Jobs;
            var s = world.Scheduler;
            GUILayout.Label($"{s.ClothCount} cloths, {s.VertexCount} vertices");
            GUILayout.Label($"main thread: {s.TickMilliseconds:0.00} + {s.FinishMilliseconds:0.00} ms");
            if (_sample != null && GUILayout.Button("Teleport (keep shape)"))
                foreach (var cloth in _sample.Cloths)
                    cloth.Teleport();
            if (_sample != null && GUILayout.Button("Teleport and reset"))
                foreach (var cloth in _sample.Cloths)
                    cloth.Teleport(true);
#if UNITY_EDITOR
            if (GUILayout.Button("Hot swap the library")) HotSwap.Request(ClothSystem.Name);
#endif
            GUILayout.EndArea();
        }
    }
}
