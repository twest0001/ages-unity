// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Anim
{
    /// <summary>
    /// An authoring asset that carries the native blob cooked from it. The editor
    /// cooks; the runtime only registers the bytes with a library.
    /// </summary>
    public abstract class AgesCookedAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] byte[] m_Blob;
        [SerializeField, HideInInspector] ulong m_Id;
        [SerializeField, HideInInspector] string m_CookError;
        [SerializeField, HideInInspector] string m_InputHash;
        [SerializeField, HideInInspector] string m_CookedUtc;

        public byte[] Blob => m_Blob;
        /// <summary>The ages_asset_id: FNV-1a-64 of the asset's GUID (never 0 once cooked).</summary>
        public ulong Id => m_Id;
        public string CookError => m_CookError;
        /// <summary>Hash of what the blob was cooked from (editor), to spot stale assets.</summary>
        public string InputHash => m_InputHash;
        public System.DateTime? CookedUtc =>
            System.DateTime.TryParse(m_CookedUtc, null, System.Globalization.DateTimeStyles.RoundtripKind, out var t) ? t : (System.DateTime?)null;
        /// <summary>FNV-1a-64 of the blob's content (from its header), 0 if not cooked.</summary>
        public ulong ContentHash => IsCooked ? System.BitConverter.ToUInt64(m_Blob, 16) : 0;
        public bool IsCooked => m_Blob != null && m_Blob.Length >= 32 && m_Id != 0;

        /// <summary>Assets that must be registered first, in order.</summary>
        public virtual void CollectDependencies(List<AgesCookedAsset> into) { }

        public void SetCooked(byte[] blob, ulong id, string inputHash = null)
        {
            m_Blob = blob;
            m_Id = id;
            m_CookError = null;
            m_InputHash = inputHash;
            m_CookedUtc = System.DateTime.UtcNow.ToString("o");
        }

        public void SetCookError(string error)
        {
            m_Blob = null;
            m_CookError = error;
        }

        public static ulong IdFromString(string text)
        {
            ulong h = 14695981039346656037UL;
            foreach (byte b in System.Text.Encoding.UTF8.GetBytes(text))
                h = unchecked((h ^ b) * 1099511628211UL);
            return h == 0 ? 1 : h;
        }
    }
}
