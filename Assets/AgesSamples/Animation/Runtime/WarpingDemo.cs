// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Anim;
using Ages.Motion;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>
    /// First half: the same vault clip with and without motion warping, onto
    /// markers it was not authored for. Second half: walking at an angle, sliding
    /// without orientation warping and planted with it.
    /// </summary>
    public sealed class WarpingDemo : SampleDirector
    {
        public AgesAnimator plain, warped;
        public AgesClip vault, walk;
        public AgesMotionWarping warping;
        public AgesPoseWarping poseWarping;
        public Transform[] boxes;
        public Transform[] markers;
        public TextMesh title;
        public float vaultSeconds = 9f;

        // Box distance, landing distance behind the start, landing heading.
        static readonly Vector3[] Vaults = { new Vector3(1.1f, 2.7f, 0f), new Vector3(0.7f, 1.4f, 25f), new Vector3(1.5f, 3.1f, -25f) };
        Vector3 _plainStart, _warpedStart;
        int _vault;
        bool _walking;

        protected override void OnBegin()
        {
            _plainStart = plain.transform.position;
            _warpedStart = warped.transform.position;
            plain.Join(World);
            warped.Join(World);
            warping.Attach();
            _vault = -1;
            _walking = false;
        }

        public override void Tick(float time, float dt)
        {
            if (time < vaultSeconds) TickVault(time);
            else TickWalk(time - vaultSeconds, dt);
        }

        void TickVault(float time)
        {
            _walking = false;
            int vaultIndex = Mathf.FloorToInt(time / (vaultSeconds / Vaults.Length));
            if (vaultIndex == _vault) return;
            _vault = vaultIndex;
            if (title != null) title.text = "Motion warping: one vault clip, three landing targets";
            var v = Vaults[vaultIndex % Vaults.Length];
            var starts = new[] { _plainStart, _warpedStart };
            for (int i = 0; i < 2; i++)
            {
                boxes[i].gameObject.SetActive(true);
                boxes[i].position = starts[i] + new Vector3(0, 0.2f, v.x);
                markers[i].gameObject.SetActive(true);
                markers[i].position = starts[i] + new Vector3(0, 0.01f, v.y);
                markers[i].rotation = Quaternion.Euler(0, v.z, 0);
            }
            plain.transform.SetPositionAndRotation(_plainStart, Quaternion.identity);
            warped.transform.SetPositionAndRotation(_warpedStart, Quaternion.identity);
            warping.SetTarget("Vault", _warpedStart + new Vector3(0, 0, v.y), Quaternion.Euler(0, v.z, 0));
            plain.rootMotion = AgesRootMotionTarget.Transform;
            plain.Play(vault, blendTime: 0.1f);
            warped.Play(vault, blendTime: 0.1f);
        }

        void TickWalk(float time, float dt)
        {
            if (!_walking)
            {
                _walking = true;
                _vault = -1;
                if (title != null) title.text = "Orientation warping: walking at an angle with one forward walk";
                for (int i = 0; i < 2; i++)
                {
                    boxes[i].gameObject.SetActive(false);
                    markers[i].gameObject.SetActive(false);
                }
                plain.transform.SetPositionAndRotation(_plainStart, Quaternion.identity);
                warped.transform.SetPositionAndRotation(_warpedStart, Quaternion.identity);
                // The unwarped one is moved by hand along the wanted direction, as a game without warping would.
                plain.rootMotion = AgesRootMotionTarget.None;
                plain.Play(walk, blendTime: 0);
                warped.Play(walk, blendTime: 0);
                poseWarping.Attach(World);
            }
            float angle = 55f * Mathf.Sin(time * Mathf.PI * 2f / 6f);
            poseWarping.orientationAngle = angle;
            plain.transform.position += Quaternion.Euler(0, angle, 0) * Vector3.forward * (1.5f * dt);
        }

        public override void AfterStep(float time, float dt)
        {
            var middle = (plain.transform.position + warped.transform.position) * 0.5f;
            var wanted = new Vector3(middle.x, 2.3f, middle.z + 5.5f);
            if (time < vaultSeconds) wanted = new Vector3((_plainStart.x + _warpedStart.x) * 0.5f + 4.5f, 2.6f, _plainStart.z + 5f);
            view.transform.position = wanted;
            var look = time < vaultSeconds
                ? new Vector3((_plainStart.x + _warpedStart.x) * 0.5f, 0.6f, _plainStart.z + 1.4f)
                : middle + Vector3.up * 0.7f;
            view.transform.rotation = Quaternion.LookRotation(look - wanted);
        }
    }
}
