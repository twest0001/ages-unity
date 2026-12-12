// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Music
{
    /// <summary>When a command takes effect (AGES_MUS_QUANT_*).</summary>
    public enum MusicQuantize
    {
        Now = 0, Bar = 1, Beat = 2, ThirtySecond = 3, Sixteenth = 4, Eighth = 5, Quarter = 6, Half = 7, Whole = 8,
        DottedSixteenth = 9, DottedEighth = 10, DottedQuarter = 11, DottedHalf = 12, DottedWhole = 13,
        SixteenthTriplet = 14, EighthTriplet = 15, QuarterTriplet = 16, HalfTriplet = 17, Section = 18,
    }

    /// <summary>An asset the library knows under a stable 64-bit id.</summary>
    public abstract class AgesMusicAsset : ScriptableObject
    {
        [SerializeField, HideInInspector] ulong id;

        public ulong Id
        {
            get
            {
                if (id == 0) id = NewId();
                return id;
            }
            set => id = value;
        }

        static ulong NewId()
        {
            ulong value = BitConverter.ToUInt64(Guid.NewGuid().ToByteArray(), 0);
            return value == 0 ? 1 : value;
        }

        void Reset() => id = NewId();
    }
}
