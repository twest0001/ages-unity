// AGES: derived from Unreal Engine 5.9.0 source, tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: the cooked layouts of ages_gplay_defs.h (task, condition and copy properties)
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Gameplay
{
    /// <summary>An asset cooked to a blob and registered with gplay under a stable id.</summary>
    public abstract class GameplayAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] ulong id;
        [SerializeField, HideInInspector] byte[] cooked;

        public ulong Id
        {
            get
            {
                if (id == 0) id = BitConverter.ToUInt64(Guid.NewGuid().ToByteArray(), 0) | 1UL;
                return id;
            }
            // Set one for content built in code: the id is part of the saved state.
            set => id = value;
        }

        public byte[] Blob => cooked == null || cooked.Length == 0 ? Recook() : cooked;

        public byte[] Recook() => cooked = Cook();

        protected abstract byte[] Cook();

        public void Register() => GameplaySystem.RegisterAsset(Id, Blob);

#if UNITY_EDITOR
        protected virtual void OnValidate()
        {
            string path = UnityEditor.AssetDatabase.GetAssetPath(this);
            if (!string.IsNullOrEmpty(path))
            {
                string hex = UnityEditor.AssetDatabase.AssetPathToGUID(path);
                if (hex.Length == 32)
                    id = (Convert.ToUInt64(hex.Substring(0, 16), 16) ^ Convert.ToUInt64(hex.Substring(16), 16)) | 1UL;
            }
            try { Recook(); }
            catch (InvalidOperationException)
            {
                // The inspector shows the reason; a half-built asset is not a Console warning.
                cooked = null;
            }
        }
#endif
    }

    internal static unsafe class BlobBytes
    {
        public static void Add<T>(List<byte> blob, T value) where T : unmanaged
        {
            byte* p = (byte*)&value;
            for (int i = 0; i < sizeof(T); i++) blob.Add(p[i]);
        }

        // Writes the total size at its place (the third word of every gplay header).
        public static byte[] Finish(List<byte> blob)
        {
            var bytes = blob.ToArray();
            uint size = (uint)bytes.Length;
            for (int i = 0; i < 4; i++) bytes[8 + i] = (byte)(size >> (8 * i));
            return bytes;
        }
    }
}
