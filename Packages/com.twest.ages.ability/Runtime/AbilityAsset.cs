// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>
    /// Base of every authored ability asset. An asset cooks to one blob for the native
    /// library; its id is xxHash64 of the asset GUID, so it is stable across machines,
    /// renames and hot swaps.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the editor subscribes to Validated once
    public abstract class AbilityAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] ulong id;
        [SerializeField, HideInInspector] byte[] cooked;
        [SerializeField, HideInInspector] string cookError;
        [SerializeField, HideInInspector] long cookedTicks;

#if UNITY_EDITOR
        [NonSerialized] bool idChecked;
#endif

        /// <summary>AGES_AB_ASSET_*.</summary>
        public abstract int Kind { get; }

        public ulong Id
        {
            get
            {
#if UNITY_EDITOR
                // A duplicated asset copies the field; the GUID is always right. Looked
                // up once per loaded object, because the lookup allocates.
                if (idChecked && id != 0) return id; // 0: overwritten by a serialized copy
                string path = UnityEditor.AssetDatabase.GetAssetPath(this);
                if (!string.IsNullOrEmpty(path))
                {
                    ulong from = AssetIds.FromGuid(UnityEditor.AssetDatabase.AssetPathToGUID(path));
                    if (id != from)
                    {
                        id = from;
                        UnityEditor.EditorUtility.SetDirty(this);
                    }
                    idChecked = true;
                    return id;
                }
#endif
                if (id == 0) id = AssetIds.FromGuid(Guid.NewGuid().ToString("N"));
                return id;
            }
            // For content built in code: set a stable id so saves and replays repeat.
            set => id = value;
        }

        public byte[] StoredBlob => cooked;
        public string CookError => cookError;
        public DateTime? CookedUtc => cookedTicks == 0 ? (DateTime?)null : new DateTime(cookedTicks, DateTimeKind.Utc);

        /// <summary>The blob of the asset as it is now. Throws with a message a designer can act on.</summary>
        protected abstract byte[] CookBlob();

        /// <summary>Assets this one refers to by id; they must be registered with it.</summary>
        public virtual void Dependencies(ICollection<AbilityAsset> into) { }

        /// <summary>Cooks and remembers the result and any error.</summary>
        public byte[] Cook()
        {
            try
            {
                var blob = CookBlob();
                if (!Same(blob, cooked))
                {
                    cooked = blob;
                    cookedTicks = DateTime.UtcNow.Ticks;
                    MarkDirty();
                }
                if (!string.IsNullOrEmpty(cookError))
                {
                    cookError = "";
                    MarkDirty();
                }
                return blob;
            }
            catch (Exception e)
            {
                cookError = e.Message;
                MarkDirty();
                throw;
            }
        }

        /// <summary>Players use the stored blob; the editor always cooks, so edits can't be stale.</summary>
        public byte[] Blob() => Application.isEditor || cooked == null || cooked.Length == 0 ? Cook() : cooked;

        /// <summary>True when the stored blob no longer matches the fields.</summary>
        public bool IsStale
        {
            get
            {
                try { return !Same(CookBlob(), cooked); }
                catch (Exception) { return true; }
            }
        }

        static bool Same(byte[] a, byte[] b)
        {
            if (a == null || b == null || a.Length != b.Length) return false;
            for (int i = 0; i < a.Length; i++)
                if (a[i] != b[i]) return false;
            return true;
        }

        void MarkDirty()
        {
#if UNITY_EDITOR
            if (UnityEditor.EditorUtility.IsPersistent(this)) UnityEditor.EditorUtility.SetDirty(this);
#endif
        }

#if UNITY_EDITOR
        /// <summary>The editor assembly cooks (debounced) and live-tunes from this.</summary>
        public static event Action<AbilityAsset> Validated;
        protected virtual void OnValidate() => Validated?.Invoke(this);
#endif

        protected static ulong Ref(AbilityAsset other, string what)
        {
            if (other == null) throw new InvalidOperationException(what + " is not set");
            return other.Id;
        }
    }
}
