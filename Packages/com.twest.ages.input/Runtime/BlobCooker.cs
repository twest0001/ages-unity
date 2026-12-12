// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Writes the action and context blobs laid out in ages_input.h.
using System.Collections.Generic;
using System.IO;

namespace Ages.InputMapping
{
    internal static class BlobCooker
    {
        public const uint ActionMagic = 'A' | ('I' << 8) | ('A' << 16) | ((uint)'C' << 24);
        public const uint ContextMagic = 'A' | ('I' << 8) | ('C' << 16) | ((uint)'X' << 24);
        public const uint Version = 1;

        /// <summary>The shared modifier, trigger and curve arrays of one blob.</summary>
        public sealed class Chains
        {
            public readonly List<ModifierRecord> Modifiers = new List<ModifierRecord>();
            public readonly List<TriggerRecord> Triggers = new List<TriggerRecord>();
            public readonly List<float> Curves = new List<float>();

            public (uint first, uint count) Add(List<InputModifierSettings> list)
            {
                uint first = (uint)Modifiers.Count;
                if (list != null)
                    foreach (var m in list)
                        if (m != null) Modifiers.Add(m.Cook(Curves));
                return (first, (uint)Modifiers.Count - first);
            }

            public (uint first, uint count) Add(List<InputTriggerSettings> list)
            {
                uint first = (uint)Triggers.Count;
                if (list != null)
                    foreach (var t in list)
                        if (t != null) Triggers.Add(t.Cook());
                return (first, (uint)Triggers.Count - first);
            }

            public int ByteSize => Modifiers.Count * 40 + Triggers.Count * 32 + Curves.Count * 4;

            public void Write(BinaryWriter w)
            {
                foreach (var m in Modifiers)
                {
                    w.Write(m.Type); w.Write(m.Flags); w.Write(m.Mode); w.Write(m.CurveFirst);
                    w.Write(m.CurveCountX); w.Write(m.CurveCountY); w.Write(m.CurveCountZ);
                    w.Write(m.P.x); w.Write(m.P.y); w.Write(m.P.z);
                }
                foreach (var t in Triggers)
                {
                    w.Write(t.Type); w.Write(t.Flags); w.Write(t.Actuation); w.Write(t.P0); w.Write(t.P1);
                    w.Write(t.I0); w.Write(t.ActionId); w.Write(0u);
                }
                foreach (var f in Curves) w.Write(f);
            }
        }
    }
}
