// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Vfx
{
    /// <summary>The hidden object that ticks the world once per frame.</summary>
    [ExecuteAlways]
    [AddComponentMenu("")]
    sealed class VfxRunner : MonoBehaviour
    {
        void LateUpdate() => VfxWorld.Tick();
    }
}
