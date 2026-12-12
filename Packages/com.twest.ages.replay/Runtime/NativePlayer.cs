// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;

namespace Ages.Replay
{
    /// <summary>One native player: owns the handle and checks every result. Main thread only.</summary>
    public sealed unsafe class NativePlayer : IDisposable
    {
        AgesReplayPlayer _handle;

        public AgesReplayPlayer Handle => _handle;
        public bool IsAlive => _handle.id != 0 && ReplaySystem.Handle.IsAttached;
        public readonly uint Source;

        static SystemHandle<AgesReplayApi> System => ReplaySystem.Handle;
        static void* Ctx => System.Context;

        public NativePlayer(AgesReplayPlayerDesc desc)
        {
            ReplaySystem.Open();
            desc.size = (uint)sizeof(AgesReplayPlayerDesc);
            desc.version = AgesReplayH.AGES_REPLAY_PLAYER_DESC_VERSION;
            Source = desc.source;
            AgesReplayPlayer h;
            int r = System.Api.create_player(Ctx, &desc, &h);
            AgesHost.DrainLog();
            AgesCore.Check(r, "create_player");
            _handle = h;
            ReplaySystem.LivePlayers++;
        }

        /// <summary>The library copies the bytes, so they survive a hot-swap with the player's state.</summary>
        public void SetSourceMemory(byte[] data)
        {
            fixed (byte* p = data)
            {
                int r = System.Api.set_source_memory(Ctx, _handle, p, (ulong)data.Length, AgesReplayH.AGES_REPLAY_MEMF_COPY);
                AgesHost.DrainLog();
                AgesCore.Check(r, "set_source_memory");
            }
        }

        /// <summary>Appends the byte ranges the player wants.</summary>
        public void GetRequests(List<AgesReplayReadRequest> into)
        {
            into.Clear();
            uint n = 0;
            int r = System.Api.get_requests(Ctx, _handle, null, 0, &n);
            if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
            {
                var requests = new NativeArray<AgesReplayReadRequest>((int)n, Allocator.Temp);
                var p = (AgesReplayReadRequest*)requests.GetUnsafePtr();
                r = System.Api.get_requests(Ctx, _handle, p, n, &n);
                for (int i = 0; r >= 0 && i < n; i++) into.Add(p[i]);
            }
            AgesCore.Check(r, "get_requests");
        }

        public void Provide(uint id, byte[] data, int length)
        {
            fixed (byte* p = data)
            {
                int r = System.Api.provide(Ctx, _handle, id, p, (ulong)length);
                AgesHost.DrainLog();
                // A bad file moves the player to its failed state; that is reported through get_state.
                if (r < 0 && r != AgesAbiH.AGES_ERR_CORRUPT_DATA && r != AgesAbiH.AGES_ERR_VERSION &&
                    r != AgesAbiH.AGES_ERR_NOT_FOUND)
                    AgesCore.Check(r, "provide");
            }
        }

        /// <summary>advance/seek/jump_to_live; returns the result code (PENDING and ENDED are positive).</summary>
        public int Advance(double dt) => Drained(System.Api.advance(Ctx, _handle, dt));
        public int Seek(double time) => Drained(System.Api.seek(Ctx, _handle, time));
        public int JumpToLive() => Drained(System.Api.jump_to_live(Ctx, _handle));

        static int Drained(int r)
        {
            AgesHost.DrainLog();
            return r;
        }

        public AgesReplayPlayerState State()
        {
            var s = new AgesReplayPlayerState
            {
                size = (uint)sizeof(AgesReplayPlayerState),
                version = AgesReplayH.AGES_REPLAY_PLAYER_STATE_VERSION,
            };
            AgesCore.Check(System.Api.get_state(Ctx, _handle, &s), "get_state");
            return s;
        }

        public bool TryGetInfo(out AgesReplayInfo info)
        {
            var i = new AgesReplayInfo { size = (uint)sizeof(AgesReplayInfo), version = AgesReplayH.AGES_REPLAY_INFO_VERSION };
            int r = System.Api.get_info(Ctx, _handle, &i);
            info = i;
            return r == AgesAbiH.AGES_OK;
        }

        public bool TryGetClass(uint index, out AgesReplayClassInfo info, out AgesReplayChannelDesc[] channels)
        {
            var desc = stackalloc AgesReplayChannelDesc[(int)AgesReplayFormatH.AGES_REPLAY_MAX_CHANNELS];
            AgesReplayClassInfo i;
            int r = System.Api.get_class(Ctx, _handle, index, &i, desc, AgesReplayFormatH.AGES_REPLAY_MAX_CHANNELS);
            if (r < 0)
            {
                info = default;
                channels = null;
                return false;
            }
            info = i;
            channels = new AgesReplayChannelDesc[i.channel_count];
            for (int c = 0; c < channels.Length; c++) channels[c] = desc[c];
            return true;
        }

