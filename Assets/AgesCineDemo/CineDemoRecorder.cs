// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
//
// Play-mode half of the cinematics demo: renders the sequence frame by frame at a fixed
// frame rate, checks what the sequence did to the scene and saves the frames as PNG.
using System;
using System.IO;
using Ages.Cine;
using UnityEngine;

namespace Ages.Cine.Demo
{
    public sealed class CineDemoRecorder : MonoBehaviour
    {
        public CinematicPlayer player;
        public GameObject hero, pillar, beacon;
        public Camera wide, close;
        public Light lamp;
        public string output;
        public int width = 1920, height = 1080, fps = 30;
        public float seconds = 26f;

        int _events, _failures;
        float _beaconUntil;
        RenderTexture _target;

        void Check(string name, bool ok, string detail)
        {
            if (ok) Debug.Log($"AGES-PASS cine.demo.{name} | {detail}");
            else { _failures++; Debug.LogError($"AGES-FAIL cine.demo.{name} | {detail}"); }
        }

        int _frame;
        Texture2D _pixels;
        bool _finished;

        void Start()
        {
            Time.captureFramerate = fps;
            _target = new RenderTexture(width, height, 24, RenderTextureFormat.ARGB32);
            _pixels = new Texture2D(width, height, TextureFormat.RGB24, false);
            Directory.CreateDirectory(output);
            player.eventFired.AddListener((n, i, f) => { _events++; _beaconUntil = Time.time + 0.5f; });
            Debug.Log($"AGES-INFO cine.demo recorder started, {SystemInfo.graphicsDeviceName}");
        }

        void Update()
        {
            if (beacon) beacon.transform.localScale = Vector3.one * (Time.time < _beaconUntil ? 1.6f : 1f);
            if (_finished) return;
            int frames = Mathf.RoundToInt(seconds * fps);
            if (_frame < frames)
            {
                // The cinematic world advanced the sequence in the last LateUpdate; draw that state.
                var cam = wide.enabled ? wide : close;
                var request = new UnityEngine.Rendering.RenderPipeline.StandardRequest { destination = _target };
                UnityEngine.Rendering.RenderPipeline.SubmitRenderRequest(cam, request);
                var previous = RenderTexture.active;
                RenderTexture.active = _target;
                _pixels.ReadPixels(new Rect(0, 0, width, height), 0, 0);
                RenderTexture.active = previous;
                File.WriteAllBytes($"{output}/frame_{_frame:D5}.png", _pixels.EncodeToPNG());
                Verify(_frame, _frame / (float)fps);
                if (_frame % 90 == 0) Debug.Log($"AGES-INFO cine.demo frame {_frame}/{frames}");
                _frame++;
                return;
            }
            _finished = true;
            Finish(frames);
        }

        void Finish(int frames)
        {
            Check("events", _events == 3, $"{_events} events fired");
            Check("frames", Directory.GetFiles(output, "frame_*.png").Length == frames, $"{frames} frames of {width}x{height}");
            File.WriteAllText(output + "/failures.txt", _failures.ToString());
            Debug.Log($"AGES-DONE cine.demo.record | {_failures} failures");
#if UNITY_EDITOR
            // Leave the player running so the debugger window capture shows it, then hand over.
            UnityEditor.SessionState.SetInt("Ages.Cine.Demo.Failures", _failures);
            UnityEditor.EditorApplication.update += CaptureOrExit;
#endif
        }

        void Verify(int f, float t)
        {
            try
            {
                    var p = hero.transform.position;
                    if (f == 75) // 2.5 s: halfway along the first leg
                        Check("transform_path", Mathf.Abs(p.x) < 1.5f && Mathf.Abs(p.z + 3f) < 1f, $"hero at {p}");
                    if (f == 150) Check("activation_off", !pillar.activeSelf, "pillar hidden before 6 s");
                    if (f == 240) Check("activation_on", pillar.activeSelf, "pillar shown after 6 s");
                    if (f == 150) Check("camera_wide", wide.enabled && !close.enabled, $"wide {wide.enabled}, close {close.enabled}");
                    if (f == 420) Check("camera_cut_close", close.enabled && !wide.enabled, $"wide {wide.enabled}, close {close.enabled}");
                    if (f == 690) Check("camera_cut_back", wide.enabled && !close.enabled, $"wide {wide.enabled}, close {close.enabled}");
                    if (f == 390) Check("rotation", Mathf.Abs(Mathf.DeltaAngle(hero.transform.eulerAngles.y, 360f * 13f / 13f)) < 15f,
                                        $"hero yaw {hero.transform.eulerAngles.y:0}");
                    if (f == 108) Check("property_float", lamp.intensity > 3f, $"lamp intensity {lamp.intensity:0.0} at {t:0.0} s");
            }
            catch (Exception e) { Check("verify_" + f, false, e.Message); }
        }

#if UNITY_EDITOR
        static void CaptureOrExit()
        {
            UnityEditor.EditorApplication.update -= CaptureOrExit;
            var type = Type.GetType("Ages.Cine.Demo.Editor.CineDemoHandOff, Ages.Cine.Demo.Editor");
            type?.GetMethod("Finish")?.Invoke(null, null);
        }
#endif
    }
}
