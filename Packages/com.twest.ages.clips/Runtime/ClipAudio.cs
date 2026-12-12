// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Threading;
using UnityEngine;

namespace Ages.Clips
{
    /// <summary>A stretch of the game's audio: 16-bit PCM, interleaved, stereo.</summary>
    public sealed class AudioSlice
    {
        public short[] pcm;
        public int sampleRate;
        public int channels = 2;
        public double Seconds => sampleRate > 0 ? pcm.Length / (double)(channels * sampleRate) : 0;
    }

    /// <summary>
    /// Keeps the last seconds of the game's mixed audio as 16-bit stereo. One thread writes (the audio thread), any thread reads the
    /// stretch it asks for. Positions are counted in sample frames since the buffer was created.
    /// </summary>
    public sealed class AudioRing
    {
        readonly short[] _buf;
        readonly int _frames;
        long _written;

        public int SampleRate { get; }
        public int Channels => 2;
        /// <summary>Sample frames written so far.</summary>
        public long Written => Volatile.Read(ref _written);
        public int CapacityFrames => _frames;

        public AudioRing(int sampleRate, double seconds)
        {
            SampleRate = Mathf.Max(8000, sampleRate);
            _frames = (int)Math.Max(SampleRate, SampleRate * seconds);
            _buf = new short[_frames * 2];
        }

        /// <summary>Adds float samples (any channel count; extra channels are folded into the two front ones). Audio thread.</summary>
        public void Write(float[] data, int channels)
        {
            if (data == null || channels < 1) return;
            int frames = data.Length / channels;
            long w = Volatile.Read(ref _written);
            for (int i = 0; i < frames; i++)
            {
                float l, r;
                int o = i * channels;
                if (channels == 1) l = r = data[o];
                else
                {
                    l = data[o]; r = data[o + 1];
                    for (int c = 2; c < channels; c++) { float v = data[o + c] * 0.5f; l += v; r += v; }
                }
                int p = (int)((w + i) % _frames) * 2;
                _buf[p] = ToShort(l);
                _buf[p + 1] = ToShort(r);
            }
            Volatile.Write(ref _written, w + frames);
        }

        static short ToShort(float v) => (short)(v >= 1f ? 32767 : v <= -1f ? -32767 : (int)(v * 32767f));

        /// <summary>Copies the frames from <paramref name="start"/> (inclusive) for <paramref name="count"/> frames, clamped to what is still held.</summary>
        public AudioSlice Read(long start, long count)
        {
            long w = Written;
            long oldest = Math.Max(0, w - _frames + SampleRate / 10); // keep a margin the writer cannot reach while we copy
            if (start < oldest) { count -= oldest - start; start = oldest; }
            if (start + count > w) count = w - start;
            if (count <= 0) return null;
            var s = new AudioSlice { sampleRate = SampleRate, pcm = new short[count * 2] };
            for (long i = 0; i < count; i++)
            {
                int p = (int)((start + i) % _frames) * 2;
                s.pcm[i * 2] = _buf[p];
                s.pcm[i * 2 + 1] = _buf[p + 1];
            }
            return s;
        }

        /// <summary>
        /// The audio that went with video frames recorded between two times. <paramref name="nowTime"/> is the clock time (same clock as the
        /// frames) that matches <paramref name="nowWritten"/>, a value of <see cref="Written"/> read at that moment.
        /// </summary>
        public AudioSlice ReadForVideo(double firstFrameTime, double lastFrameTime, double nowTime, long nowWritten, double offsetSeconds = 0)
        {
            long start = nowWritten - (long)Math.Round((nowTime - firstFrameTime - offsetSeconds) * SampleRate);
            long count = (long)Math.Round((lastFrameTime - firstFrameTime) * SampleRate);
            return Read(start, count);
        }

        public void Clear() => Volatile.Write(ref _written, 0);
    }

    /// <summary>Writes a PCM WAV file.</summary>
    public static class WavFile
    {
        public static void Write(string path, AudioSlice s)
        {
            using (var f = new FileStream(path, FileMode.Create, FileAccess.Write))
            using (var w = new BinaryWriter(f))
            {
                int dataBytes = s.pcm.Length * 2;
                w.Write(new[] { (byte)'R', (byte)'I', (byte)'F', (byte)'F' });
                w.Write(36 + dataBytes);
                w.Write(new[] { (byte)'W', (byte)'A', (byte)'V', (byte)'E', (byte)'f', (byte)'m', (byte)'t', (byte)' ' });
                w.Write(16); w.Write((short)1); w.Write((short)s.channels); w.Write(s.sampleRate);
                w.Write(s.sampleRate * s.channels * 2); w.Write((short)(s.channels * 2)); w.Write((short)16);
                w.Write(new[] { (byte)'d', (byte)'a', (byte)'t', (byte)'a' });
                w.Write(dataBytes);
                var bytes = new byte[dataBytes];
                Buffer.BlockCopy(s.pcm, 0, bytes, 0, dataBytes);
                w.Write(bytes);
            }
        }
    }

    /// <summary>Sits on the AudioListener and hands the final mix to the ring. Added and removed by the recorder.</summary>
    [AddComponentMenu("")]
    [DisallowMultipleComponent]
    internal sealed class ClipAudioTap : MonoBehaviour
    {
        public AudioRing ring;
        /// <summary>Set when the game is quitting: the audio thread must not call into managed code while the runtime shuts down.</summary>
        public static volatile bool Quitting;

        void OnAudioFilterRead(float[] data, int channels)
        {
            if (Quitting) return;
            var r = ring;
            if (r != null) r.Write(data, channels);
        }
    }
}
