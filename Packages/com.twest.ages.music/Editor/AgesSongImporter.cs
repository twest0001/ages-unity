// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.IO;
using System.Text;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace Ages.Music.EditorTools
{
    /// <summary>Imports .mid and .midi files as AgesSong assets.</summary>
    [ScriptedImporter(1, new[] { "mid", "midi" })]
    sealed class AgesSongImporter : ScriptedImporter
    {
        [Range(10, 960)] public float defaultBpm = 120;
        [Min(0)] public int countInBars;
        [Min(0)] public int lengthBars;
        public bool loop;

        public override void OnImportAsset(AssetImportContext ctx)
        {
            byte[] bytes = File.ReadAllBytes(ctx.assetPath);
            if (bytes.Length < 14 || Encoding.ASCII.GetString(bytes, 0, 4) != "MThd")
            {
                ctx.LogImportError($"{ctx.assetPath}: not a standard MIDI file");
                return;
            }
            var song = ScriptableObject.CreateInstance<AgesSong>();
            song.Midi = bytes;
            song.Id = Fnv1a(AssetDatabase.AssetPathToGUID(ctx.assetPath));
            song.defaultBpm = defaultBpm;
            song.countInBars = countInBars;
            song.lengthBars = lengthBars;
            song.loop = loop;
            ctx.AddObjectToAsset("song", song);
            ctx.SetMainObject(song);
        }

        static ulong Fnv1a(string text)
        {
            ulong hash = 14695981039346656037UL;
            foreach (char c in text) hash = unchecked((hash ^ c) * 1099511628211UL);
            return hash == 0 ? 1 : hash;
        }
    }
}
