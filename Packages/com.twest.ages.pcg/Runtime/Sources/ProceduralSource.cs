// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;

namespace Ages.Pcg
{
    /// <summary>Live components, so worlds do not have to search scenes.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // Play mode starts without a domain reload
    public static class ProceduralRegistry
    {
        public static readonly List<ProceduralSource> Sources = new List<ProceduralSource>();
        public static readonly List<ProceduralGenerator> Generators = new List<ProceduralGenerator>();
        public static readonly List<GenerationSource> GenerationSources = new List<GenerationSource>();
        public static readonly List<ProceduralWorld> Worlds = new List<ProceduralWorld>();
    }

    /// <summary>
    /// Scene data a graph reads. The world sends it to the library when its
    /// revision changes; a source that does not change costs one matrix compare
    /// per frame.
    /// </summary>
    [ExecuteAlways]
    public abstract unsafe class ProceduralSource : MonoBehaviour
    {
        [Tooltip("Tags \"get sources\" nodes can select by (also read from a Procedural Source Tags component).")]
        [AgesTag] public string[] tags = Array.Empty<string>();

        [SerializeField, HideInInspector] ulong _sourceId;

        Matrix4x4 _matrix;
        ulong _revision = 1;

        /// <summary>Stable id of this source: saved with the scene, so results repeat across sessions.</summary>
        public ulong SourceId
        {
            get
            {
                if (_sourceId == 0) _sourceId = NewId();
                return _sourceId;
            }
        }

        /// <summary>Assigns a new id (a duplicated object carries its original's).</summary>
        public void ReassignSourceId() => _sourceId = NewId();

        static ulong NewId()
        {
            var b = Guid.NewGuid().ToByteArray();
            return BitConverter.ToUInt64(b, 0) | 1ul;
        }

        /// <summary>Change counter; the library ignores a source set again with the same revision.</summary>
        public ulong Revision => _revision;

        /// <summary>Call after changing the data from code.</summary>
        public void MarkDirty() => _revision++;

        protected virtual void OnEnable()
        {
            if (_sourceId == 0) _sourceId = NewId();
            _matrix = transform.localToWorldMatrix;
            _revision++;
            ProceduralRegistry.Sources.Add(this);
            ProceduralWorld.Require(gameObject.scene);
#if UNITY_EDITOR
            UnityEditor.Undo.undoRedoPerformed += MarkDirty;
#endif
        }

        protected virtual void OnDisable()
        {
            ProceduralRegistry.Sources.Remove(this);
#if UNITY_EDITOR
            UnityEditor.Undo.undoRedoPerformed -= MarkDirty;
#endif
        }

        protected virtual void OnValidate() => MarkDirty();

        /// <summary>Called once a frame before sources are sent: detect changes here.</summary>
        public virtual void Poll()
        {
            var m = transform.localToWorldMatrix;
            if (m == _matrix) return;
            _matrix = m;
            MarkDirty();
        }

        /// <summary>
        /// Builds the descriptor and calls <see cref="PushContext.Set"/>. Pointers
        /// need to stay valid only during that call.
        /// </summary>
        public abstract void Push(PushContext context);

        /// <summary>What a source needs to send itself.</summary>
        public sealed class PushContext
        {
            public AgesPcgWorld World;
            /// <summary>Added to Unity positions to get library positions (floating origin).</summary>
            public Vector3 Origin;
            public ProceduralSource Source;
            public int LastResult;

            public AgesPcgDtransform Transform(Vector3 position, Quaternion rotation, Vector3 scale) => new AgesPcgDtransform
            {
                rot = new AgesPcgDquat { x = rotation.x, y = rotation.y, z = rotation.z, w = rotation.w },
                pos = Position(position),
                scale = new AgesPcgDvec3 { x = scale.x, y = scale.y, z = scale.z },
            };

            public AgesPcgDvec3 Position(Vector3 p) => new AgesPcgDvec3
            {
                x = (double)p.x + Origin.x, y = (double)p.y + Origin.y, z = (double)p.z + Origin.z,
            };

            /// <summary>source_set with this source's id, revision, tags and transform.</summary>
            public void Set(int kind, void* kindDesc, in AgesPcgDtransform transform, AgesPcgDbox* dirtyHint = null)
            {
                var desc = new AgesPcgSourceDesc
                {
                    size = (uint)sizeof(AgesPcgSourceDesc),
                    version = AgesPcgH.AGES_PCG_SOURCE_DESC_VERSION,
                    source_id = Source.SourceId,
                    revision = Source.Revision,
                    kind = kind,
                    transform = transform,
                    kind_desc = kindDesc,
                    dirty_hint = dirtyHint,
                };
                // Collected apart from desc: a captured local cannot have its address taken.
                var names = new List<string>();
                if (Source.tags != null) names.AddRange(Source.tags);
                if (Source.TryGetComponent(out ProceduralSourceTags extra) && extra.tags != null) names.AddRange(extra.tags);
                uint count = 0;
                foreach (var tag in names)
                    if (!string.IsNullOrEmpty(tag) && count < AgesPcgH.AGES_PCG_MAX_SOURCE_TAGS)
                        desc.tags[count++] = PcgSystem.RegisterName(tag);
                desc.tag_count = count;
                ref var api = ref PcgSystem.Handle.Api;
                LastResult = api.source_set(PcgSystem.Handle.Context, World, &desc);
                if (LastResult < 0)
                    Debug.LogError($"[ages] source {Source.name} ({Source.GetType().Name}) was rejected: {AgesCore.ResultName(LastResult)}", Source);
            }
        }
    }
}
