// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Crowd
{
    /// <summary>A cooked lane graph.</summary>
    [CreateAssetMenu(menuName = "AGES/Crowd/Lane Graph")]
    [UnityEngine.Icon("Packages/com.twest.ages.crowd/Editor/Icons/AgesCrowdAsset.png")]
    public sealed class LaneGraphAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] byte[] blob = new byte[0];
        [SerializeField, HideInInspector] ulong id;

        public byte[] Blob => blob;
        public bool IsCooked => blob != null && blob.Length > 0;

        /// <summary>The id the graph is registered under; stable for an asset.</summary>
        public ulong Id
        {
            get
            {
                if (id == 0) id = System.BitConverter.ToUInt64(System.Guid.NewGuid().ToByteArray(), 0) | 1UL;
                return id;
            }
        }

        public void SetBlob(byte[] data)
        {
            blob = data;
            _ = Id;
#if UNITY_EDITOR
            UnityEditor.EditorUtility.SetDirty(this);
#endif
        }

        public void Register() => CrowdSystem.RegisterGraph(Id, blob);
    }
}
