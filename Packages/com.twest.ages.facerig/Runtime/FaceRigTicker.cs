// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Facerig
{
    /// <summary>Runs the face rig system late in the frame, after animation.</summary>
    [DefaultExecutionOrder(30000)]
    [AddComponentMenu("")]
    sealed class FaceRigTicker : MonoBehaviour
    {
        void LateUpdate() => FaceRigSystem.Tick();
        // Also runs before a script reload, which would otherwise leak the native arrays.
        void OnDisable() => FaceRigSystem.Dispose();
    }
}
