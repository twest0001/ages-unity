// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Deform
{
    /// <summary>A cooked deformer: the program blob and one compute shader per kernel, in kernel order.</summary>
    [UnityEngine.Icon("Packages/com.twest.ages.deform/Editor/Icons/AgesDeformAsset.png")]
    public sealed class DeformerProgramAsset : ScriptableObject
    {
        public const string EntryPoint = "AgesMain";

        /// <summary>The id the program is registered under. Stable across swaps.</summary>
        [Tooltip("The id the program is registered under. Stable across swaps.")]
        public ulong programId;
        [HideInInspector] public byte[] blob;
        /// <summary>Hash of the graph this program was cooked from; the editor re-cooks when it changes.</summary>
        [HideInInspector] public string sourceHash;
        [Tooltip("Compute shaders that run the cooked deformer, one per kernel.")]
        public ComputeShader[] kernels;
    }
}
