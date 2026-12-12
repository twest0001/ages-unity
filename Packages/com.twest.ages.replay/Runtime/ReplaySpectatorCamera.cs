// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Replay
{
    public enum ReplayCameraMode
    {
        Free,
        Follow,
        FirstPerson,
        Orbit,
    }

    /// <summary>A viewer camera for playback: free flight, follow, first person or orbit of one proxy.</summary>
    [AddComponentMenu("AGES/Replay/Replay Spectator Camera")]
    [RequireComponent(typeof(Camera))]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayPlayer.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class ReplaySpectatorCamera : MonoBehaviour
    {
        [Tooltip("Replay player whose playback this camera watches.")]
        public ReplayPlayer player;
        [Tooltip("How the camera behaves: free flight, follow, first person, or orbit.")]
        public ReplayCameraMode mode = ReplayCameraMode.Follow;
        [Tooltip("The recorded object to watch. 0: the first object of Owner, else the first object.")]
        public ulong targetKey;
        [Tooltip("Watch the object of this owner (client id); -1: use the key.")]
        public int targetOwner = -1;
        [Tooltip("Follow mode: camera position relative to the watched object, in meters.")]
        public Vector3 followOffset = new Vector3(0f, 3f, -6f);
        [Tooltip("First person mode: height of the eye above the object's origin, in meters.")]
        public float eyeHeight = 1.6f;
        [Tooltip("Degrees per second in orbit mode.")]
        public float orbitSpeed = 30f;
        [Tooltip("How quickly the camera catches up; 0: immediately.")]
        public float damping = 8f;
        [Tooltip("When a replay event with this name arrives, watch its object.")]
        public string followEvent = "";
        [Tooltip("Free flight with WASD, Q/E and the right mouse button (legacy input).")]
        public float flySpeed = 8f;

        float _orbit, _yaw, _pitch;
        ReplayPlayer _subscribed;

        public void Follow(ulong key)
        {
            targetKey = key;
            targetOwner = -1;
            if (mode == ReplayCameraMode.Free) mode = ReplayCameraMode.Follow;
        }

        public bool TryGetTarget(out Transform target)
        {
            target = null;
            if (player == null) return false;
            if (targetOwner >= 0)
            {
                ulong best = ulong.MaxValue;
                foreach (var p in player.Proxies)
                    if (p.Owner == targetOwner && p.Key < best)
                    {
                        best = p.Key;
                        target = p.transform;
                    }
                return target != null;
            }
            if (targetKey != 0 && player.TryGetProxy(targetKey, out var proxy))
            {
                target = proxy.transform;
                return true;
            }
            if (targetKey != 0) return false;
            ulong first = ulong.MaxValue;
            foreach (var p in player.Proxies)
                if (p.Key < first)
                {
                    first = p.Key;
                    target = p.transform;
                }
            return target != null;
        }

        void OnEvent(ReplayEventData e)
        {
            if (!string.IsNullOrEmpty(followEvent) && e.NameId == AgesCore.NameId(followEvent) && e.Key != 0 && !e.FastForward)
                Follow(e.Key);
        }

        void OnDisable()
        {
            if (_subscribed != null) _subscribed.ReplayEvent -= OnEvent;
            _subscribed = null;
        }

        void LateUpdate()
        {
            if (_subscribed != player)
            {
                if (_subscribed != null) _subscribed.ReplayEvent -= OnEvent;
                _subscribed = player;
                if (player != null) player.ReplayEvent += OnEvent;
            }
            if (mode == ReplayCameraMode.Free) Fly(Time.unscaledDeltaTime);
            else Apply(Time.deltaTime);
        }

        /// <summary>Places the camera for the current mode and target.</summary>
        public void Apply(float dt)
        {
            if (!TryGetTarget(out var target)) return;
            Vector3 position;
            Quaternion rotation;
            switch (mode)
            {
                case ReplayCameraMode.FirstPerson:
                    position = target.position + Vector3.up * eyeHeight;
                    rotation = target.rotation;
                    break;
                case ReplayCameraMode.Orbit:
                    _orbit += orbitSpeed * dt;
                    position = target.position + Quaternion.Euler(0, _orbit, 0) * followOffset;
                    rotation = Quaternion.LookRotation(target.position + Vector3.up - position);
                    break;
                default:
                    var heading = Quaternion.Euler(0, target.eulerAngles.y, 0);
                    position = target.position + heading * followOffset;
                    rotation = Quaternion.LookRotation(target.position + Vector3.up - position);
                    break;
            }
            float k = damping <= 0 || mode == ReplayCameraMode.FirstPerson ? 1f : 1f - Mathf.Exp(-damping * Mathf.Max(0, dt));
            transform.SetPositionAndRotation(Vector3.Lerp(transform.position, position, k),
                                             Quaternion.Slerp(transform.rotation, rotation, k));
        }

        void Fly(float dt)
        {
#if ENABLE_LEGACY_INPUT_MANAGER
            if (Input.GetMouseButtonDown(1))
            {
                var e = transform.eulerAngles;
                _yaw = e.y;
                _pitch = e.x > 180 ? e.x - 360 : e.x;
            }
            if (Input.GetMouseButton(1))
            {
                _yaw += Input.GetAxisRaw("Mouse X") * 2f;
                _pitch = Mathf.Clamp(_pitch - Input.GetAxisRaw("Mouse Y") * 2f, -89f, 89f);
                transform.rotation = Quaternion.Euler(_pitch, _yaw, 0);
            }
            var move = new Vector3((Input.GetKey(KeyCode.D) ? 1 : 0) - (Input.GetKey(KeyCode.A) ? 1 : 0),
                                   (Input.GetKey(KeyCode.E) ? 1 : 0) - (Input.GetKey(KeyCode.Q) ? 1 : 0),
                                   (Input.GetKey(KeyCode.W) ? 1 : 0) - (Input.GetKey(KeyCode.S) ? 1 : 0));
            transform.Translate(move * (flySpeed * (Input.GetKey(KeyCode.LeftShift) ? 3 : 1) * dt), Space.Self);
#endif
        }
    }
}
