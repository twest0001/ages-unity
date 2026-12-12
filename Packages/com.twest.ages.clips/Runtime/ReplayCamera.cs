// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.InputSystem;

namespace Ages.Clips
{
    public enum ReplayCameraMode { Off, Free, Follow }

    /// <summary>
    /// A camera for watching a replay or the live game from outside the player: a free-flying camera or a camera that follows an object.
    /// With AGES Replay installed it also shows play, pause, speed and a time bar for the running replay.
    /// </summary>
    [AddComponentMenu("AGES/Clips/Replay Camera")]
    [DisallowMultipleComponent]
    [Icon("Packages/com.twest.ages.clips/Editor/Icons/ReplayCamera.png")]
    [HelpURL("https://github.com/twest0001/UnrealSystems2Unity/blob/main/Packages/com.twest.ages.clips/Documentation~/index.md")]
    public sealed class ReplayCamera : MonoBehaviour
    {
        [Tooltip("The camera that is used while the replay camera is on. Empty creates one on this object.")]
        public Camera cameraToUse;

        [Tooltip("Objects the camera can follow. Tab switches between them. With AGES Replay installed the objects of the running replay are added.")]
        public List<Transform> subjects = new List<Transform>();

        [Tooltip("Key that turns the replay camera on and off.")]
        public Key toggleKey = Key.F10;

        [Tooltip("Key that switches between free and follow mode.")]
        public Key modeKey = Key.Tab;

        [Tooltip("Free camera speed in meters per second. Shift is four times faster, mouse wheel changes it.")]
        [Min(0.1f)] public float freeSpeed = 8f;

        [Tooltip("Mouse look sensitivity in degrees per pixel.")]
        [Min(0.01f)] public float lookSensitivity = 0.12f;

        [Tooltip("Distance behind the followed object in meters. The mouse wheel changes it in follow mode.")]
        [Min(0.5f)] public float followDistance = 6f;

        [Tooltip("Height above the followed object in meters.")]
        public float followHeight = 2f;

        [Tooltip("Seconds the follow camera takes to catch up.")]
        [Range(0.01f, 1f)] public float followSmoothing = 0.12f;

        [Tooltip("Hide the mouse and look around only while the right mouse button is held.")]
        public bool lookWithRightButton = true;

        [Tooltip("Show the on-screen help and, with AGES Replay, the transport bar.")]
        public bool showHelp = true;

        public ReplayCameraMode Mode { get; private set; }
        public Transform Current { get; private set; }
        public IReplayTransport Transport { get; private set; }

        Camera _cam;
        bool _ownsCamera;
        Camera[] _disabled;
        float _yaw, _pitch;
        Vector3 _vel;
        int _subjectIndex;

        void Awake()
        {
            _cam = cameraToUse != null ? cameraToUse : GetComponent<Camera>();
            if (_cam == null) { _cam = gameObject.AddComponent<Camera>(); _ownsCamera = true; }
            _cam.enabled = false;
        }

        void OnDestroy() { if (Mode != ReplayCameraMode.Off) SetMode(ReplayCameraMode.Off); }

        /// <summary>Turns the camera on (free, or following <paramref name="target"/> when one is given) or off.</summary>
        public void SetMode(ReplayCameraMode mode, Transform target = null)
        {
            if (mode == Mode && target == null) return;
            if (Mode == ReplayCameraMode.Off && mode != ReplayCameraMode.Off)
            {
                _disabled = Camera.allCameras.Where(c => c != _cam && c.enabled && c.targetTexture == null).ToArray();
                foreach (var c in _disabled) c.enabled = false;
                var main = _disabled.FirstOrDefault();
                if (main != null) { transform.SetPositionAndRotation(main.transform.position, main.transform.rotation); _cam.fieldOfView = main.fieldOfView; _cam.nearClipPlane = main.nearClipPlane; _cam.farClipPlane = main.farClipPlane; }
                var e = transform.eulerAngles; _yaw = e.y; _pitch = e.x > 180f ? e.x - 360f : e.x;
                _cam.enabled = true;
            }
            else if (mode == ReplayCameraMode.Off)
            {
                _cam.enabled = false;
                if (_disabled != null) foreach (var c in _disabled) if (c != null) c.enabled = true;
                _disabled = null;
                Cursor.lockState = CursorLockMode.None;
            }
            Mode = mode;
            if (target != null) Current = target;
            if (mode == ReplayCameraMode.Follow && Current == null) Current = Subjects().FirstOrDefault();
            if (mode == ReplayCameraMode.Follow && Current == null) Mode = ReplayCameraMode.Free;
        }

        public IEnumerable<Transform> Subjects()
        {
            foreach (var s in subjects) if (s != null) yield return s;
            if (Transport == null) Transport = ReplayTransports.Find();
            if (Transport != null) foreach (var s in Transport.Subjects) if (s != null) yield return s;
        }

