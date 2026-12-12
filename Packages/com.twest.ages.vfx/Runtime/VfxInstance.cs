// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Vfx
{
    /// <summary>Plays a VfxEffect at this transform.</summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/VFX/Effect")]
    [UnityEngine.Icon("Packages/com.twest.ages.vfx/Editor/Icons/AgesVfxComponent.png")]
    public sealed class VfxInstance : MonoBehaviour
    {
        [Tooltip("Effect that plays at this transform.")]
        public VfxEffect effect;
        [Tooltip("Random seed; the same seed gives the same particles.")]
        public int seed = 1;
        [Tooltip("Start playing as soon as the component is enabled.")]
        public bool playOnEnable = true;
        [Tooltip("World space.")] public Vector3 wind;

        // Owned by VfxWorld.
        internal AgesVfxInstance handle;
        internal VfxEffect created;
        internal uint? pending; // a command given before the instance existed

        public void Play() => VfxWorld.Command(this, AgesVfxH.AGES_VFX_PLAY);
        /// <summary>Stop spawning; live particles finish.</summary>
        public void Stop() => VfxWorld.Command(this, AgesVfxH.AGES_VFX_STOP);
        public void Kill() => VfxWorld.Command(this, AgesVfxH.AGES_VFX_KILL);
        public void Restart() => VfxWorld.Command(this, AgesVfxH.AGES_VFX_RESTART);

        void OnEnable() => VfxWorld.Add(this);
        void OnDisable() => VfxWorld.Remove(this);

#if UNITY_EDITOR
        void OnDrawGizmosSelected()
        {
            if (effect == null) return;
            Gizmos.matrix = transform.localToWorldMatrix;
            foreach (var e in effect.emitters)
            {
                if (e == null || !e.enabled) continue;
                Gizmos.color = new Color(1f, 0.7f, 0.2f, 0.8f);
                if (e.shape.type == VfxShapeType.Sphere) Gizmos.DrawWireSphere(e.shape.offset, e.shape.size.x);
                else if (e.shape.type == VfxShapeType.Box) Gizmos.DrawWireCube(e.shape.offset, e.shape.size * 2f);
                Gizmos.color = new Color(0.5f, 0.5f, 0.5f, 0.4f);
                Gizmos.DrawWireCube(e.bounds.center, e.bounds.size);
            }
        }
#endif
    }
}
