// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;

namespace Ages.Clips
{
    /// <summary>
    /// A small baseline JPEG encoder (4:2:0) that runs on worker threads, so the clip ring buffer can keep frames compressed
    /// without a main-thread cost. One instance per thread; it keeps its scratch buffers between frames.
    /// Input is RGBA32 in Unity's readback order (first row is the bottom row).
    /// </summary>
    public sealed unsafe class JpegEncoder
    {
        static readonly byte[] s_zigzag =
        {
            0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
            35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
        };

        static readonly byte[] s_lumaQuant =
        {
            16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
            18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99,
        };

        static readonly byte[] s_chromaQuant =
        {
            17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
            99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
        };

        static readonly byte[] s_dcBits = { 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0 };
        static readonly byte[] s_dcVals = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
        static readonly byte[] s_acBits = { 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d };
        static readonly byte[] s_acVals = BuildAcVals();

        static byte[] BuildAcVals()
        {
            var v = new byte[]
            {
                0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
                0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
                0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
                0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a,
            };
            var list = new System.Collections.Generic.List<byte>(v);
            AddRange(list, 0x43, 0x4a); AddRange(list, 0x53, 0x5a); AddRange(list, 0x63, 0x6a); AddRange(list, 0x73, 0x7a);
            AddRange(list, 0x83, 0x8a); AddRange(list, 0x92, 0x9a); AddRange(list, 0xa2, 0xaa); AddRange(list, 0xb2, 0xba);
            AddRange(list, 0xc2, 0xca); AddRange(list, 0xd2, 0xda); AddRange(list, 0xe1, 0xea); AddRange(list, 0xf1, 0xfa);
            return list.ToArray();
        }

        static void AddRange(System.Collections.Generic.List<byte> list, int from, int to) { for (int i = from; i <= to; i++) list.Add((byte)i); }

        // Huffman codes by symbol
        readonly ushort[] _dcCode = new ushort[256];
        readonly byte[] _dcLen = new byte[256];
        readonly ushort[] _acCode = new ushort[256];
        readonly byte[] _acLen = new byte[256];

        // reciprocal quantizers in zigzag order, with the DCT scale folded in
        readonly float[] _qLuma = new float[64];
        readonly float[] _qChroma = new float[64];
        byte[] _headerTables;

        byte[] _y, _cb, _cr;
        int _planeW, _planeH;
        readonly float[] _block = new float[64];
        readonly int[] _coef = new int[64];

        MemoryStream _out;
        uint _bitBuf;
        int _bitCnt;

        public int Quality { get; }

        public JpegEncoder(int quality = 75)
        {
            Quality = Math.Max(1, Math.Min(100, quality));
            BuildHuffman(s_dcBits, s_dcVals, _dcCode, _dcLen);
            BuildHuffman(s_acBits, s_acVals, _acCode, _acLen);
            int scale = Quality < 50 ? 5000 / Quality : 200 - Quality * 2;
            var lq = new byte[64];
            var cq = new byte[64];
            for (int i = 0; i < 64; i++)
            {
                lq[i] = (byte)Math.Max(1, Math.Min(255, (s_lumaQuant[i] * scale + 50) / 100));
                cq[i] = (byte)Math.Max(1, Math.Min(255, (s_chromaQuant[i] * scale + 50) / 100));
            }
            // DCT output scale: s(u) * s(v), s(0) = 0.5 / sqrt(2), s(k) = 0.5
            for (int i = 0; i < 64; i++)
            {
                int z = s_zigzag[i];
                int u = z & 7, v = z >> 3;
                float su = u == 0 ? 0.35355339f : 0.5f, sv = v == 0 ? 0.35355339f : 0.5f;
                _qLuma[i] = su * sv / lq[i];
                _qChroma[i] = su * sv / cq[i];
            }
            _headerTables = BuildTables(lq, cq);
        }

        static void BuildHuffman(byte[] bits, byte[] vals, ushort[] code, byte[] len)
        {
            int c = 0, k = 0;
            for (int l = 1; l <= 16; l++)
            {
                for (int i = 0; i < bits[l - 1]; i++) { code[vals[k]] = (ushort)c; len[vals[k]] = (byte)l; k++; c++; }
                c <<= 1;
            }
        }

        static byte[] BuildTables(byte[] lq, byte[] cq)
        {
            var ms = new MemoryStream();
            void Dqt(int id, byte[] q)
            {
                ms.WriteByte(0xFF); ms.WriteByte(0xDB); ms.WriteByte(0); ms.WriteByte(67); ms.WriteByte((byte)id);
                for (int i = 0; i < 64; i++) ms.WriteByte(q[i]);
            }
            Dqt(0, lq); Dqt(1, cq);
            return ms.ToArray();
        }

        static void Dht(System.IO.Stream ms, int cls, int id, byte[] bits, byte[] vals)
        {
            ms.WriteByte(0xFF); ms.WriteByte(0xC4);
            int len = 2 + 1 + 16 + vals.Length;
            ms.WriteByte((byte)(len >> 8)); ms.WriteByte((byte)len);
            ms.WriteByte((byte)((cls << 4) | id));
            ms.Write(bits, 0, 16); ms.Write(vals, 0, vals.Length);
        }

