// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Anim
{
    /// <summary>Changes a character's root motion before it is applied (warping).</summary>
    public interface IAgesRootMotionModifier
    {
        /// <summary>MAIN. The deltas are in the root's space at the start of the frame.</summary>
        void ModifyRootMotion(AgesCharacter character, float deltaTime, ref Vector3 deltaPosition, ref Quaternion deltaRotation);
    }

    /// <summary>A character that plays clips and can say which one dominates its pose.</summary>
    public interface IAgesClipPlayback
    {
        bool TryGetDominantClip(out AgesClip clip, out float time, out float weight, out float rate);
    }

    /// <summary>
    /// Something with a pose in the animation world: its skeleton bound to a
    /// transform hierarchy, and one slice of the world's pose buffer.
    /// </summary>
    [DisallowMultipleComponent]
    public abstract class AgesCharacter : MonoBehaviour
    {
        [Tooltip("The character's skeleton asset.")]
        public AgesSkeleton skeleton;
        [Tooltip("The Animator's GameObject: model space. Empty = this GameObject.")]
        public Transform root;

        public Transform Root => root != null ? root : transform;
        /// <summary>This skeleton's transforms under Root ([0] = Root; missing bones are null).</summary>
        public Transform[] Bones { get; private set; }
        public int PoseOffset { get; internal set; } = -1;
        public int WorldIndex { get; internal set; } = -1;
        public AgesAnimationWorld World { get; private set; }
        public bool IsRegistered => World != null;
        /// <summary>Run in order on every frame's root motion.</summary>
        public readonly System.Collections.Generic.List<IAgesRootMotionModifier> RootMotionModifiers =
            new System.Collections.Generic.List<IAgesRootMotionModifier>();

        protected void ModifyRootMotion(float deltaTime, ref Vector3 deltaPosition, ref Quaternion deltaRotation)
        {
            foreach (var modifier in RootMotionModifiers)
            {
                try { modifier.ModifyRootMotion(this, deltaTime, ref deltaPosition, ref deltaRotation); }
                catch (Exception e) { Debug.LogException(e, this); }
            }
        }

        /// <summary>True when the pose comes from the transforms (something else animates them).</summary>
        public virtual bool PoseFromTransforms => false;

        // A component added from code has no skeleton yet in OnEnable, so Start
        // is where a missing one is reported.
        protected virtual void OnEnable()
        {
            if (Application.isPlaying && skeleton != null) Join(AgesAnimationWorld.Instance);
        }

        protected virtual void Start()
        {
            if (Application.isPlaying) Join(AgesAnimationWorld.Instance);
        }

        protected virtual void OnDisable() => Leave();

        /// <summary>Registers with a world. Tests and tools call this in edit mode.</summary>
        public void Join(AgesAnimationWorld world)
        {
            if (World != null || world == null) return;
            if (skeleton == null || !skeleton.IsCooked)
            {
                Debug.LogError($"[ages] {name}: {(skeleton == null ? "no skeleton assigned" : skeleton.name + " is not cooked")}", this);
                return;
            }
            Bones = skeleton.Bind(Root);
            int missing = Array.FindAll(Bones, b => b == null).Length;
            if (missing > 0) Debug.LogWarning($"[ages] {name}: {missing} bone(s) of {skeleton.name} not found under {Root.name}", this);
            AgesAssets.Register(AgesAnimLibrary.Handle, skeleton);
            World = world;
            world.Add(this);
            try { OnJoined(); }
            catch (Exception e)
            {
                Debug.LogException(e, this);
                Leave();
            }
        }

        public void Leave()
        {
            if (World == null) return;
            try { OnLeaving(); }
            catch (Exception e) { Debug.LogException(e, this); }
            World.Remove(this);
            World = null;
            PoseOffset = -1;
        }

        protected virtual void OnJoined() { }
        protected virtual void OnLeaving() { }
        /// <summary>MAIN, before the frame's jobs.</summary>
        protected internal virtual void PrepareFrame(AgesFrame frame) { }
        /// <summary>MAIN, after the frame's jobs and transform writes.</summary>
        protected internal virtual void FrameCompleted(AgesFrame frame) { }
    }
}
