// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Cine.Editor
{
    /// <summary>The checks shared by the inspectors and the debugger window.</summary>
    internal static class CinematicChecks
    {
        public static IEnumerable<AgesIssue> Sequence(CinematicSequence s)
        {
            if (s.TicksPerSecond <= 0)
                yield return AgesIssue.Error("The tick rate must be positive, for example 24000 / 1.", s).At("tickRate")
                    .WithFix("Use 24000 / 1", () =>
                    {
                        Undo.RecordObject(s, "Fix tick rate");
                        s.tickRate = new Vector2Int(24000, 1);
                        EditorUtility.SetDirty(s);
                    });
            if (s.endTick <= s.startTick)
                yield return AgesIssue.Error("The end tick must be after the start tick.", s).At("endTick")
                    .WithFix("End one second after the start", () =>
                    {
                        Undo.RecordObject(s, "Fix sequence range");
                        s.endTick = s.startTick + (int)Math.Max(1, s.TicksPerSecond);
                        EditorUtility.SetDirty(s);
                    });
            for (int b = 0; b < s.bindings.Count; b++)
                if (s.bindings[b].parent >= b)
                {
                    int bi = b;
                    yield return AgesIssue.Error($"Binding '{s.bindings[b].name}' needs a parent listed before it, or -1.", s)
                        .At("bindings")
                        .WithFix("Make it a top-level binding", () =>
                        {
                            Undo.RecordObject(s, "Fix binding parent");
                            var fixedBinding = s.bindings[bi];
                            fixedBinding.parent = -1;
                            s.bindings[bi] = fixedBinding;
                            EditorUtility.SetDirty(s);
                        });
                }
            for (int t = 0; t < s.tracks.Count; t++)
            {
                var track = s.tracks[t];
                if (track.binding >= s.bindings.Count)
                    yield return AgesIssue.Error($"Track {t} ({track.type}) points at a binding that does not exist: pick another Binding for the track, or clear it.", s)
                        .At("tracks")
                        .WithFix("Clear the track's binding", () =>
                        {
                            Undo.RecordObject(s, "Clear track binding");
                            track.binding = -1;
                            EditorUtility.SetDirty(s);
                        });
                for (int i = 0; i < track.sections.Count; i++)
                {
                    var section = track.sections[i];
                    string where = $"Track {t} ({track.type}), section {i}";
                    if (section.endTick <= section.startTick)
                        yield return AgesIssue.Error($"{where} ends before it starts.", s).At("tracks")
                            .WithFix("Make it one second long", () =>
                            {
                                Undo.RecordObject(s, "Fix section length");
                                section.endTick = section.startTick + (int)Math.Max(1, s.TicksPerSecond);
                                EditorUtility.SetDirty(s);
                            });
                    if (track.type == CineTrackType.Animation && !section.animationClip)
                        yield return AgesIssue.Warning($"{where} has no animation clip: assign one in the section or delete the section.", s).At("tracks");
                    if (track.type == CineTrackType.Audio && !section.audioClip)
                        yield return AgesIssue.Warning($"{where} has no audio clip: assign one in the section or delete the section.", s).At("tracks");
                    if (track.type == CineTrackType.Sequence && !section.sequence)
                        yield return AgesIssue.Error($"{where} has no nested sequence: assign one in the section or delete the section.", s).At("tracks");
                    if (track.type == CineTrackType.Sequence && section.sequence == s)
                        yield return AgesIssue.Error($"{where} nests the sequence inside itself.", s).At("tracks")
                            .WithFix("Clear the nested sequence", () =>
                            {
                                Undo.RecordObject(s, "Clear nested sequence");
                                section.sequence = null;
                                EditorUtility.SetDirty(s);
                            });
                    foreach (var channel in section.channels)
                        for (int k = 1; k < channel.keys.Count; k++)
                            if (channel.keys[k].tick <= channel.keys[k - 1].tick)
                            {
                                var keys = channel.keys;
                                yield return AgesIssue.Error($"{where} has keys out of order.", s).At("tracks")
                                    .WithFix("Sort keys by time", () =>
                                    {
                                        Undo.RecordObject(s, "Sort cinematic keys");
                                        keys.Sort((a, b) => a.tick.CompareTo(b.tick));
                                        EditorUtility.SetDirty(s);
                                    });
                                break;
                            }
                }
            }
        }

        public static IEnumerable<AgesIssue> Player(CinematicPlayer player)
        {
            if (!player.sequence)
            {
                yield return AgesIssue.Warning("Assign a Cinematic Sequence.", player).WithAssignOrCreateAsset<CinematicSequence>(player, "sequence");
                yield break;
            }
            foreach (var binding in player.sequence.bindings)
            {
                var name = binding.name;
                if (player.Resolve(CineCooker.NameId(name))) continue;
                var message = binding.spawnable
                    ? $"Binding '{name}' has no prefab to spawn."
                    : $"Binding '{name}' has no scene object.";
                var issue = AgesIssue.Warning(message, player).At("bindings");
                if (!player.bindings.Exists(b => b.name == name))
                    issue.WithFix("Add entry", () =>
                    {
                        Undo.RecordObject(player, "Add cinematic binding");
                        player.bindings.Add(new CinematicPlayer.Binding { name = name });
                        EditorUtility.SetDirty(player);
                    });
                yield return issue;
            }
        }
    }
}
