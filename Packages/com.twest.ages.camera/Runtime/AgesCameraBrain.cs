// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Cameras
{
    /// <summary>One camera view: owns it in the library and applies its pose to the Camera.</summary>
    [RequireComponent(typeof(Camera))]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Camera/Camera Brain")]
    [UnityEngine.Icon("Packages/com.twest.ages.camera/Editor/Icons/AgesCameraComponent.png")]
    public sealed class AgesCameraBrain : MonoBehaviour
    {
        [Tooltip("Seeds random shake offsets")] public uint seed = 1;

        public Camera Camera { get; private set; }
        public AgesCameraPose Pose { get; internal set; }
        internal AgesCameraView View;
        internal bool CutPending = true;

        /// <summary>The view jumped: reset temporal effects here.</summary>
        public event Action Cut;
        public event Action<AgesCameraEvent> CameraEvent;

        void OnEnable() { Camera = GetComponent<Camera>(); CutPending = true; AgesCameraWorld.Add(this); }
        void OnDisable() => AgesCameraWorld.Remove(this);

        /// <summary>Do not damp or blend across the next frame (e.g. after a teleport).</summary>
        public void RequestCut() => CutPending = true;

        public void ActivateRig(AgesCameraSubject subject, string rig) => AgesCameraWorld.ActivateRig(this, subject, rig);
        public void DeactivateRig() => AgesCameraWorld.DeactivateRig(this);

        public void SetFloat(string name, float v) => AgesCameraWorld.Write(this, null, name, AgesCameraH.AGES_CAMERA_VAR_FLOAT, new Vector4(v, 0));
        public void SetBool(string name, bool v) => AgesCameraWorld.Write(this, null, name, AgesCameraH.AGES_CAMERA_VAR_BOOL, new Vector4(v ? 1 : 0, 0));
        public void SetVector2(string name, Vector2 v) => AgesCameraWorld.Write(this, null, name, AgesCameraH.AGES_CAMERA_VAR_VEC2, v);
        public void SetVector3(string name, Vector3 v) => AgesCameraWorld.Write(this, null, name, AgesCameraH.AGES_CAMERA_VAR_VEC3, v);

        /// <summary>x = yaw, y = pitch, z = roll, in degrees.</summary>
        public void SetControlRotation(Vector3 degrees) => AgesCameraWorld.SetControlRotation(this, degrees * Mathf.Deg2Rad);

        public AgesCameraShake StartShake(AgesCameraSet set, string shake, float scale = 1f) => AgesCameraWorld.StartShake(this, set, shake, scale);
        public void StopShake(AgesCameraShake shake, bool immediately = false) => AgesCameraWorld.StopShake(shake, immediately);

        internal void RaiseEvent(in AgesCameraEvent e) => CameraEvent?.Invoke(e);

        internal void Apply(in AgesCameraPose pose)
        {
            Pose = pose;
            if ((pose.flags & AgesCameraH.AGES_CAMERA_POSE_VALID) == 0) return;
            transform.SetPositionAndRotation(
                new Vector3(pose.position.x, pose.position.y, pose.position.z),
                new Quaternion(pose.rotation.x, pose.rotation.y, pose.rotation.z, pose.rotation.w));
            var cam = Camera;
            cam.orthographic = (pose.flags & AgesCameraH.AGES_CAMERA_POSE_ORTHOGRAPHIC) != 0;
            if (cam.orthographic) cam.orthographicSize = pose.ortho_width * 0.5f / Mathf.Max(cam.aspect, 1e-4f);
            if (pose.near_clip > 0) cam.nearClipPlane = pose.near_clip;
            if (pose.far_clip > pose.near_clip) cam.farClipPlane = pose.far_clip;
            bool physical = (pose.flags & AgesCameraH.AGES_CAMERA_POSE_PHYSICAL) != 0;
            cam.usePhysicalProperties = physical;
            if (physical)
            {
                cam.sensorSize = new Vector2(pose.sensor_width_mm, pose.sensor_height_mm);
                cam.focalLength = pose.focal_length_mm;
                cam.aperture = pose.aperture;
                cam.focusDistance = pose.focus_distance;
                if (pose.shutter_speed > 0) cam.shutterSpeed = 1f / pose.shutter_speed; // Unity: seconds
                if (pose.iso > 0) cam.iso = Mathf.RoundToInt(pose.iso);
            }
            else cam.fieldOfView = pose.fov_y * Mathf.Rad2Deg;
            if ((pose.flags & AgesCameraH.AGES_CAMERA_POSE_CUT) != 0) Cut?.Invoke();
        }
    }
}
