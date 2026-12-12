// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Rigvm
{
    /// <summary>A compiled rig program and the hierarchy it was written for.</summary>
    [CreateAssetMenu(menuName = "AGES/Rig Graph/Rig Program", fileName = "RigProgram")]
    public sealed class RigGraphAsset : ScriptableObject
    {
        public RigHierarchyAsset hierarchy;
        [SerializeField, HideInInspector] byte[] program = Array.Empty<byte>();

        public byte[] Program => program;
        public void SetProgram(byte[] bytes) => program = bytes ?? Array.Empty<byte>();
    }
}
