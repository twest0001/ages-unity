// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Ages.Anim;
using Ages.Anim.EditorTools;
using UnityEditor;
using UnityEngine;

namespace Ages.Motion.EditorTools
{
    /// <summary>Cooks motion schemas and databases through ages_motion.</summary>
    [InitializeOnLoad]
    public static unsafe class AgesMotionCooker
    {
        static AgesMotionCooker()
        {
            AgesCooker.RegisterCooker(typeof(AgesMotionSchema), a => CookSchema((AgesMotionSchema)a));
            AgesCooker.RegisterCooker(typeof(AgesMotionDatabase), a => CookDatabase((AgesMotionDatabase)a));
            AgesCooker.CustomInputHash += InputHash;
        }

        static string InputHash(AgesCookedAsset asset)
        {
            var text = new System.Text.StringBuilder();
            switch (asset)
            {
                case AgesMotionSchema s:
                    text.Append(JsonUtility.ToJson(s)).Append(s.skeleton ? s.skeleton.ContentHash : 0);
                    break;
                case AgesMotionDatabase d:
                    text.Append(d.schema ? d.schema.ContentHash : 0).Append('|').Append((int)d.searchMode).Append('|')
                        .Append(d.pcaComponents).Append('|').Append(d.kdtreeLeafSize).Append('|').Append(d.kdtreeQueryNeighbors)
                        .Append('|').Append(d.continuingPoseCostBias).Append('|').Append(d.baseCostBias).Append('|').Append(d.loopingCostBias);
                    foreach (var e in d.entries)
                        text.Append(e.clip ? e.clip.ContentHash : 0).Append(',').Append(e.sampleStart).Append(',').Append(e.sampleEnd)
                            .Append(',').Append((int)e.mirror).Append(',').Append(e.disableReselection).Append(',').Append(e.loop)
                            .Append(',').Append(e.tag).Append(';');
                    break;
                default:
                    return null;
            }
            return AgesCookedAsset.IdFromString(text.ToString()).ToString("x16");
        }

        static int Bone(AgesSkeleton skeleton, string name, string where)
        {
            if (string.IsNullOrEmpty(name)) return AgesAnimTypesH.AGES_ANIM_NO_BONE;
            int i = skeleton.FindBone(name);
            if (i < 0) throw new InvalidOperationException($"{where}: no bone '{name}' in {skeleton.name}");
            return i;
        }

        static void CookSchema(AgesMotionSchema schema)
        {
            var skeleton = schema.skeleton;
            if (skeleton == null || !skeleton.IsCooked) throw new InvalidOperationException("set Skeleton to a cooked AGES skeleton");
            if (schema.channels.Count == 0) throw new InvalidOperationException("add at least one channel");
            var library = AgesMotionLibrary.Handle;
            AgesAssets.Register(library, skeleton);

            var pins = new List<GCHandle>();
            IntPtr Pin<T>(T[] array)
            {
                if (array.Length == 0) return IntPtr.Zero;
                var h = GCHandle.Alloc(array, GCHandleType.Pinned);
                pins.Add(h);
                return h.AddrOfPinnedObject();
            }

            try
            {
                var channels = new AgesMmChannelDesc[schema.channels.Count];
                for (int i = 0; i < channels.Length; i++)
                {
                    var c = schema.channels[i];
                    string where = $"channel {i} ({c.kind})";
                    var bones = new AgesMmBone[c.kind == AgesChannelKind.Pose ? c.bones.Count : 0];
                    for (int b = 0; b < bones.Length; b++)
                        bones[b] = new AgesMmBone { bone = Bone(skeleton, c.bones[b].bone, where), features = (uint)c.bones[b].features, weight = c.bones[b].weight };
                    var samples = new AgesMmTrajSample[c.kind == AgesChannelKind.Trajectory ? c.samples.Count : 0];
                    for (int s = 0; s < samples.Length; s++)
                        samples[s] = new AgesMmTrajSample { offset = c.samples[s].offset, features = (uint)c.samples[s].features, weight = c.samples[s].weight };
                    channels[i] = new AgesMmChannelDesc
                    {
                        kind = (int)c.kind,
                        parent = -1,
                        weight = c.weight,
                        stripping = (int)c.stripping,
                        bone = Bone(skeleton, c.bone, where),
                        origin_bone = Bone(skeleton, c.originBone, where),
                        sample_time_offset = c.sampleTimeOffset,
                        origin_time_offset = c.originTimeOffset,
                        input_query_pose = AgesMotionDefsH.AGES_MM_QUERY_CONTINUING_POSE,
                        heading_axis = AgesAnimTypesH.AGES_BONE_AXIS_Z,
                        name_id = string.IsNullOrEmpty(c.curveOrEvent) ? 0u : AgesCore.NameId(c.curveOrEvent),
                        count = (uint)(bones.Length + samples.Length),
                        bones = (AgesMmBone*)Pin(bones),
                        samples = (AgesMmTrajSample*)Pin(samples),
                        flags = c.directionOnly ? AgesMotionDefsH.AGES_MM_CHANNEL_NORMALIZE : 0u,
                    };
                }
                var desc = new AgesMmSchemaDesc
                {
                    size = (uint)sizeof(AgesMmSchemaDesc),
                    version = AgesMotionDefsH.AGES_MM_SCHEMA_DESC_VERSION,
                    sample_rate = schema.sampleRate,
                    preprocessor = schema.normalize ? AgesMotionDefsH.AGES_MM_PREPROCESS_NORMALIZE : AgesMotionDefsH.AGES_MM_PREPROCESS_NONE,
                    channels = (AgesMmChannelDesc*)Pin(channels),
                    channel_count = (uint)channels.Length,
                    mirror_axis = AgesAnimTypesH.AGES_AXIS_RIGHT,
                };
                ulong id = skeleton.Id;
                AgesMmSchemaDesc* d = &desc;
                var blob = AgesCook.Run("schema_cook", w => library.Api.schema_cook(library.Context, id, d, w));
                AgesCooker.Store(schema, blob, library);
            }
            finally
            {
                foreach (var h in pins) h.Free();
            }
        }

