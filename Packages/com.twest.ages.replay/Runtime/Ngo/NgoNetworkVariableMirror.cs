// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using Unity.Collections;
using Unity.Netcode;
using UnityEngine;

namespace Ages.Replay.Ngo
{
    /// <summary>
    /// On a proxy: holds copies of the recorded NetworkVariables (never networked, never
    /// spawned) and decodes playback values into them. Visual code reads them from here.
    /// </summary>
    [AddComponentMenu("AGES/Replay/NGO Network Variable Mirror")]
    [Icon("Packages/com.twest.ages.replay/Editor/Icons/ReplayProxy.png")]
    [HelpURL("Packages/com.twest.ages.replay/Documentation~/index.md")]
    public sealed class NgoNetworkVariableMirror : MonoBehaviour, IReplayChannelReceiver
    {
        [Tooltip("The recorded NetworkBehaviour types, in channel order (assembly qualified names).")]
        public string[] behaviourTypes = Array.Empty<string>();

        sealed class Behaviour
        {
            public uint channel;
            public Type type;
            public FieldInfo[] fields;
            public NetworkVariableBase[] values;
        }

        List<Behaviour> _behaviours;

        /// <summary>Raised after a behaviour's variables were updated.</summary>
        public event Action<Type> Changed;

        /// <summary>Sets what the mirror holds from the behaviours of the source object.</summary>
        public void Configure(IEnumerable<NetworkBehaviour> behaviours)
        {
            behaviourTypes = behaviours.Select(b => b.GetType().AssemblyQualifiedName).ToArray();
            _behaviours = null;
        }

        List<Behaviour> Behaviours
        {
            get
            {
                if (_behaviours != null) return _behaviours;
                _behaviours = new List<Behaviour>();
                for (int i = 0; i < behaviourTypes.Length; i++)
                {
                    var type = Type.GetType(behaviourTypes[i]);
                    if (type == null)
                    {
                        Debug.LogWarning($"[ages:replay] {name}: the type {behaviourTypes[i]} no longer exists; regenerate this proxy", this);
                        continue;
                    }
                    var fields = NgoVariableCache.FieldsOf(type);
                    _behaviours.Add(new Behaviour
                    {
                        channel = AgesCore.NameId(NgoVariableCache.ChannelName(type, i)),
                        type = type,
                        fields = fields,
                        values = fields.Select(f => Create(f.FieldType)).ToArray(),
                    });
                }
                return _behaviours;
            }
        }

        static NetworkVariableBase Create(Type type)
        {
            // NetworkVariable<T> has no parameterless constructor, only all-optional ones.
            var ctor = type.GetConstructors().OrderBy(c => c.GetParameters().Length).First();
            var args = ctor.GetParameters().Select(p => p.HasDefaultValue ? p.DefaultValue : null).ToArray();
            return (NetworkVariableBase)ctor.Invoke(args);
        }

        public unsafe void OnReplayChannel(uint channel, ReadOnlySpan<byte> data)
        {
            foreach (var b in Behaviours)
            {
                if (b.channel != channel) continue;
                fixed (byte* p = data)
                {
                    var reader = new FastBufferReader(p, Allocator.None, data.Length);
                    try
                    {
                        foreach (var v in b.values) v.ReadField(reader);
                    }
                    catch (OverflowException)
                    {
                        Debug.LogWarning($"[ages:replay] {name}: the recorded variables of {b.type.Name} don't match its fields", this);
                    }
                    finally { reader.Dispose(); }
                }
                Changed?.Invoke(b.type);
                return;
            }
        }

        /// <summary>The mirrored variable of a field, e.g. Get&lt;NetworkVariable&lt;int&gt;&gt;("health").</summary>
        public TVariable Get<TVariable>(string fieldName) where TVariable : NetworkVariableBase
        {
            foreach (var b in Behaviours)
                for (int i = 0; i < b.fields.Length; i++)
                    if (b.fields[i].Name == fieldName && b.values[i] is TVariable v)
                        return v;
            return null;
        }

        /// <summary>Every mirrored variable as "Behaviour.field".</summary>
        public IEnumerable<(string name, NetworkVariableBase variable)> Variables =>
            Behaviours.SelectMany(b => b.fields.Select((f, i) => ($"{b.type.Name}.{f.Name}", b.values[i])));

        void OnDestroy()
        {
            if (_behaviours == null) return;
            foreach (var b in _behaviours)
            foreach (var v in b.values)
                v.Dispose();
        }
    }
}
