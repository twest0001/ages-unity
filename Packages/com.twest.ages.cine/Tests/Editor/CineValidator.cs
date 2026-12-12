// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Cine.Tests
{
    /// <summary>
    /// The batch check of the cinematics package:
    ///   -executeMethod Ages.Cine.Tests.CineValidator.Run
    /// Cooks a built sequence into the native library, audits the editor tools and opens each window.
    /// </summary>
    public static unsafe class CineValidator
    {
        public static void Run()
        {
            int failures = RunChecks();
            Debug.Log(failures == 0 ? "AGES-PASS cine package" : $"AGES-FAIL cine package | {failures} failed");
            if (Application.isBatchMode) EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>The checks without the exit, so a larger batch run can include them.</summary>
        public static int RunChecks()
        {
            int failures = 0;
            failures += Item("cook and link", CookAndLink);
            if (!AgesEditorAudit.Print("com.twest.ages.cine")) failures++;
            if (!AgesWindowCapture.OpenEachWindow()) failures++;
            return failures;
        }

        static int Item(string name, Action body)
        {
            try
            {
                body();
                Debug.Log($"AGES-PASS cine {name}");
                return 0;
            }
            catch (Exception e)
            {
                Debug.LogError($"AGES-FAIL cine {name} | {e.Message}");
                return 1;
            }
        }

        static void Expect(bool condition, string what)
        {
            if (!condition) throw new InvalidOperationException(what);
        }

        // A sequence with one animated float and one event: it cooks, registers and links to one slot.
        static void CookAndLink()
        {
            var sequence = ScriptableObject.CreateInstance<CinematicSequence>();
            try
            {
                sequence.bindings.Add(new CineBinding { name = "actor", parent = -1 });
                var channel = new CineChannel();
                channel.keys.Add(new CineKey { tick = 0, value = 0, interpolation = CineInterpolation.Linear });
                channel.keys.Add(new CineKey { tick = 24000, value = 1, interpolation = CineInterpolation.Linear });
                var section = new CineSection { endTick = 48000 };
                section.channels.Add(channel);
                var track = new CineTrack { type = CineTrackType.Float, binding = 0, propertyName = "glow" };
                track.sections.Add(section);
                sequence.tracks.Add(track);
                var events = new CineSection { endTick = 48000 };
                events.events.Add(new CineEventKey { tick = 12000, eventName = "go" });
                var eventTrack = new CineTrack { type = CineTrackType.Event };
                eventTrack.sections.Add(events);
                sequence.tracks.Add(eventTrack);

                Expect(CineSystem.TryOpen(), "the cine library did not load");
                var cooked = CineCooker.Cook(sequence);
                Expect(cooked.EventNames.ContainsKey(CineCooker.NameId("go")), "the event name was not recorded");

                var handle = CineSystem.Handle;
                handle.Complete();
                fixed (byte* blob = cooked.Blob)
                    AgesCore.Check(handle.Api.asset_register(handle.Context, cooked.ContentHash, blob,
                                                             (ulong)cooked.Blob.Length), "asset_register");
                try
                {
                    var info = new AgesCineAssetInfo { size = (uint)sizeof(AgesCineAssetInfo), version = 1 };
                    AgesCore.Check(handle.Api.asset_info(handle.Context, cooked.ContentHash, &info), "asset_info");
                    Expect(info.linked == 1, "the sequence did not link");
                    Expect(info.slot_count == 1, $"expected 1 slot, got {info.slot_count}");
                }
                finally
                {
                    handle.Api.asset_unregister(handle.Context, cooked.ContentHash);
                }
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(sequence);
            }
        }
    }
}
