// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Destruct
{
    /// <summary>
    /// A collection in the scene. Its pieces are drawn as one mesh (with every other
    /// destructible of the same collection when the world draws instanced). Outside
    /// Play mode it shows the fractured pieces, pulled apart by Preview Explode.
    /// </summary>
    [AddComponentMenu("AGES/Destruction/AGES Destructible")]
    [DisallowMultipleComponent]
    [ExecuteAlways]
    [UnityEngine.Icon("Packages/com.twest.ages.destruct/Editor/Icons/AgesDestructComponent.png")]
    public sealed unsafe class AgesDestructible : MonoBehaviour, Ages.Physics.IAgesPhysXMirrorSkip
    {
        [Tooltip("Destruction collection asset this object breaks into.")]
        public DestructCollectionAsset collection;
        [Tooltip("Stays in place until broken; only anchored pieces stay after.")] public bool anchored;
        [Tooltip("Start with the pieces asleep, so they do not simulate until something disturbs them.")]
        public bool startAsleep;
        [Tooltip("Collisions do not damage it; only strain and fields do.")] public bool ignoreImpacts;
        [Tooltip("Debris is never removed.")] public bool keepDebris;
        [Min(0), Tooltip("Multiplies the break thresholds.")] public float damageScale = 1;
        [Tooltip("A network client's copy: hits and strain never break it; only ForceRelease / ApplyReleasedBits do (with what the server sent). Set before it is enabled.")]
        public bool replica;
        [Tooltip("PhysX hits on this object's own colliders (a truck, a thrown prop) strain it, by the collision impulse. Needs a Collider here; PhysX reports hits only when one side has a Rigidbody.")]
        public bool forwardPhysXImpacts;
        [Min(0), Tooltip("Forwarded PhysX hits strain the pieces within this radius (m) of the contact.")]
        public float physXImpactRadius = 0.5f;
        [Tooltip("Turn off this object's own PhysX colliders on the first break, so PhysX bodies meet the debris instead.")]
        public bool disablePhysXCollidersOnBreak = true;

        [Header("Edit-mode preview")]
        [Tooltip("Outside Play mode, draw the fractured pieces in the Scene and Game views.")]
        public bool previewInEditMode = true;
        [Range(0, 1), Tooltip("Outside Play mode, pull the pieces apart from the center to show the fracture: 0 whole, 1 each piece moved by its distance from the center.")]
        public float previewExplode;

        public AgesDestructionWorld World { get; private set; }
        public AgesDestructObject Handle { get; private set; }
        internal ulong User { get; private set; }
        public bool IsBroken { get; private set; }

        public event Action<AgesDestructEvent> onEvent;
        /// <summary>
        /// The first break of this object, at the end of the FixedUpdate it happened in,
        /// so before the next PhysX step: swap PhysX colliders for the debris here.
        /// </summary>
        public event Action<AgesDestructible> onBroken;
        /// <summary>
        /// Nodes released this step, ascending (parents first), with the step's events
        /// already raised. A server sends these (or <see cref="ReleasedBits"/>) to
        /// clients, which call <see cref="ForceRelease"/>. The list is reused: copy it to keep it.
        /// </summary>
        public event Action<AgesDestructible, IReadOnlyList<uint>> onReleased;
        /// <summary>
        /// A node cracked but holds (the collection's crack ratio, or <see cref="Crack"/>):
        /// play the crack sound or decal here. Once per node.
        /// </summary>
        public event Action<AgesDestructible, AgesDestructEvent> onCracked;

        readonly List<uint> _released = new List<uint>();
        bool _brokeThisStep;

        DestructDrawBatch _own;              // drawn alone (world not instanced, or the edit-mode preview)
        AgesTransform[] _placed;             // where the pieces were drawn last, from _placedAt
        int _placedAt;
        /// <summary>Tests: the transforms last handed over by <see cref="Placed"/> and where this one's start.</summary>
        internal AgesTransform[] PlacedTransforms => _placed;
        internal int PlacedAt => _placedAt;
        readonly List<AgesDestructible> _single = new List<AgesDestructible>(1);

        internal uint Flags =>
            (anchored ? AgesDestructH.AGES_DESTRUCT_OBJECT_ANCHORED : 0u) |
            (startAsleep ? AgesDestructH.AGES_DESTRUCT_OBJECT_SLEEPING : 0u) |
            (ignoreImpacts ? AgesDestructH.AGES_DESTRUCT_OBJECT_NO_IMPACT : 0u) |
            (keepDebris ? AgesDestructH.AGES_DESTRUCT_OBJECT_NO_REMOVAL : 0u) |
            (replica ? AgesDestructH.AGES_DESTRUCT_OBJECT_REPLICA : 0u);

        void OnEnable()
        {
            if (!Application.isPlaying)
            {
                RenderPipelineManager.beginCameraRendering += DrawPreview;
                return;
            }
            if (collection == null || !collection.IsBuilt)
            {
                Debug.LogWarning($"[ages:destruct] {name}: assign a built collection.", this);
                return;
            }
            IsBroken = false;
            AgesDestructionWorld.For(gameObject).Add(this);
        }

        void OnDisable()
        {
            RenderPipelineManager.beginCameraRendering -= DrawPreview;
            if (World != null) World.Remove(this);
            _own?.Dispose();
            _own = null;
            _placed = null;
        }

        internal void Bind(AgesDestructionWorld world, AgesDestructObject handle, ulong user)
        {
            World = world;
            Handle = handle;
            User = user;
        }

        internal void Notify(in AgesDestructEvent e)
        {
            if (e.kind == AgesDestructH.AGES_DESTRUCT_EVENT_CRACKED) onCracked?.Invoke(this, e);
            if (e.kind == AgesDestructH.AGES_DESTRUCT_EVENT_BREAK)
            {
                if (!IsBroken) _brokeThisStep = true;
                IsBroken = true;
                _released.Add(e.node);
            }
            onEvent?.Invoke(e);
        }

        internal void EndStep()
        {
            if (_brokeThisStep)
            {
                _brokeThisStep = false;
                if (disablePhysXCollidersOnBreak)
                    foreach (var c in GetComponentsInChildren<Collider>()) c.enabled = false;
                onBroken?.Invoke(this);
            }
            if (_released.Count == 0) return;
            _released.Sort();
            onReleased?.Invoke(this, _released);
            _released.Clear();
        }

        void OnCollisionEnter(Collision collision)
        {
            if (!forwardPhysXImpacts || replica || World == null || IsBroken) return;
            float impulse = collision.impulse.magnitude;
            if (impulse <= 0 || collision.contactCount == 0) return;
            World.ApplyStrain(collision.GetContact(0).point, physXImpactRadius, impulse);
        }

        /// <summary>
        /// Releases exactly these nodes (and their unreleased ancestors) now, with no
        /// strain or propagation: how a client applies the server's breaks. `impulse`
        /// (N·s, world) is shared by the released pieces. Already released nodes are skipped.
        /// </summary>
        public void ForceRelease(ReadOnlySpan<uint> nodes, Vector3 impulse = default)
        {
            if (World == null) return;
            World.Release(this, nodes, impulse);
            EndStep();
        }

        /// <summary>Applies a released-node bitmask from <see cref="ReleasedBits"/> (on the server).</summary>
        public void ApplyReleasedBits(ReadOnlySpan<uint> words, Vector3 impulse = default)
        {
            if (World == null) return;
            var nodes = new List<uint>();
            for (int w = 0; w < words.Length; w++)
                for (int b = 0; b < 32 && words[w] >> b != 0; b++)
                {
                    uint node = (uint)(w * 32 + b);
                    if ((words[w] & (1u << b)) != 0 && node < collection.nodeCount) nodes.Add(node);
                }
            if (nodes.Count > 0) ForceRelease(nodes.ToArray(), impulse);
        }

        AgesDestructPose[] _poses;

        /// <summary>
        /// Debris sync, host side: where each body of this object is (one pose per
        /// body, keyed by node, so it means the same on every peer). Send them with the
        /// released bits; clients call <see cref="ApplyPoses"/>.
        /// </summary>
        public ReadOnlySpan<AgesDestructPose> Poses()
        {
            if (World == null) return default;
            int n = World.Poses(this, ref _poses);
            return new ReadOnlySpan<AgesDestructPose>(_poses, 0, n);
        }

        /// <summary>
        /// Debris sync, client side: moves this object's bodies to the host's poses
        /// (after <see cref="ApplyReleasedBits"/>). A body whose pose is unchanged is
        /// left alone; a static pose freezes a moving body. Returns the poses applied.
        /// </summary>
        public int ApplyPoses(ReadOnlySpan<AgesDestructPose> poses)
        {
            if (World == null) return 0;
            int applied = World.ApplyPoses(this, poses);
            EndStep();
            return applied;
        }

        /// <summary>Words needed for a node bitmask of this object: (node count + 31) / 32.</summary>
        public int BitWords => collection != null ? (collection.nodeCount + 31) / 32 : 0;

        /// <summary>Bit n set: node n is released (broken off its parent). Returns the words written.</summary>
        public int ReleasedBits(uint[] words) =>
            World != null ? World.NodeBits(this, AgesDestructH.AGES_DESTRUCT_BITS_RELEASED, words) : 0;

        /// <summary>Bit n set: node n was removed (killed, culled or shrunk away).</summary>
        public int RemovedBits(uint[] words) =>
            World != null ? World.NodeBits(this, AgesDestructH.AGES_DESTRUCT_BITS_REMOVED, words) : 0;

        /// <summary>Bit n set: node n cracked (and still holds, or broke later).</summary>
        public int CrackedBits(uint[] words) =>
            World != null ? World.NodeBits(this, AgesDestructH.AGES_DESTRUCT_BITS_CRACKED, words) : 0;

        /// <summary>Cracks exactly these nodes (they stay): how a client applies the server's cracks.</summary>
        public void Crack(ReadOnlySpan<uint> nodes)
        {
            if (World != null) World.Crack(this, nodes);
        }

        /// <summary>Applies a cracked-node bitmask from <see cref="CrackedBits"/> (on the server).</summary>
        public void ApplyCrackedBits(ReadOnlySpan<uint> words)
        {
            if (World == null) return;
            var nodes = new List<uint>();
            for (int w = 0; w < words.Length; w++)
                for (int b = 0; b < 32 && words[w] >> b != 0; b++)
                {
                    uint node = (uint)(w * 32 + b);
                    if ((words[w] & (1u << b)) != 0 && node < collection.nodeCount) nodes.Add(node);
                }
            if (nodes.Count > 0) Crack(nodes.ToArray());
        }

        /// <summary>
        /// Each node's accumulated damage as a share of its threshold (0 none, 1 breaks;
        /// released and removed nodes read 1). `into` needs collection.nodeCount entries.
        /// Returns the node count.
        /// </summary>
        public int Damage(float[] into) => World != null ? World.NodeDamage(this, into) : 0;

        /// <summary>
        /// Damage that adds up (hit points) on this object's pieces within `radius` of
        /// `position`: `strain` N·s is added to each, and a piece breaks when its sum
        /// reaches its threshold. Applied at the next step.
        /// </summary>
        public void ApplyDamage(Vector3 position, float radius, float strain)
        {
            if (World != null && !replica) World.ApplyStrain(Handle, position, radius, strain, true);
        }

        /// <summary>
        /// A steady load (wind, water, weight) of `strainPerSecond` on this object's
        /// pieces within `radius` of `position`, for one fixed step: call it every
        /// FixedUpdate while the load lasts.
        /// </summary>
        public void ApplyLoad(Vector3 position, float radius, float strainPerSecond)
        {
            if (World != null && !replica) World.ApplyLoad(position, radius, strainPerSecond, Handle);
        }

        /// <summary>A broken-off piece's pose, for syncing gameplay-relevant debris.</summary>
        public struct PieceSnapshot
        {
            public uint node;
            /// <summary>World position of the piece's centre of mass.</summary>
            public Vector3 position;
            public Quaternion rotation;
            /// <summary>m³, with the object's scale.</summary>
            public float volume;
        }

        /// <summary>
        /// The world transform of every node now (the frame its vertices are placed by:
        /// position + rotation * (scale * collection-space point)). Removed nodes have
        /// scale 0. `into` needs collection.nodeCount entries. Returns the node count.
        /// </summary>
        public int PieceTransforms(AgesTransform[] into)
        {
            if (World == null || !World.IsBuilt || Handle.id == 0 || collection == null) return 0;
            int n = collection.nodeCount;
            if (into == null || into.Length < n) throw new ArgumentException($"needs {n} entries", nameof(into));
            var handle = Handle;
            uint first = 0;
            fixed (AgesTransform* output = into)
            {
                var batch = new AgesDestructPiecesBatch
                {
                    world = World.Handle,
                    objects = new AgesCview { data = &handle, count = 1, stride = (uint)sizeof(AgesDestructObject) },
                    first_slot = new AgesCview { data = &first, count = 1, stride = sizeof(uint) },
                    @out = new AgesView { data = output, count = (ulong)into.Length, stride = (uint)sizeof(AgesTransform) },
                };
                AgesCore.Check(DestructSystem.Api.pieces_write_range(DestructSystem.Context, &batch, 0, 1), "pieces_write_range");
            }
            return n;
        }

        AgesTransform[] _snapshotTransforms;
        uint[] _snapshotBits;
        AgesDestructNode[] _snapshotNodes;
        ulong _snapshotNodesOf;

        /// <summary>
        /// The broken-off pieces (released nodes, not removed) of at least `minVolume`
        /// m³, with their poses now: a compact per-piece snapshot a server can send so
        /// clients place gameplay-relevant debris where the server has it.
        /// </summary>
        public int ReleasedPieces(List<PieceSnapshot> into, float minVolume = 0)
        {
            into.Clear();
            if (World == null || !World.IsBuilt || Handle.id == 0 || collection == null) return 0;
            int n = collection.nodeCount;
            if (_snapshotTransforms == null || _snapshotTransforms.Length != n)
            {
                _snapshotTransforms = new AgesTransform[n];
                _snapshotBits = new uint[(n + 31) / 32];
            }
            if (_snapshotNodes == null || _snapshotNodesOf != collection.AssetId)
            {
                _snapshotNodes = new AgesDestructNode[n];
                uint found;
                fixed (AgesDestructNode* p = _snapshotNodes)
                    AgesCore.Check(DestructSystem.Api.asset_nodes(DestructSystem.Context, collection.AssetId, p, (uint)n, &found), "asset_nodes");
                _snapshotNodesOf = collection.AssetId;
            }
            PieceTransforms(_snapshotTransforms);
            ReleasedBits(_snapshotBits);
            for (int i = 0; i < n; i++)
            {
                if ((_snapshotBits[i >> 5] & (1u << (i & 31))) == 0) continue;
                var t = _snapshotTransforms[i];
                var scale = t.scale.ToUnity();
                float volume = _snapshotNodes[i].volume * scale.x * scale.y * scale.z;
                if (volume <= 0 || volume < minVolume) continue; // removed, or too small
                var rot = t.rot.ToUnity();
                into.Add(new PieceSnapshot
                {
                    node = (uint)i,
                    position = t.pos.ToUnity() + rot * Vector3.Scale(_snapshotNodes[i].rest.pos.ToUnity(), scale),
                    rotation = rot,
                    volume = volume,
                });
            }
            return into.Count;
        }

        // The world drew this object (instanced): its pieces are at transforms[at..].
        internal void Placed(AgesTransform[] transforms, int at)
        {
            _placed = transforms;
            _placedAt = at;
        }

        void LateUpdate()
        {
            if (!Application.isPlaying) return;
            if (World == null || !World.IsBuilt || World.instancedDrawing || Handle.id == 0 || collection == null) return;
            _own ??= new DestructDrawBatch();
            _single.Clear();
            _single.Add(this);
            if (_own.Write(World, collection, _single) == 0) return;
            _own.Draw(collection, 1, gameObject.layer);
            Placed(_own.Transforms, 0);
        }

        // ---- edit-mode preview ---------------------------------------------------

        AgesVec3[] _rest;                  // node rest positions of the previewed collection
        ulong _restOf;

        void DrawPreview(ScriptableRenderContext context, Camera camera)
        {
            if (Application.isPlaying || !previewInEditMode || !isActiveAndEnabled || collection == null || !collection.IsBuilt ||
                collection.renderMesh == null)
                return;
#if UNITY_EDITOR
            if (camera.cameraType == CameraType.Preview || camera.cameraType == CameraType.Reflection) return;
            if (UnityEditor.EditorApplication.isCompiling) return;
#endif
            try
            {
                PreviewTransforms();
            }
            catch (Exception e)
            {
                // No native library (a platform without it): nothing to preview.
                Debug.LogException(e, this);
                previewInEditMode = false;
                return;
            }
            _own.Draw(collection, 1, gameObject.layer, camera);
        }

        /// <summary>The edit-mode preview's piece transforms: at rest, pulled apart by previewExplode.</summary>
        internal AgesTransform[] PreviewTransforms()
        {
            if (_rest == null || _restOf != collection.AssetId || _rest.Length != collection.nodeCount)
            {
                _rest = PreviewRest(collection);
                _restOf = collection.AssetId;
            }
            int n = collection.nodeCount;
            _own ??= new DestructDrawBatch();
            var t = _own.Reserve(n);
            var rot = transform.rotation;
            var pos = transform.position;
            var scale = transform.lossyScale;
            var centre = _rest[0].ToUnity();
            for (int i = 0; i < n; i++)
            {
                var offset = Vector3.Scale(_rest[i].ToUnity() - centre, scale) * previewExplode;
                t[i] = new AgesTransform { pos = (pos + rot * offset).ToAges(), rot = rot.ToAges(), scale = scale.ToAges() };
            }
            return t;
        }

        internal static AgesVec3[] PreviewRest(DestructCollectionAsset collection)
        {
            DestructSystem.EnsureAsset(collection.AssetId, collection.cooked);
            var nodes = new AgesDestructNode[collection.nodeCount];
            uint found;
            fixed (AgesDestructNode* p = nodes)
                AgesCore.Check(DestructSystem.Api.asset_nodes(DestructSystem.Context, collection.AssetId, p, (uint)nodes.Length, &found), "asset_nodes");
            var rest = new AgesVec3[nodes.Length];
            for (int i = 0; i < nodes.Length; i++) rest[i] = nodes[i].rest.pos;
            return rest;
        }

#if UNITY_EDITOR
        // Selected in Play mode: the connections still holding, green to red by strain.
        void OnDrawGizmosSelected()
        {
            if (World == null || !World.IsBuilt || Handle.id == 0 || collection == null || _placed == null) return;
            ref var api = ref DestructSystem.Api;
            var ctx = DestructSystem.Context;
            uint count = 0;
            api.debug_snapshot(ctx, World.Handle, Handle, null, 0, &count);
            if (count == 0) return;
            var edges = new AgesDestructDebugEdge[count];
            var nodes = new AgesDestructNode[collection.nodeCount];
            fixed (AgesDestructDebugEdge* e = edges)
                AgesCore.Check(api.debug_snapshot(ctx, World.Handle, Handle, e, count, &count), "debug_snapshot");
            uint found = 0;
            fixed (AgesDestructNode* n = nodes)
                AgesCore.Check(api.asset_nodes(ctx, collection.AssetId, n, (uint)nodes.Length, &found), "asset_nodes");
            foreach (var edge in edges)
            {
                if ((edge.flags & AgesDestructH.AGES_DESTRUCT_DEBUG_EDGE_BROKEN) != 0) continue;
                Gizmos.color = Color.Lerp(Color.green, Color.red, edge.strain);
                Gizmos.DrawLine(Centre(nodes, edge.node_a), Centre(nodes, edge.node_b));
            }
        }

        // Where a node's centre is now.
        Vector3 Centre(AgesDestructNode[] nodes, uint node)
        {
            var t = _placed[_placedAt + node];
            return t.pos.ToUnity() + t.rot.ToUnity() * Vector3.Scale(nodes[node].rest.pos.ToUnity(), t.scale.ToUnity());
        }
#endif
    }
}