        /// <summary>
        /// Encodes a w by h region whose top-left corner is (x, y) counted from the top of an image that is srcW by srcH pixels.
        /// The source is RGBA32 with the bottom row first (Unity's readback order); <paramref name="flip"/> reads it the other way.
        /// </summary>
        public byte[] Encode(byte* rgba, int srcW, int srcH, int x, int y, int w, int h, bool flip = false)
        {
            w &= ~1; h &= ~1;
            if (w < 2 || h < 2) throw new ArgumentException("region too small");
            int mcuW = (w + 15) & ~15, mcuH = (h + 15) & ~15;
            Prepare(mcuW, mcuH);
            Convert(rgba, srcW, srcH, x, y, w, h, flip, mcuW, mcuH);

            _out = _out ?? new MemoryStream(64 * 1024);
            _out.SetLength(0);
            _bitBuf = 0; _bitCnt = 0;
            WriteHeader(w, h);

            int prevY = 0, prevCb = 0, prevCr = 0;
            int cw = mcuW / 2;
            for (int my = 0; my < mcuH; my += 16)
                for (int mx = 0; mx < mcuW; mx += 16)
                {
                    prevY = Block(_y, mcuW, mx, my, _qLuma, prevY);
                    prevY = Block(_y, mcuW, mx + 8, my, _qLuma, prevY);
                    prevY = Block(_y, mcuW, mx, my + 8, _qLuma, prevY);
                    prevY = Block(_y, mcuW, mx + 8, my + 8, _qLuma, prevY);
                    prevCb = Block(_cb, cw, mx / 2, my / 2, _qChroma, prevCb);
                    prevCr = Block(_cr, cw, mx / 2, my / 2, _qChroma, prevCr);
                }
            FlushBits();
            _out.WriteByte(0xFF); _out.WriteByte(0xD9);
            return _out.ToArray();
        }

        /// <summary>Convenience for tests and tools: encodes a whole managed RGBA32 array.</summary>
        public byte[] Encode(byte[] rgba, int width, int height, bool flip = false) => Encode(rgba, width, height, 0, 0, width, height, flip);

        public byte[] Encode(byte[] rgba, int srcW, int srcH, int x, int y, int w, int h, bool flip)
        {
            fixed (byte* p = rgba) return Encode(p, srcW, srcH, x, y, w, h, flip);
        }

        void Prepare(int mcuW, int mcuH)
        {
            if (_y == null || _planeW != mcuW || _planeH != mcuH)
            {
                _planeW = mcuW; _planeH = mcuH;
                _y = new byte[mcuW * mcuH];
                _cb = new byte[mcuW / 2 * (mcuH / 2)];
                _cr = new byte[mcuW / 2 * (mcuH / 2)];
            }
        }

        void Convert(byte* src, int srcW, int srcH, int x0, int y0, int w, int h, bool flip, int mcuW, int mcuH)
        {
            int cw = mcuW / 2;
            for (int r = 0; r < mcuH; r += 2)
            {
                int ra = Math.Min(r, h - 1), rb = Math.Min(r + 1, h - 1);
                byte* rowA = src + (long)RowOf(y0 + ra, srcH, flip) * srcW * 4;
                byte* rowB = src + (long)RowOf(y0 + rb, srcH, flip) * srcW * 4;
                for (int c = 0; c < mcuW; c += 2)
                {
                    int ca = Math.Min(c, w - 1), cb = Math.Min(c + 1, w - 1);
                    byte* p00 = rowA + (x0 + ca) * 4, p01 = rowA + (x0 + cb) * 4, p10 = rowB + (x0 + ca) * 4, p11 = rowB + (x0 + cb) * 4;
                    _y[r * mcuW + c] = Luma(p00); _y[r * mcuW + c + 1] = Luma(p01);
                    _y[(r + 1) * mcuW + c] = Luma(p10); _y[(r + 1) * mcuW + c + 1] = Luma(p11);
                    int rr = (p00[0] + p01[0] + p10[0] + p11[0] + 2) >> 2;
                    int gg = (p00[1] + p01[1] + p10[1] + p11[1] + 2) >> 2;
                    int bb = (p00[2] + p01[2] + p10[2] + p11[2] + 2) >> 2;
                    int i = (r / 2) * cw + c / 2;
                    _cb[i] = Clamp(128 + ((-11056 * rr - 21712 * gg + 32768 * bb) >> 16));
                    _cr[i] = Clamp(128 + ((32768 * rr - 27440 * gg - 5328 * bb) >> 16));
                }
            }
        }

        static int RowOf(int topRow, int srcH, bool flip) => flip ? topRow : srcH - 1 - topRow;
        static byte Luma(byte* p) => (byte)((19595 * p[0] + 38470 * p[1] + 7471 * p[2] + 32768) >> 16);
        static byte Clamp(int v) => (byte)(v < 0 ? 0 : v > 255 ? 255 : v);

