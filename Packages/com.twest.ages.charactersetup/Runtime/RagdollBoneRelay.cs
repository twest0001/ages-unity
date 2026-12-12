// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Events;

namespace Ages.CharacterSetup
{
    /// <summary>Forwards bone collisions to the character ragdoll.</summary>
    [AddComponentMenu("")]
    internal sealed class RagdollBoneRelay : MonoBehaviour
    {
        public AgesCharacterRagdoll owner;
        void OnCollisionEnter(Collision collision) { if (owner != null) owner.OnBoneCollision(collision); }
    }
}
