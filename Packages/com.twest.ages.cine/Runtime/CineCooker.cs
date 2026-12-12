// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Cine
{
    /// <summary>A cooked sequence and the managed objects its clip ids stand for.</summary>
    public sealed class CookedSequence
    {
        public byte[] Blob;
        public ulong ContentHash;
        public readonly List<CookedSequence> Children = new List<CookedSequence>();
        public readonly Dictionary<uint, AnimationClip> Animations = new Dictionary<uint, AnimationClip>();
        public readonly Dictionary<uint, AudioClip> Audio = new Dictionary<uint, AudioClip>();
        public readonly Dictionary<uint, string> EventNames = new Dictionary<uint, string>();
    }

    /// <summary>Turns a <see cref="CinematicSequence"/> into the library's asset blob.</summary>
    public static unsafe class CineCooker
    {
        const int MaxDepth = 16;

        public static uint NameId(string name)
        {
            uint h = 2166136261u;
            foreach (byte b in System.Text.Encoding.UTF8.GetBytes(name ?? "")) { h ^= b; h *= 16777619u; }
            return h;
        }

        public static CookedSequence Cook(CinematicSequence asset) => Cook(asset, 0);

        static CookedSequence Cook(CinematicSequence asset, int depth)
        {
            if (!asset) throw new ArgumentNullException(nameof(asset));
            if (depth > MaxDepth) throw new InvalidOperationException("Sequences nest too deeply (or in a cycle).");

            var cooked = new CookedSequence();
            var bindings = new List<AgesCineBindingDesc>();
            var tracks = new List<AgesCineTrackDesc>();
            var sections = new List<AgesCineSectionDesc>();
            var channels = new List<AgesCineChannelDesc>();
            var keys = new List<AgesCineKey>();
            var events = new List<AgesCineEventKey>();
            var clips = new List<AgesCineClipDesc>();
            var subs = new List<AgesCineSubDesc>();

            foreach (var b in asset.bindings)
                bindings.Add(new AgesCineBindingDesc
                {
                    name_id = NameId(b.name), flags = b.spawnable ? AgesCineH.AGES_CINE_BINDING_SPAWNABLE : 0u,
                    parent = b.parent,
                });

            foreach (var t in asset.tracks)
            {
                var track = new AgesCineTrackDesc
                {
                    type = (int)t.type,
                    flags = (t.muted ? AgesCineH.AGES_CINE_TRACK_MUTED : 0u)
                          | (t.exclusiveRows ? AgesCineH.AGES_CINE_TRACK_EXCLUSIVE_ROWS : 0u)
                          | (t.additiveLayer ? AgesCineH.AGES_CINE_TRACK_ADDITIVE_LAYER : 0u),
                    binding = t.binding,
                    property_id = string.IsNullOrEmpty(t.propertyName) ? 0u : NameId(t.propertyName),
                    first_section = (uint)sections.Count,
                    section_count = (uint)t.sections.Count,
                    order = t.layerOrder,
                    layer_mask_id = (uint)t.layerMaskId,
                };
                tracks.Add(track);
                foreach (var s in t.sections)
                {
                    var section = new AgesCineSectionDesc
                    {
                        start_tick = s.startTick, end_tick = s.endTick, order = s.order, row = s.row,
                        flags = (s.active ? 0u : AgesCineH.AGES_CINE_SECTION_INACTIVE)
                              | (s.repeatEvent ? AgesCineH.AGES_CINE_SECTION_REPEATER : 0u),
                        blend = (int)s.blend, completion = (int)s.completion,
                        ease_in_ticks = s.easeInTicks, ease_out_ticks = s.easeOutTicks,
                        ease_in_curve = s.easeInCurve, ease_out_curve = s.easeOutCurve,
                        first_channel = (uint)channels.Count, weight_channel = -1, payload = -1,
                    };
                    if (t.type == CineTrackType.Event)
                        AddEvents(s, cooked, channels, events);
                    else
                        foreach (var c in s.channels) AddChannel(t.type, c, channels, keys);
                    section.channel_count = (uint)channels.Count - section.first_channel;

                    if (t.type == CineTrackType.Animation || t.type == CineTrackType.Audio)
                    {
                        section.payload = clips.Count;
                        clips.Add(Clip(t.type, s, cooked, (uint)clips.Count + 1));
                    }
                    else if (t.type == CineTrackType.CameraCut) section.payload = s.cameraBinding;
                    else if (t.type == CineTrackType.Sequence)
                    {
                        var child = Cook(s.sequence, depth + 1);
                        cooked.Children.Add(child);
                        Merge(cooked, child);
                        section.payload = subs.Count;
                        subs.Add(new AgesCineSubDesc
                        {
                            content_hash = child.ContentHash, start_offset_ticks = s.clipStartOffsetTicks,
                            first_loop_offset_ticks = s.clipFirstLoopOffsetTicks, play_rate = s.playRate,
                            flags = s.loopSequence ? AgesCineH.AGES_CINE_SUB_LOOP : 0u, bias = s.bias,
                            end_offset_ticks = s.clipEndOffsetTicks,
                        });
                    }
                    sections.Add(section);
                }
            }

            var desc = new AgesCineSequenceDesc
            {
                size = (uint)sizeof(AgesCineSequenceDesc), version = 1,
                tick_rate = new AgesCineRate { num = asset.tickRate.x, den = asset.tickRate.y },
                display_rate = new AgesCineRate { num = asset.displayRate.x, den = asset.displayRate.y },
                start_tick = asset.startTick, end_tick = asset.endTick,
            };
            var a0 = bindings.ToArray(); var a1 = tracks.ToArray(); var a2 = sections.ToArray();
            var a3 = channels.ToArray(); var a4 = keys.ToArray(); var a5 = events.ToArray();
            var a6 = clips.ToArray(); var a7 = subs.ToArray();
            fixed (AgesCineBindingDesc* p0 = a0)
            fixed (AgesCineTrackDesc* p1 = a1)
            fixed (AgesCineSectionDesc* p2 = a2)
            fixed (AgesCineChannelDesc* p3 = a3)
            fixed (AgesCineKey* p4 = a4)
            fixed (AgesCineEventKey* p5 = a5)
            fixed (AgesCineClipDesc* p6 = a6)
            fixed (AgesCineSubDesc* p7 = a7)
            {
                desc.bindings = View(p0, a0.Length, sizeof(AgesCineBindingDesc));
                desc.tracks = View(p1, a1.Length, sizeof(AgesCineTrackDesc));
                desc.sections = View(p2, a2.Length, sizeof(AgesCineSectionDesc));
                desc.channels = View(p3, a3.Length, sizeof(AgesCineChannelDesc));
                desc.keys = View(p4, a4.Length, sizeof(AgesCineKey));
                desc.event_keys = View(p5, a5.Length, sizeof(AgesCineEventKey));
                desc.clips = View(p6, a6.Length, sizeof(AgesCineClipDesc));
                desc.subs = View(p7, a7.Length, sizeof(AgesCineSubDesc));
                cooked.Blob = Write(desc);
            }
            // content_hash sits after magic, version and total_size (ages_asset_header).
            cooked.ContentHash = BitConverter.ToUInt64(cooked.Blob, 16);
            return cooked;
        }

        static AgesCview View(void* data, int count, int stride) =>
            new AgesCview { data = data, count = (ulong)count, stride = (uint)stride };

        static byte[] Write(AgesCineSequenceDesc desc)
        {
            var handle = CineSystem.Handle;
            if (!handle.IsAttached) handle.Open(); // the cooker may run before anything else opened the library
            ulong size = 0;
            int r = handle.Api.sequence_cook(handle.Context, &desc, null, 0, &size);
            if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) AgesCore.Check(r, "sequence_cook");
            var blob = new byte[checked((int)size)];
            fixed (byte* p = blob)
                AgesCore.Check(handle.Api.sequence_cook(handle.Context, &desc, p, size, &size), "sequence_cook");
            return blob;
        }

        // Stepped for the discrete track types, curves otherwise.
        static void AddChannel(CineTrackType type, CineChannel c, List<AgesCineChannelDesc> channels,
                               List<AgesCineKey> keys)
        {
            bool stepped = type == CineTrackType.Bool || type == CineTrackType.Integer || type == CineTrackType.Byte
                || type == CineTrackType.Name || type == CineTrackType.Visibility;
            channels.Add(new AgesCineChannelDesc
            {
                kind = type == CineTrackType.AudioTrigger ? AgesCineH.AGES_CINE_CHANNEL_TRIGGER
                     : stepped ? AgesCineH.AGES_CINE_CHANNEL_STEPPED : AgesCineH.AGES_CINE_CHANNEL_CURVE,
                flags = c.hasDefault ? AgesCineH.AGES_CINE_CHANNEL_HAS_DEFAULT : 0u,
                pre_extrap = (int)c.preExtrapolation, post_extrap = (int)c.postExtrapolation,
                default_value = c.defaultValue, first_key = (uint)keys.Count, key_count = (uint)c.keys.Count,
            });
            var sorted = new List<CineKey>(c.keys);
            sorted.Sort((a, b) => a.tick.CompareTo(b.tick));
            foreach (var k in sorted)
                keys.Add(new AgesCineKey
                {
                    tick = k.tick, flags = k.Flags, arrive_tangent = k.arriveTangent, leave_tangent = k.leaveTangent,
                    arrive_weight = k.arriveWeight, leave_weight = k.leaveWeight, value = k.value,
                });
        }

        static void AddEvents(CineSection s, CookedSequence cooked, List<AgesCineChannelDesc> channels,
                              List<AgesCineEventKey> events)
        {
            channels.Add(new AgesCineChannelDesc
            {
                kind = AgesCineH.AGES_CINE_CHANNEL_EVENT, first_key = (uint)events.Count,
                key_count = (uint)s.events.Count,
            });
            var sorted = new List<CineEventKey>(s.events);
            sorted.Sort((a, b) => a.tick.CompareTo(b.tick));
            foreach (var e in sorted)
            {
                uint id = NameId(e.eventName);
                cooked.EventNames[id] = e.eventName;
                events.Add(new AgesCineEventKey
                {
                    tick = e.tick, event_id = id, payload_int = e.intValue, payload_float = e.floatValue,
                });
            }
        }

        static AgesCineClipDesc Clip(CineTrackType type, CineSection s, CookedSequence cooked, uint fallbackId)
        {
            UnityEngine.Object clip = type == CineTrackType.Animation
                ? (UnityEngine.Object)s.animationClip : s.audioClip;
            // Stable across recooks: from the clip's name, never zero.
            uint id = clip ? NameId(clip.name) : fallbackId;
            float length = 0f;
            if (type == CineTrackType.Animation && s.animationClip)
            {
                cooked.Animations[id] = s.animationClip;
                length = s.animationClip.length;
            }
            else if (type == CineTrackType.Audio && s.audioClip)
            {
                cooked.Audio[id] = s.audioClip;
                length = s.audioClip.length;
            }
            return new AgesCineClipDesc
            {
                clip_id = id, slot_id = NameId(s.slotName),
                flags = (s.reverse ? AgesCineH.AGES_CINE_CLIP_REVERSE : 0u)
                      | (s.loop ? AgesCineH.AGES_CINE_CLIP_LOOP : 0u),
                start_offset_ticks = s.clipStartOffsetTicks, end_offset_ticks = s.clipEndOffsetTicks,
                first_loop_offset_ticks = s.clipFirstLoopOffsetTicks, play_rate = s.playRate,
                duration_seconds = Mathf.Max(length, 0.001f),
            };
        }

        static void Merge(CookedSequence into, CookedSequence child)
        {
            foreach (var kv in child.Animations) into.Animations[kv.Key] = kv.Value;
            foreach (var kv in child.Audio) into.Audio[kv.Key] = kv.Value;
            foreach (var kv in child.EventNames) into.EventNames[kv.Key] = kv.Value;
        }
    }
}