        /// <summary>A string of the file, or null when it is not there.</summary>
        public string Text(uint what, uint index)
        {
            var buffer = stackalloc byte[(int)AgesReplayFormatH.AGES_REPLAY_MAX_STRING_BYTES + 1];
            uint length;
            int r = System.Api.get_text(Ctx, _handle, what, index, buffer, AgesReplayFormatH.AGES_REPLAY_MAX_STRING_BYTES + 1, &length);
            return r < 0 ? null : AgesCore.FromUtf8(buffer, (int)length);
        }

        public void KeyframeTimes(List<double> into)
        {
            into.Clear();
            uint n = 0;
            int r = System.Api.get_keyframe_times(Ctx, _handle, null, 0, &n);
            if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) return;
            var times = new NativeArray<double>((int)n, Allocator.Temp);
            var p = (double*)times.GetUnsafePtr();
            if (System.Api.get_keyframe_times(Ctx, _handle, p, n, &n) >= 0)
                for (int i = 0; i < n; i++) into.Add(p[i]);
        }

        public void Markers(List<ReplayMarker> into)
        {
            into.Clear();
            uint n = 0;
            int r = System.Api.get_markers(Ctx, _handle, null, null, 0, &n);
            if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) return;
            var infos = new NativeArray<AgesReplayMarkerInfo>((int)n, Allocator.Temp);
            var p = (AgesReplayMarkerInfo*)infos.GetUnsafePtr();
            if (System.Api.get_markers(Ctx, _handle, null, p, n, &n) < 0) return;
            for (int i = 0; i < n; i++)
                into.Add(new ReplayMarker
                {
                    Index = p[i].index,
                    Start = p[i].time_start_s,
                    End = p[i].time_end_s,
                    DataSize = p[i].data_size,
                    Name = Text(AgesReplayH.AGES_REPLAY_TEXT_MARKER_NAME, p[i].index),
                    Group = Text(AgesReplayH.AGES_REPLAY_TEXT_MARKER_GROUP, p[i].index),
                    Meta = Text(AgesReplayH.AGES_REPLAY_TEXT_MARKER_META, p[i].index),
                });
        }

        /// <summary>A marker's payload, or null while a file source has not delivered it.</summary>
        public byte[] MarkerData(uint index)
        {
            ulong size = 0;
            int r = System.Api.read_marker_data(Ctx, _handle, index, null, 0, &size);
            if (r == AgesAbiH.AGES_OK && size == 0) return Array.Empty<byte>();
            if (r != AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL) return null;
            var data = new byte[size];
            fixed (byte* p = data)
                r = System.Api.read_marker_data(Ctx, _handle, index, p, size, &size);
            return r == AgesAbiH.AGES_OK ? data : null;
        }

        public void Changes(NativeList<AgesReplayChange> into)
        {
            into.Clear();
            uint n = 0;
            int r = System.Api.get_changes(Ctx, _handle, null, 0, &n);
            if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
            {
                into.Resize((int)n, NativeArrayOptions.UninitializedMemory);
                r = System.Api.get_changes(Ctx, _handle, into.GetUnsafePtr(), n, &n);
            }
            AgesCore.Check(r, "get_changes");
        }

        public void Events(NativeList<AgesReplayEventOut> into)
        {
            into.Clear();
            uint n = 0;
            int r = System.Api.get_events(Ctx, _handle, null, 0, &n);
            if (r == AgesAbiH.AGES_ERR_BUFFER_TOO_SMALL)
            {
                into.Resize((int)n, NativeArrayOptions.UninitializedMemory);
                r = System.Api.get_events(Ctx, _handle, into.GetUnsafePtr(), n, &n);
            }
            AgesCore.Check(r, "get_events");
        }

        /// <summary>The last applied value of one channel of one object.</summary>
        public int ReadValue(uint slot, uint channel, byte* into, int capacity, out int size)
        {
            uint s = 0;
            int r = System.Api.read_value(Ctx, _handle, slot, channel, into, (uint)capacity, &s);
            size = (int)s;
            return r;
        }

        public bool TryFindSlot(ulong key, out uint slot)
        {
            uint s;
            int r = System.Api.find_slot(Ctx, _handle, key, &s);
            slot = s;
            return r >= 0;
        }

        public void Dispose()
        {
            if (_handle.id == 0) return;
            if (ReplaySystem.Handle.IsAttached)
            {
                System.Api.destroy_player(Ctx, _handle);
                ReplaySystem.LivePlayers--;
                AgesHost.DrainLog();
            }
            _handle = default;
        }
    }
}
