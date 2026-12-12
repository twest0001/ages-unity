// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Unity.Entities;
using UnityEngine;

namespace Ages.Replay.Entities
{
    /// <summary>Implement on a proxy component to get a recorded ghost component's values.</summary>
    public interface IReplayComponentReceiver<T> where T : unmanaged, IComponentData
    {
        void OnReplayComponent(in T value);
    }

    /// <summary>Hands the recorded component bytes of a ghost proxy to IReplayComponentReceiver components.</summary>
    [AddComponentMenu("AGES/Replay/Ghost Component Receiver")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayProxy.png")]
    [HelpURL(ReplayDocs.Url)]
    public sealed class GhostComponentReceiver : MonoBehaviour, IReplayChannelReceiver
    {
        abstract class Dispatcher
        {
            public abstract void Send(ReadOnlySpan<byte> data);
        }

        sealed class Dispatcher<T> : Dispatcher where T : unmanaged, IComponentData
        {
            readonly IReplayComponentReceiver<T> _target;
            public Dispatcher(IReplayComponentReceiver<T> target) => _target = target;

            public override void Send(ReadOnlySpan<byte> data)
            {
                if (data.Length != Unsafe.SizeOf<T>()) return;
                var value = MemoryMarshal.Read<T>(data);
                _target.OnReplayComponent(in value);
            }
        }

        Dictionary<uint, List<Dispatcher>> _dispatch;
        readonly Dictionary<uint, byte[]> _last = new Dictionary<uint, byte[]>();

        public void OnReplayChannel(uint channel, ReadOnlySpan<byte> data)
        {
            if (!_last.TryGetValue(channel, out var copy) || copy.Length != data.Length) _last[channel] = copy = new byte[data.Length];
            data.CopyTo(copy);
            _dispatch ??= Build();
            if (!_dispatch.TryGetValue(channel, out var targets)) return;
            foreach (var t in targets) t.Send(data);
        }

        /// <summary>The last recorded value of a component on this proxy.</summary>
        public bool TryGet<T>(out T value) where T : unmanaged, IComponentData
        {
            value = default;
            if (!_last.TryGetValue(AgesCore.NameId(GhostReplayConfig.ChannelName(typeof(T))), out var bytes) ||
                bytes.Length != Unsafe.SizeOf<T>()) return false;
            value = MemoryMarshal.Read<T>(bytes);
            return true;
        }

        Dictionary<uint, List<Dispatcher>> Build()
        {
            var map = new Dictionary<uint, List<Dispatcher>>();
            foreach (var behaviour in GetComponents<MonoBehaviour>())
            {
                if (behaviour == null) continue;
                foreach (var face in behaviour.GetType().GetInterfaces())
                {
                    if (!face.IsGenericType || face.GetGenericTypeDefinition() != typeof(IReplayComponentReceiver<>)) continue;
                    var type = face.GetGenericArguments()[0];
                    uint id = AgesCore.NameId(GhostReplayConfig.ChannelName(type));
                    if (!map.TryGetValue(id, out var list)) map[id] = list = new List<Dispatcher>();
                    // The array matters: a lone Unity object would bind to CreateInstance(Type, bool nonPublic).
                    list.Add((Dispatcher)Activator.CreateInstance(typeof(Dispatcher<>).MakeGenericType(type), new object[] { behaviour }));
                }
            }
            return map;
        }
    }
}
