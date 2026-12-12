// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Reader for the public ".hair" strand format: a 128-byte header ("HAIR", counts,
// array flags, defaults) followed by the arrays the flags name.
using System;
using System.IO;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace Ages.Hair.Editor
{
    [ScriptedImporter(1, "hair")]
    sealed class HairFileImporter : ScriptedImporter
    {
        [Tooltip("Applied to positions and thickness (0.01 for centimetre files).")]
        public float scale = 0.01f;
        public bool zUp = true;

        const int MaxStrands = 1 << 20, MaxPoints = 1 << 24;

        public override void OnImportAsset(AssetImportContext context)
        {
            var groom = ScriptableObject.CreateInstance<AgesHairGroom>();
            try
            {
                Read(context.assetPath, groom);
                groom.Cook();
            }
            catch (Exception e) { context.LogImportError($"{context.assetPath}: {e.Message}"); }
            context.AddObjectToAsset("groom", groom);
            context.SetMainObject(groom);
        }

        void Read(string path, AgesHairGroom groom)
        {
            using var r = new BinaryReader(File.OpenRead(path));
            if (new string(r.ReadChars(4)) != "HAIR") throw new InvalidDataException("not a .hair file");
            uint strands = r.ReadUInt32(), points = r.ReadUInt32(), flags = r.ReadUInt32();
            uint segments = r.ReadUInt32();
            float thickness = r.ReadSingle();
            r.BaseStream.Seek(128, SeekOrigin.Begin);
            if (strands == 0 || strands > MaxStrands || points > MaxPoints) throw new InvalidDataException("bad counts");
            if ((flags & 2) == 0) throw new InvalidDataException("the file has no points");

            var offsets = new int[strands + 1];
            for (int i = 0; i < strands; i++)
            {
                int n = (flags & 1) != 0 ? r.ReadUInt16() : checked((int)segments);
                offsets[i + 1] = checked(offsets[i] + n + 1);
            }
            if (offsets[strands] != points) throw new InvalidDataException("segment counts do not match the point count");

            var positions = new Vector3[points];
            for (int i = 0; i < points; i++)
            {
                float x = r.ReadSingle(), y = r.ReadSingle(), z = r.ReadSingle();
                positions[i] = (zUp ? new Vector3(x, z, y) : new Vector3(x, y, z)) * scale;
            }
            var radii = new float[points];
            for (int i = 0; i < points; i++)
                radii[i] = 0.5f * scale * ((flags & 4) != 0 ? r.ReadSingle() : thickness);

            groom.curveOffsets = offsets;
            groom.positions = positions;
            groom.radii = radii;
        }
    }
}
