// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Text;

namespace Ages.Clips
{
    /// <summary>Writes JPEG frames into an AVI file (MJPEG). No encoding happens here, so it is fast and runs on any thread.</summary>
    public static class MjpegAvi
    {
        public static void Write(string path, byte[][] jpegs, int width, int height, int frameRateX1000)
        {
            if (jpegs.Length == 0) throw new ArgumentException("no frames");
            int count = jpegs.Length;
            long moviSize = 4;
            int maxFrame = 0;
            foreach (var j in jpegs) { moviSize += 8 + ((j.Length + 1) & ~1); maxFrame = Math.Max(maxFrame, j.Length); }
            long idxSize = 16L * count;

            using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.Read, 1 << 16))
            using (var w = new BinaryWriter(fs, Encoding.ASCII))
            {
                const int hdrlList = 4 + (8 + 56) + (12 + (8 + 56) + (8 + 40)); // 'hdrl' + avih + LIST strl
                long riffSize = 4 + (12 + hdrlList - 4) + (8 + moviSize) + (8 + idxSize);
                w.Write(Fourcc("RIFF")); w.Write((uint)riffSize); w.Write(Fourcc("AVI "));
                w.Write(Fourcc("LIST")); w.Write((uint)hdrlList); w.Write(Fourcc("hdrl"));
                w.Write(Fourcc("avih")); w.Write(56u);
                w.Write((uint)(1000000000L / Math.Max(1, frameRateX1000)));
                w.Write((uint)(maxFrame * (long)frameRateX1000 / 1000));
                w.Write(0u); w.Write(0x10u); w.Write((uint)count); w.Write(0u); w.Write(1u);
                w.Write((uint)maxFrame); w.Write((uint)width); w.Write((uint)height);
                w.Write(0u); w.Write(0u); w.Write(0u); w.Write(0u);
                w.Write(Fourcc("LIST")); w.Write((uint)(4 + 8 + 56 + 8 + 40)); w.Write(Fourcc("strl"));
                w.Write(Fourcc("strh")); w.Write(56u);
                w.Write(Fourcc("vids")); w.Write(Fourcc("MJPG")); w.Write(0u); w.Write((ushort)0); w.Write((ushort)0);
                w.Write(0u); w.Write(1000u); w.Write((uint)frameRateX1000); w.Write(0u); w.Write((uint)count);
                w.Write((uint)maxFrame); w.Write(0xFFFFFFFFu); w.Write(0u);
                w.Write((short)0); w.Write((short)0); w.Write((short)width); w.Write((short)height);
                w.Write(Fourcc("strf")); w.Write(40u);
                w.Write(40u); w.Write(width); w.Write(height); w.Write((ushort)1); w.Write((ushort)24);
                w.Write(Fourcc("MJPG")); w.Write((uint)(width * height * 3)); w.Write(0); w.Write(0); w.Write(0u); w.Write(0u);
                w.Write(Fourcc("LIST")); w.Write((uint)moviSize); w.Write(Fourcc("movi"));
                uint offset = 4;
                var offsets = new uint[count];
                for (int i = 0; i < count; i++)
                {
                    offsets[i] = offset;
                    w.Write(Fourcc("00dc")); w.Write((uint)jpegs[i].Length); w.Write(jpegs[i]);
                    if ((jpegs[i].Length & 1) != 0) w.Write((byte)0);
                    offset += (uint)(8 + ((jpegs[i].Length + 1) & ~1));
                }
                w.Write(Fourcc("idx1")); w.Write((uint)idxSize);
                for (int i = 0; i < count; i++)
                {
                    w.Write(Fourcc("00dc")); w.Write(0x10u); w.Write(offsets[i]); w.Write((uint)jpegs[i].Length);
                }
            }
        }

        static uint Fourcc(string s) => (uint)(s[0] | (s[1] << 8) | (s[2] << 16) | (s[3] << 24));
    }
}
