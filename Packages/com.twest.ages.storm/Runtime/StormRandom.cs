// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
namespace Ages.Storm
{
    /// <summary>Small seeded generator (SplitMix64): the same seed gives the same storm on every machine.</summary>
    public struct StormRandom
    {
        ulong _state;

        public StormRandom(int seed, int stream = 0)
        {
            _state = (ulong)(uint)seed * 0x9E3779B97F4A7C15UL + (ulong)(uint)stream * 0xD1B54A32D192ED03UL + 0x1234567UL;
            Next();
        }

        public ulong Next()
        {
            ulong z = (_state += 0x9E3779B97F4A7C15UL);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9UL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBUL;
            return z ^ (z >> 31);
        }

        /// <summary>0 (inclusive) to 1 (exclusive).</summary>
        public float Value() => (Next() >> 40) * (1f / (1UL << 24));

        public float Range(float min, float max) => min + (max - min) * Value();
    }
}