        void Update()
        {
            var kb = Keyboard.current;
            if (kb == null) return;
            if (Transport == null || !Transport.Available) Transport = ReplayTransports.Find();
            if (toggleKey != Key.None && kb[toggleKey].wasPressedThisFrame)
                SetMode(Mode == ReplayCameraMode.Off ? ReplayCameraMode.Free : ReplayCameraMode.Off);
            if (Mode == ReplayCameraMode.Off) return;

            if (kb[modeKey].wasPressedThisFrame)
            {
                var list = Subjects().ToList();
                if (Mode == ReplayCameraMode.Free && list.Count > 0) { Current = list[Mathf.Clamp(_subjectIndex, 0, list.Count - 1)]; Mode = ReplayCameraMode.Follow; }
                else if (Mode == ReplayCameraMode.Follow)
                {
                    _subjectIndex++;
                    if (list.Count > 0 && _subjectIndex < list.Count) Current = list[_subjectIndex];
                    else { _subjectIndex = 0; Mode = ReplayCameraMode.Free; }
                }
            }

            var mouse = Mouse.current;
            float dt = Time.unscaledDeltaTime;
            bool look = mouse != null && (!lookWithRightButton || mouse.rightButton.isPressed);
            Cursor.lockState = look && lookWithRightButton ? CursorLockMode.Locked : CursorLockMode.None;
            if (look)
            {
                var d = mouse.delta.ReadValue();
                _yaw += d.x * lookSensitivity;
                _pitch = Mathf.Clamp(_pitch - d.y * lookSensitivity, -89f, 89f);
            }
            float wheel = mouse != null ? mouse.scroll.ReadValue().y : 0f;

            if (Mode == ReplayCameraMode.Free)
            {
                if (wheel != 0f) freeSpeed = Mathf.Clamp(freeSpeed * (1f + Mathf.Sign(wheel) * 0.15f), 0.5f, 400f);
                transform.rotation = Quaternion.Euler(_pitch, _yaw, 0f);
                var move = new Vector3(Axis(kb, Key.D, Key.A), Axis(kb, Key.E, Key.Q), Axis(kb, Key.W, Key.S));
                float speed = freeSpeed * (kb.shiftKey.isPressed ? 4f : 1f);
                var target = transform.TransformDirection(move.normalized) * speed;
                _vel = Vector3.Lerp(_vel, target, 1f - Mathf.Exp(-12f * dt));
                transform.position += _vel * dt;
            }
            else if (Current != null)
            {
                if (wheel != 0f) followDistance = Mathf.Clamp(followDistance * (1f - Mathf.Sign(wheel) * 0.1f), 1f, 80f);
                var rot = Quaternion.Euler(_pitch, _yaw, 0f);
                var focus = Current.position + Vector3.up * followHeight * 0.5f;
                var want = focus - rot * Vector3.forward * followDistance + Vector3.up * followHeight * 0.5f;
                float k = 1f - Mathf.Exp(-dt / followSmoothing);
                transform.position = Vector3.Lerp(transform.position, want, k);
                transform.rotation = Quaternion.Slerp(transform.rotation, Quaternion.LookRotation(focus - transform.position), k);
                if (!look) { var e = transform.eulerAngles; _yaw = e.y; _pitch = e.x > 180f ? e.x - 360f : e.x; }
            }
            else Mode = ReplayCameraMode.Free;

            if (Transport != null && kb[Key.Space].wasPressedThisFrame)
            {
                if (Transport.Playing) Transport.Pause(); else Transport.Play();
            }
            if (Transport != null && kb[Key.Comma].wasPressedThisFrame) Transport.Seek(System.Math.Max(0, Transport.Time - 5));
            if (Transport != null && kb[Key.Period].wasPressedThisFrame) Transport.Seek(System.Math.Min(Transport.Duration, Transport.Time + 5));
        }

        static float Axis(Keyboard kb, Key plus, Key minus) => (kb[plus].isPressed ? 1f : 0f) - (kb[minus].isPressed ? 1f : 0f);

        void OnGUI()
        {
            if (Mode == ReplayCameraMode.Off || !showHelp) return;
            string text = Mode == ReplayCameraMode.Free
                ? "Replay camera: free  |  WASD QE move, right mouse look, wheel speed, Tab follow, " + toggleKey + " exit"
                : "Replay camera: following " + (Current != null ? Current.name : "-") + "  |  right mouse orbit, wheel distance, Tab next, " + toggleKey + " exit";
            GUI.Box(new Rect(10, Screen.height - 34, Mathf.Min(Screen.width - 20, 760), 24), text);
            if (Transport != null)
            {
                var r = new Rect(10, Screen.height - 64, Mathf.Min(Screen.width - 20, 760), 24);
                double dur = System.Math.Max(0.001, Transport.Duration);
                float t = (float)(Transport.Time / dur);
                GUI.Box(r, $"{Transport.Name}: {(Transport.Playing ? "playing" : "paused")}  {Transport.Time:0.0} / {Transport.Duration:0.0} s  |  Space play/pause, , . jump 5 s");
                float nt = GUI.HorizontalSlider(new Rect(r.x, r.y - 14, r.width, 14), t, 0f, 1f);
                if (!Mathf.Approximately(nt, t)) Transport.Seek(nt * dur);
            }
        }
    }
}
