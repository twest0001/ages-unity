// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Play-mode half of the camera demo: walks a capsule around a circle, flips the
// camera set's rules and shakes on a schedule, renders at a fixed 30 fps into a
// texture, saves every frame and checks the camera's behaviour from its poses.
using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Cameras.Demo
{
    public sealed class CameraDemoDirector : MonoBehaviour
    {
        public AgesCameraBrain brain;
        public AgesCameraSubject subject;
        public AgesCameraSet set;
        public Transform walker;
        public GameObject blast;
        public string output;

        public static Action<int> Finished;

        public const float Radius = 7f, Speed = 4.5f, Total = 30f, WideOn = 9f, WideOff = 15f, BlastAt = 20f, RumbleAt = 25f;
        const int Width = 1920, Height = 1080, Fps = 30, Warmup = 12;

        int _frame = -Warmup, _failures, _events;
        readonly List<float> _dist = new List<float>(), _fov = new List<float>();
        readonly List<bool> _blocked = new List<bool>();
        RenderTexture _target;
        Texture2D _pixels;
        bool _blasted, _rumbled;
        int _frames, _lastCaptured = -1000, _updates;

        void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS camera.demo.{name} | {detail}");
            else { _failures++; Debug.Log($"AGES-FAIL camera.demo.{name} | {detail}"); }
        }

        float Time30 => Mathf.Max(0, _frame) / (float)Fps;

        IEnumerator Start()
        {
            Application.runInBackground = true;
            Debug.Log("AGES-INFO camera.demo start, playing " + Application.isPlaying);
            Time.captureFramerate = Fps;
            var cam = brain.Camera;
            _target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
            cam.targetTexture = _target;
            _pixels = new Texture2D(Width, Height, TextureFormat.RGB24, false);
            brain.CameraEvent += _ => _events++;
            Directory.CreateDirectory(output + "/video");
            Place(0f);
            _frames = Mathf.RoundToInt(Total * Fps);
            RenderPipelineManager.endContextRendering += OnRendered;
            while (_frame < _frames) yield return null;
            RenderPipelineManager.endContextRendering -= OnRendered;
            try { Verify(); }
            catch (Exception e) { Check("verify", false, e.ToString()); }
            cam.targetTexture = null;
            Time.captureFramerate = 0;
            Debug.Log($"AGES-DONE camera.demo | {_failures} failures");
            File.WriteAllText(output + "/result.txt", _failures.ToString());
            Finished?.Invoke(_failures);
#if UNITY_EDITOR
            UnityEditor.EditorApplication.isPlaying = false;
#endif
        }

        void Place(float t)
        {
            float w = Speed / Radius, a = 0.4f + w * t;
            var p = new Vector3(Mathf.Cos(a) * Radius, 0f, Mathf.Sin(a) * Radius);
            var tangent = new Vector3(-Mathf.Sin(a), 0f, Mathf.Cos(a));
            walker.SetPositionAndRotation(p + Vector3.up * 1f, Quaternion.LookRotation(tangent));
        }

        void OnRendered(ScriptableRenderContext context, List<Camera> cameras)
        {
            if (_frame >= _frames || _lastCaptured == Time.frameCount || !cameras.Contains(brain.Camera)) return;
            _lastCaptured = Time.frameCount;
            try { Capture(brain.Camera); }
            catch (Exception e) { Check("capture", false, e.ToString()); _frame = _frames; }
            _frame++;
            if (_frame % 30 == 0) Debug.Log($"AGES-INFO camera.demo frame {_frame}");
        }

        void Update()
        {
            if (++_updates <= 3 || _updates % 100 == 0) Debug.Log($"AGES-INFO camera.demo update {_updates} frameCount {Time.frameCount}");
            float t = Time30;
            Place(t);
            if (t >= WideOn && !subject.tags.Contains("wide") && t < WideOff) subject.tags.Add("wide");
            if (t >= WideOff) subject.tags.Remove("wide");
            if (t >= BlastAt && !_blasted)
            {
                _blasted = true;
                blast.transform.position = walker.position + walker.right * 3f + Vector3.down * 0.5f;
                blast.SetActive(true); // the source plays once, when it is created
            }
            if (t >= RumbleAt && !_rumbled)
            {
                _rumbled = true;
                brain.StartShake(set, "Rumble", 1f);
            }
        }

        void Capture(Camera cam)
        {
            if (_frame < 0) return;
            _dist.Add(Vector3.Distance(cam.transform.position, subject.PivotPosition));
            _fov.Add(cam.fieldOfView);
            _blocked.Add(Physics.Linecast(subject.PivotPosition, cam.transform.position));
            RenderTexture.active = _target;
            _pixels.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            RenderTexture.active = null;
            File.WriteAllBytes($"{output}/video/frame_{_frame:D5}.png", _pixels.EncodeToPNG());
        }

        float Median(int from, int to)
        {
            var part = _dist.GetRange(from * Fps, (to - from) * Fps);
            part.Sort();
            return part[part.Count / 2];
        }

        void Verify()
        {
            Debug.Log($"AGES-INFO camera.demo brains {AgesCameraWorld.Brains.Count}, rigs in set {(set.rigs == null ? -1 : set.rigs.Count)}");
            Check("pose_valid", (brain.Pose.flags & AgesCameraH.AGES_CAMERA_POSE_VALID) != 0, $"flags {brain.Pose.flags}");
            float follow = Median(2, 8);
            Check("follow_distance", follow > 3.5f && follow < 7.5f, $"median {follow:0.00} m from the pivot (boom 4.5 m back plus lag from the damping)");

            float minFollow = float.MaxValue;
            for (int f = 2 * Fps; f < (int)WideOn * Fps; f++) minFollow = Mathf.Min(minFollow, _dist[f]);
            int blocked = _blocked.FindAll(b => b).Count;
            Check("collision_push", blocked <= _blocked.Count / 50, $"{blocked} of {_blocked.Count} frames had geometry between pivot and camera; closest {minFollow:0.00} m, median {follow:0.00} m");

            float wide = Median(12, 15);
            Check("wide_rig", wide > follow + 2f, $"median {wide:0.00} m after the rig switch (was {follow:0.00} m)");
            float fovFollow = _fov[6 * Fps], fovWide = _fov[14 * Fps];
            Check("lens_blend", fovWide > fovFollow + 8f, $"field of view {fovFollow:0.0} deg then {fovWide:0.0} deg");
            float back = Median(18, 20);
            Check("back_to_follow", Mathf.Abs(back - follow) < 1.2f, $"median {back:0.00} m after the wide rig ended");

            float fovBase = _fov[19 * Fps + 15], maxDev = 0f;
            for (int f = (int)BlastAt * Fps; f < (int)(BlastAt + 1.5f) * Fps; f++) maxDev = Mathf.Max(maxDev, Mathf.Abs(_fov[f] - fovBase));
            Check("source_shake", maxDev > 0.4f, $"field of view moves {maxDev:0.00} deg in the 1.5 s after the blast (rest {fovBase:0.0})");
            float calm = 0f;
            for (int f = 22 * Fps; f < 24 * Fps; f++) calm = Mathf.Max(calm, Mathf.Abs(_fov[f] - _fov[22 * Fps]));
            Check("shake_ends", calm < 0.15f, $"field of view varies {calm:0.00} deg between 22 s and 24 s");
            Check("events", _events > 0, $"{_events} camera events (rig changes, cuts)");
        }
    }
}