        void WriteHeader(int w, int h)
        {
            var o = _out;
            o.WriteByte(0xFF); o.WriteByte(0xD8);
            // JFIF
            o.Write(new byte[] { 0xFF, 0xE0, 0, 16, (byte)'J', (byte)'F', (byte)'I', (byte)'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0 }, 0, 18);
            o.Write(_headerTables, 0, _headerTables.Length);
            o.Write(new byte[]
            {
                0xFF, 0xC0, 0, 17, 8, (byte)(h >> 8), (byte)h, (byte)(w >> 8), (byte)w, 3,
                1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1,
            }, 0, 19);
            Dht(o, 0, 0, s_dcBits, s_dcVals);
            Dht(o, 1, 0, s_acBits, s_acVals);
            o.Write(new byte[] { 0xFF, 0xDA, 0, 12, 3, 1, 0x00, 2, 0x00, 3, 0x00, 0, 63, 0 }, 0, 14);
        }

        // 8-point DCT (unnormalized sums, the scale is folded into the quantizer)
        const float C1 = 0.98078528f, C2 = 0.92387953f, C3 = 0.83146961f, C4 = 0.70710678f, C5 = 0.55557023f, C6 = 0.38268343f, C7 = 0.19509032f;

        static void Dct8(float* d, int stride)
        {
            float x0 = d[0], x1 = d[stride], x2 = d[2 * stride], x3 = d[3 * stride], x4 = d[4 * stride], x5 = d[5 * stride], x6 = d[6 * stride], x7 = d[7 * stride];
            float s0 = x0 + x7, s1 = x1 + x6, s2 = x2 + x5, s3 = x3 + x4;
            float d0 = x0 - x7, d1 = x1 - x6, d2 = x2 - x5, d3 = x3 - x4;
            float a0 = s0 + s3, a1 = s1 + s2, b0 = s0 - s3, b1 = s1 - s2;
            d[0] = a0 + a1;
            d[4 * stride] = (a0 - a1) * C4;
            d[2 * stride] = b0 * C2 + b1 * C6;
            d[6 * stride] = b0 * C6 - b1 * C2;
            d[stride] = d0 * C1 + d1 * C3 + d2 * C5 + d3 * C7;
            d[3 * stride] = d0 * C3 - d1 * C7 - d2 * C1 - d3 * C5;
            d[5 * stride] = d0 * C5 - d1 * C1 + d2 * C7 + d3 * C3;
            d[7 * stride] = d0 * C7 - d1 * C5 + d2 * C3 - d3 * C1;
        }

        int Block(byte[] plane, int stride, int bx, int by, float[] q, int prevDc)
        {
            fixed (float* b = _block)
            {
                for (int r = 0; r < 8; r++)
                {
                    int o = (by + r) * stride + bx;
                    for (int c = 0; c < 8; c++) b[r * 8 + c] = plane[o + c] - 128;
                }
                for (int r = 0; r < 8; r++) Dct8(b + r * 8, 1);
                for (int c = 0; c < 8; c++) Dct8(b + c, 8);
                for (int i = 0; i < 64; i++)
                {
                    float v = b[s_zigzag[i]] * q[i];
                    _coef[i] = (int)(v < 0 ? v - 0.5f : v + 0.5f);
                }
            }
            // DC
            int diff = _coef[0] - prevDc;
            int size = Bits(diff);
            PutBits(_dcCode[size], _dcLen[size]);
            if (size > 0) PutBits(diff < 0 ? diff - 1 : diff, size);
            // AC
            int run = 0;
            for (int i = 1; i < 64; i++)
            {
                int v = _coef[i];
                if (v == 0) { run++; continue; }
                while (run > 15) { PutBits(_acCode[0xF0], _acLen[0xF0]); run -= 16; }
                int s = Bits(v);
                int sym = (run << 4) | s;
                PutBits(_acCode[sym], _acLen[sym]);
                PutBits(v < 0 ? v - 1 : v, s);
                run = 0;
            }
            if (run > 0) PutBits(_acCode[0], _acLen[0]);
            return _coef[0];
        }

        static int Bits(int v)
        {
            v = v < 0 ? -v : v;
            int n = 0;
            while (v != 0) { n++; v >>= 1; }
            return n;
        }

        void PutBits(int bits, int count)
        {
            _bitBuf = (_bitBuf << count) | ((uint)bits & ((1u << count) - 1));
            _bitCnt += count;
            while (_bitCnt >= 8)
            {
                int b = (int)(_bitBuf >> (_bitCnt - 8)) & 0xFF;
                _out.WriteByte((byte)b);
                if (b == 0xFF) _out.WriteByte(0);
                _bitCnt -= 8;
            }
        }

        void FlushBits()
        {
            if (_bitCnt > 0) PutBits(0x7F, 8 - _bitCnt);
        }
    }
}
