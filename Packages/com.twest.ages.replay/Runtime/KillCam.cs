// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>
    /// Replays the last seconds from a recorder that keeps a window in memory, with its
    /// own proxies and camera, then returns to the live view.
    /// </summary>
    [AddComponentMenu("AGES/Replay/Kill Cam")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayPlayer.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class KillCam : MonoBehaviour
    {
        [Tooltip("A recorder with ring seconds (storage Memory Ring, or File with a ring).")]
        public ReplayRecorder recorder;
        [Tooltip("Catalog that maps recorded objects to the proxy prefabs shown during playback.")]
        public ReplayProxyCatalog catalog;
        [Tooltip("The camera that shows the kill. Disabled while not showing.")]
        public Camera killCamera;
        [Tooltip("The game camera, disabled while showing.")]
        public Camera liveCamera;
        [Tooltip("Renderers under these are hidden while the kill is shown.")]
        public List<GameObject> hideWhileShowing = new List<GameObject>();
        [Tooltip("Seconds before the kill to start from."), Min(0.5f)]
        public float seconds = 5f;
        [Tooltip("Seconds after the kill to keep showing."), Min(0f)]
        public float tail = 1f;
        [Range(0.1f, 2f)]
        [Tooltip("Playback speed of the kill replay; 1 is real time, lower is slow motion.")]
        public float speed = 0.75f;
        [Tooltip("Position of the kill camera relative to the victim, in meters.")]
        public Vector3 cameraOffset = new Vector3(1.5f, 2.2f, -4f);

        public bool IsShowing { get; private set; }
        public ReplayPlayer Player { get; private set; }
        /// <summary>Playhead times of the current (or last) kill-cam.</summary>
        public double ShowFrom { get; private set; }
        public double ShowUntil { get; private set; }

        public event Action Started;
        public event Action Ended;

        ulong _victim, _killer;
        readonly List<Renderer> _hidden = new List<Renderer>();

        void Awake()
        {
            var go = new GameObject("Kill cam player");
            go.transform.SetParent(transform, false);
            go.SetActive(false);
            Player = go.AddComponent<ReplayPlayer>();
            go.SetActive(true);
            if (killCamera != null) killCamera.enabled = false;
        }

        /// <summary>Shows the kill of <paramref name="victimKey"/> from behind <paramref name="killerKey"/> (0: none).</summary>
        public void Show(ulong victimKey, ulong killerKey = 0) => Show(victimKey, seconds, killerKey);

        /// <summary>The same, starting <paramref name="secondsBefore"/> seconds before now.</summary>
        public void Show(ulong victimKey, float secondsBefore, ulong killerKey = 0)
        {
            if (recorder == null || !recorder.IsRecording)
            {
                Debug.LogWarning("[ages:replay] the kill cam needs a recording recorder", this);
                return;
            }
            Hide();
            _victim = victimKey;
            _killer = killerKey;
            double now = recorder.Time;
            ShowUntil = now + tail;
            Player.catalog = catalog;
            Player.Open(recorder);
            ShowFrom = Math.Max(Player.StartTime, now - secondsBefore);
            Player.Seek(ShowFrom);
            Player.Speed = speed;
            Player.Play();
            foreach (var root in hideWhileShowing)
            {
                if (root == null) continue;
                foreach (var r in root.GetComponentsInChildren<Renderer>())
                    if (r.enabled)
                    {
                        r.enabled = false;
                        _hidden.Add(r);
                    }
            }
            if (liveCamera != null) liveCamera.enabled = false;
            if (killCamera != null) killCamera.enabled = true;
            IsShowing = true;
            Aim(1f);
            Started?.Invoke();
        }

        /// <summary>Back to the live view.</summary>
        public void Hide()
        {
            if (!IsShowing) return;
            IsShowing = false;
            Player.Close();
            foreach (var r in _hidden)
                if (r != null) r.enabled = true;
            _hidden.Clear();
            if (killCamera != null) killCamera.enabled = false;
            if (liveCamera != null) liveCamera.enabled = true;
            Ended?.Invoke();
        }

        void LateUpdate()
        {
            if (!IsShowing) return;
            // Hide objects that were spawned since the kill cam started, too.
            foreach (var root in hideWhileShowing)
            {
                if (root == null) continue;
                foreach (var r in root.GetComponentsInChildren<Renderer>())
                    if (r.enabled)
                    {
                        r.enabled = false;
                        _hidden.Add(r);
                    }
            }
            Aim(1f - Mathf.Exp(-6f * Time.deltaTime));
            if (!recorder.IsRecording || Player.Time >= ShowUntil || Player.State == ReplayPlaybackState.Failed) Hide();
        }

        void Aim(float blend)
        {
            if (killCamera == null) return;
            if (!Player.TryGetProxy(_victim, out var victim)) return;
            Vector3 look = victim.transform.position + Vector3.up;
            Vector3 from, forward;
            if (_killer != 0 && Player.TryGetProxy(_killer, out var killer))
            {
                forward = Vector3.ProjectOnPlane(victim.transform.position - killer.transform.position, Vector3.up);
                from = killer.transform.position;
            }
            else
            {
                forward = victim.transform.forward;
                from = victim.transform.position;
            }
            if (forward.sqrMagnitude < 1e-4f) forward = Vector3.forward;
            var position = from + Quaternion.LookRotation(forward.normalized) * cameraOffset;
            var rotation = Quaternion.LookRotation(look - position);
            var t = killCamera.transform;
            t.SetPositionAndRotation(Vector3.Lerp(t.position, position, blend), Quaternion.Slerp(t.rotation, rotation, blend));
        }

        void OnDisable() => Hide();
    }
}
