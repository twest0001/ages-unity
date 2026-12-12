// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Reflection;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Replay
{
    /// <summary>
    /// A component that records and restores one value of its own: put it on a
    /// ReplayRecordable object (and on its proxy) for state a field binding can't reach.
    /// </summary>
    public interface IReplayChannelCodec<T> where T : unmanaged
    {
        string ChannelName { get; }
        T CaptureValue();
        void ApplyValue(in T value);
    }

    /// <summary>Gets playback values on a proxy: fixed and variable channels other than the transform.</summary>
    public interface IReplayChannelReceiver
    {
        /// <param name="channel">AgesCore.NameId of the channel's name.</param>
        void OnReplayChannel(uint channel, ReadOnlySpan<byte> data);
    }

    /// <summary>One recorded field or property of a component.</summary>
    [Serializable]
    public struct ReplayChannelBinding
    {
        [Tooltip("Component whose field or property is recorded.")]
        public Component target;
        [Tooltip("A field or property of an unmanaged type (float, int, bool, enum, Vector3, Color, your own structs).")]
        public string member;

        public string ChannelName => target == null ? member : $"{target.GetType().Name}.{member}";
    }

    /// <summary>Reads and writes one unmanaged value as bytes.</summary>
    public abstract unsafe class ReplayValueAccessor
    {
        public string Name { get; protected set; }
        public int Size { get; protected set; }
        public ReplayInterp Interp { get; protected set; }
        public abstract void Read(byte* into);
        public abstract void Write(byte* from);

        static ReplayInterp InterpFor(Type t) =>
            t == typeof(float) || t == typeof(Vector2) || t == typeof(Vector3) || t == typeof(Vector4) || t == typeof(Color)
                ? ReplayInterp.Float32 : ReplayInterp.Step;

        /// <summary>Why <paramref name="binding"/> can't be recorded, or null.</summary>
        public static string Check(ReplayChannelBinding binding, out Type valueType)
        {
            valueType = null;
            if (binding.target == null) return "no target component";
            if (string.IsNullOrEmpty(binding.member)) return "no member name";
            var type = binding.target.GetType();
            const BindingFlags F = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
            var field = type.GetField(binding.member, F);
            var prop = field == null ? type.GetProperty(binding.member, F) : null;
            if (field == null && prop == null) return $"{type.Name} has no field or property '{binding.member}'";
            if (prop != null && (!prop.CanRead || !prop.CanWrite)) return $"'{binding.member}' needs a getter and a setter";
            valueType = field != null ? field.FieldType : prop.PropertyType;
            if (!UnsafeUtility.IsUnmanaged(valueType)) return $"{valueType.Name} holds references; only unmanaged types are recorded";
            if (UnsafeUtility.SizeOf(valueType) > AgesReplayFormatH.AGES_REPLAY_MAX_FIXED_BYTES) return $"{valueType.Name} is too large";
            return null;
        }

        public static ReplayValueAccessor For(ReplayChannelBinding binding)
        {
            string why = Check(binding, out var type);
            if (why != null) throw new ArgumentException($"channel binding '{binding.ChannelName}': {why}");
            var a = (ReplayValueAccessor)Activator.CreateInstance(typeof(Member<>).MakeGenericType(type), binding.target, binding.member);
            a.Name = binding.ChannelName;
            a.Size = UnsafeUtility.SizeOf(type);
            a.Interp = InterpFor(type);
            return a;
        }

        /// <summary>The accessor for a component that implements IReplayChannelCodec, or null.</summary>
        public static ReplayValueAccessor ForCodec(Component component)
        {
            foreach (var i in component.GetType().GetInterfaces())
            {
                if (!i.IsGenericType || i.GetGenericTypeDefinition() != typeof(IReplayChannelCodec<>)) continue;
                var type = i.GetGenericArguments()[0];
                // The array matters: a lone Unity object would bind to CreateInstance(Type, bool nonPublic).
                var a = (ReplayValueAccessor)Activator.CreateInstance(typeof(Codec<>).MakeGenericType(type), new object[] { component });
                a.Size = UnsafeUtility.SizeOf(type);
                a.Interp = InterpFor(type);
                return a;
            }
            return null;
        }

        sealed class Member<T> : ReplayValueAccessor where T : unmanaged
        {
            readonly Func<T> _get;
            readonly Action<T> _set;

            public Member(Component target, string member)
            {
                const BindingFlags F = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
                var field = target.GetType().GetField(member, F);
                if (field != null)
                {
                    _get = () => (T)field.GetValue(target);
                    _set = v => field.SetValue(target, v);
                }
                else
                {
                    var prop = target.GetType().GetProperty(member, F);
                    _get = (Func<T>)Delegate.CreateDelegate(typeof(Func<T>), target, prop.GetGetMethod(true));
                    _set = (Action<T>)Delegate.CreateDelegate(typeof(Action<T>), target, prop.GetSetMethod(true));
                }
            }

            public override void Read(byte* into)
            {
                T v = _get();
                UnsafeUtility.MemCpy(into, &v, sizeof(T));
            }

            public override void Write(byte* from)
            {
                T v;
                UnsafeUtility.MemCpy(&v, from, sizeof(T));
                _set(v);
            }
        }

        sealed class Codec<T> : ReplayValueAccessor where T : unmanaged
        {
            readonly IReplayChannelCodec<T> _codec;

            public Codec(Component c)
            {
                _codec = (IReplayChannelCodec<T>)c;
                Name = _codec.ChannelName;
            }

            public override void Read(byte* into)
            {
                T v = _codec.CaptureValue();
                UnsafeUtility.MemCpy(into, &v, sizeof(T));
            }

            public override void Write(byte* from)
            {
                T v;
                UnsafeUtility.MemCpy(&v, from, sizeof(T));
                _codec.ApplyValue(v);
            }
        }
    }
}
