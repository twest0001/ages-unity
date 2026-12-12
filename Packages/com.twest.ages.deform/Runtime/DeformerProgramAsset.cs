// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Deform
{
    /// <summary>A cooked deformer: the program blob and one compute shader per kernel, in kernel order.</summary>
    public sealed class DeformerProgramAsset : ScriptableObject
    {
        public const string EntryPoint = "AgesMain";

        /// <summary>The id the program is registered under. Stable across swaps.</summary>
        public ulong programId;
        [HideInInspector] public byte[] blob;
        public ComputeShader[] kernels;
    }
}
