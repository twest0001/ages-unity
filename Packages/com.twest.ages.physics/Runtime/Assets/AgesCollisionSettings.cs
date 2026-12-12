// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Physics
{
    /// <summary>
    /// A named way of filtering: the channel a shape is in, the channels it blocks and
    /// the channels it only overlaps. Two shapes collide only when each blocks the
    /// other's channel.
    /// </summary>
    [Serializable]
    public struct AgesCollisionPreset
    {
        [Tooltip("Name of the collision preset.")]
        public string name;
        [Range(0, 63)] public int channel;
        [Tooltip("Channels this preset blocks, one bit per channel.")]
        public ulong blockMask;
        [Tooltip("Channels this preset overlaps without blocking, one bit per channel.")]
        public ulong overlapMask;
        [Range(0, 63)] public int maskFilter;

        public AgesPhysFilter ToNative() => new AgesPhysFilter
        {
            block_mask = blockMask,
            overlap_mask = overlapMask,
            channel = (uint)channel,
            mask_filter = (uint)maskFilter,
        };
    }

    /// <summary>
    /// Project-wide collision channels and presets. Assign it in Project Settings >
    /// AGES > Physics, or on an AGES Physics World.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Physics/Collision Settings", fileName = "CollisionSettings")]
    [Icon("Packages/com.twest.ages.physics/Editor/Icons/CollisionSettings.png")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [Ages.EditorKit.AgesDefaultAsset("Physics")]
    public sealed class AgesCollisionSettings : ScriptableObject
    {
        public const int ChannelCount = 64;
        public const string DefaultStatic = "BlockAll";
        public const string DefaultDynamic = "PhysicsBody";

        public static class Channels
        {
            public const int WorldStatic = 0, WorldDynamic = 1, Character = 2, Visibility = 3, Camera = 4, PhysicsBody = 5;
        }

        [Tooltip("Names of the 64 collision channels.")]
        [SerializeField] string[] channelNames = DefaultChannelNames();
        [Tooltip("Collision presets that shapes can pick by name.")]
        public List<AgesCollisionPreset> presets = DefaultPresets();
        [Tooltip("Preset used by colliders left on 'Default', per Unity layer (32 entries). Empty entries use BlockAll / PhysicsBody.")]
        public string[] layerPresets = new string[32];

        public string ChannelName(int i)
        {
            if (channelNames != null && (uint)i < channelNames.Length && !string.IsNullOrEmpty(channelNames[i])) return channelNames[i];
            return $"Channel {i}";
        }

        public void SetChannelName(int i, string name)
        {
            if (channelNames == null || channelNames.Length != ChannelCount)
            {
                var grown = new string[ChannelCount];
                if (channelNames != null) Array.Copy(channelNames, grown, Mathf.Min(channelNames.Length, ChannelCount));
                channelNames = grown;
            }
            channelNames[i] = name;
        }

        /// <summary>Number of leading channels that have a name.</summary>
        public int NamedChannelCount
        {
            get
            {
                int n = 0;
                for (int i = 0; i < ChannelCount; i++)
                    if (channelNames != null && i < channelNames.Length && !string.IsNullOrEmpty(channelNames[i])) n = i + 1;
                return n;
            }
        }

        public bool TryGetPreset(string name, out AgesCollisionPreset preset)
        {
            foreach (var p in presets)
                if (p.name == name)
                {
                    preset = p;
                    return true;
                }
            preset = default;
            return false;
        }

        /// <summary>The preset a collider resolves to: its own, else the layer's, else the default for its body.</summary>
        public AgesCollisionPreset Resolve(string name, int layer, bool dynamic)
        {
            if (!string.IsNullOrEmpty(name) && TryGetPreset(name, out var p)) return p;
            if (layerPresets != null && (uint)layer < layerPresets.Length && !string.IsNullOrEmpty(layerPresets[layer]) &&
                TryGetPreset(layerPresets[layer], out p)) return p;
            if (TryGetPreset(dynamic ? DefaultDynamic : DefaultStatic, out p)) return p;
            return BuiltIn(dynamic);
        }

        /// <summary>What a collider uses when there is no settings asset: block everything.</summary>
        public static AgesCollisionPreset BuiltIn(bool dynamic) => new AgesCollisionPreset
        {
            name = dynamic ? DefaultDynamic : DefaultStatic,
            channel = dynamic ? Channels.PhysicsBody : Channels.WorldStatic,
            blockMask = ulong.MaxValue,
        };

        static string[] DefaultChannelNames()
        {
            var names = new string[ChannelCount];
            names[Channels.WorldStatic] = "WorldStatic";
            names[Channels.WorldDynamic] = "WorldDynamic";
            names[Channels.Character] = "Character";
            names[Channels.Visibility] = "Visibility";
            names[Channels.Camera] = "Camera";
            names[Channels.PhysicsBody] = "PhysicsBody";
            return names;
        }

        static List<AgesCollisionPreset> DefaultPresets()
        {
            ulong all = ulong.MaxValue;
            return new List<AgesCollisionPreset>
            {
                new AgesCollisionPreset { name = "BlockAll", channel = Channels.WorldStatic, blockMask = all },
                new AgesCollisionPreset { name = "PhysicsBody", channel = Channels.PhysicsBody, blockMask = all },
                new AgesCollisionPreset { name = "WorldDynamic", channel = Channels.WorldDynamic, blockMask = all },
                new AgesCollisionPreset { name = "Character", channel = Channels.Character, blockMask = all & ~(1UL << Channels.Visibility) },
                new AgesCollisionPreset { name = "OverlapAll", channel = Channels.WorldDynamic, overlapMask = all },
                new AgesCollisionPreset { name = "NoCollision", channel = Channels.WorldStatic },
            };
        }

        /// <summary>
        /// Seeds one channel and preset per used Unity layer from the physics layer
        /// collision matrix, and maps each layer to its preset. Replaces channels 8 and up.
        /// </summary>
        public int ImportUnityLayers()
        {
            var used = new List<int>();
            for (int layer = 0; layer < 32; layer++)
                if (!string.IsNullOrEmpty(LayerMask.LayerToName(layer))) used.Add(layer);

            const int First = 8;
            var channelOf = new Dictionary<int, int>();
            for (int i = 0; i < used.Count; i++) channelOf[used[i]] = First + i;

            for (int i = First; i < ChannelCount; i++) SetChannelName(i, null);
            presets.RemoveAll(p => p.name.StartsWith("Layer ", StringComparison.Ordinal));
            if (layerPresets == null || layerPresets.Length != 32) layerPresets = new string[32];

            foreach (int layer in used)
            {
                string layerName = LayerMask.LayerToName(layer);
                SetChannelName(channelOf[layer], layerName);
                ulong block = 0;
                // The built-in channels (queries, scripted bodies) stay blocked.
                for (int c = 0; c < First; c++) block |= 1UL << c;
                foreach (int other in used)
                    if (!UnityEngine.Physics.GetIgnoreLayerCollision(layer, other)) block |= 1UL << channelOf[other];
                var preset = new AgesCollisionPreset { name = "Layer " + layerName, channel = channelOf[layer], blockMask = block };
                presets.Add(preset);
                layerPresets[layer] = preset.name;
            }
            return used.Count;
        }

        /// <summary>The settings used by worlds that name none (set from Project Settings).</summary>
        public static AgesCollisionSettings ProjectDefault { get; set; }

        void OnEnable()
        {
            // Preloaded assets get OnEnable at player start, which is how the project asset is found.
            if (ProjectDefault == null && name == "AgesProjectCollisionSettings") ProjectDefault = this;
        }
    }
}