        static void CookDatabase(AgesMotionDatabase database)
        {
            var schema = database.schema;
            if (schema == null || !schema.IsCooked) throw new InvalidOperationException("set Schema to a cooked motion schema");
            if (database.entries.Count == 0) throw new InvalidOperationException("add at least one clip");
            var library = AgesMotionLibrary.Handle;
            AgesAssets.Register(library, schema);
            var entries = new AgesMmDbEntry[database.entries.Count];
            for (int i = 0; i < entries.Length; i++)
            {
                var e = database.entries[i];
                if (e.clip == null || !e.clip.IsCooked) throw new InvalidOperationException($"entry {i}: set a cooked clip");
                if (e.clip.skeleton != schema.skeleton)
                    throw new InvalidOperationException($"{e.clip.name} is not on the schema's skeleton {schema.skeleton.name}");
                AgesAssets.Register(library, e.clip);
                entries[i] = new AgesMmDbEntry
                {
                    clip = e.clip.Id,
                    sample_start = e.sampleStart,
                    sample_end = e.sampleEnd,
                    mirror = (int)e.mirror,
                    flags = (e.disableReselection ? AgesMotionDefsH.AGES_MM_ENTRY_DISABLE_RESELECTION : 0u) |
                            (e.loop ? AgesMotionDefsH.AGES_MM_ENTRY_LOOP : 0u),
                    tag = string.IsNullOrEmpty(e.tag) ? 0u : AgesCore.NameId(e.tag),
                };
            }

            fixed (AgesMmDbEntry* p = entries)
            {
                var desc = new AgesMmDatabaseDesc
                {
                    size = (uint)sizeof(AgesMmDatabaseDesc),
                    version = AgesMotionDefsH.AGES_MM_DATABASE_DESC_VERSION,
                    schema = schema.Id,
                    entries = p,
                    entry_count = (uint)entries.Length,
                    search_mode = (int)database.searchMode,
                    pca_components = (uint)database.pcaComponents,
                    kdtree_leaf_size = (uint)database.kdtreeLeafSize,
                    kdtree_query_neighbors = (uint)database.kdtreeQueryNeighbors,
                    continuing_pose_cost_bias = database.continuingPoseCostBias,
                    base_cost_bias = database.baseCostBias,
                    looping_cost_bias = database.loopingCostBias,
                };
                AgesMmDatabaseDesc* d = &desc;
                var blob = AgesCook.Run("database_cook", w => library.Api.database_cook(library.Context, d, w));
                AgesCooker.Store(database, blob, library);
            }

            AgesAssets.Register(library, database);
            var info = new AgesMmDatabaseInfo
            {
                size = (uint)sizeof(AgesMmDatabaseInfo),
                version = AgesMotionH.AGES_MM_DATABASE_INFO_VERSION,
            };
            if (library.Api.database_info(library.Context, database.Id, &info) >= 0)
                database.SetInfo((int)info.pose_count, (int)info.feature_dims, (long)info.index_bytes);
        }
    }
}
