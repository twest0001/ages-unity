// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Destruct
{
    /// <summary>A collection in the scene. Draws all its pieces as one mesh.</summary>
    [AddComponentMenu("AGES/Destruction/AGES Destructible")]
    [DisallowMultipleComponent]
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

        readonly List<uint> _released = new List<uint>();
        bool _brokeThisStep;

        GraphicsBuffer _pieces;
        AgesTransform[] _transforms;
        MaterialPropertyBlock _block;

        internal uint Flags =>
            (anchored ? AgesDestructH.AGES_DESTRUCT_OBJECT_ANCHORED : 0u) |
            (startAsleep ? AgesDestructH.AGES_DESTRUCT_OBJECT_SLEEPING : 0u) |
            (ignoreImpacts ? AgesDestructH.AGES_DESTRUCT_OBJECT_NO_IMPACT : 0u) |
            (keepDebris ? AgesDestructH.AGES_DESTRUCT_OBJECT_NO_REMOVAL : 0u) |
            (replica ? AgesDestructH.AGES_DESTRUCT_OBJECT_REPLICA : 0u);

        void OnEnable()
        {
            if (!Application.isPlaying) return;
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
            if (World != null) World.Remove(this);
            _pieces?.Dispose();
            _pieces = null;
        }

        internal void Bind(AgesDestructionWorld world, AgesDestructObject handle, ulong user)
        {
            World = world;
            Handle = handle;
            User = user;
        }

        internal void Notify(in AgesDestructEvent e)
        {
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

        /// <summary>Words needed for a node bitmask of this object: (node count + 31) / 32.</summary>
        public int BitWords => collection != null ? (collection.nodeCount + 31) / 32 : 0;

        /// <summary>Bit n set: node n is released (broken off its parent). Returns the words written.</summary>
        public int ReleasedBits(uint[] words) =>
            World != null ? World.NodeBits(this, AgesDestructH.AGES_DESTRUCT_BITS_RELEASED, words) : 0;

        /// <summary>Bit n set: node n was removed (killed, culled or shrunk away).</summary>
        public int RemovedBits(uint[] words) =>
            World != null ? World.NodeBits(this, AgesDestructH.AGES_DESTRUCT_BITS_REMOVED, words) : 0;

        void LateUpdate()
        {
            if (World == null || !World.IsBuilt || Handle.id == 0 || collection == null || collection.material == null) return;
            int n = collection.nodeCount;
            if (_pieces == null || _pieces.count != n)
            {
                _pieces?.Dispose();
                _pieces = new GraphicsBuffer(GraphicsBuffer.Target.Structured, n, sizeof(AgesTransform));
                _transforms = new AgesTransform[n];
                _block = new MaterialPropertyBlock();
            }
            var handle = Handle;
            uint first = 0;
            fixed (AgesTransform* output = _transforms)
            {
                var batch = new AgesDestructPiecesBatch
                {
                    world = World.Handle,
                    objects = new AgesCview { data = &handle, count = 1, stride = (uint)sizeof(AgesDestructObject) },
                    first_slot = new AgesCview { data = &first, count = 1, stride = sizeof(uint) },
                    @out = new AgesView { data = output, count = (ulong)n, stride = (uint)sizeof(AgesTransform) },
                };
                AgesCore.Check(DestructSystem.Api.pieces_write_range(DestructSystem.Context, &batch, 0, 1), "pieces_write_range");
            }
            _pieces.SetData(_transforms);
            Draw();
        }

#if UNITY_EDITOR
        // Selected in Play mode: the connections still holding, green to red by strain.
        void OnDrawGizmosSelected()
        {
            if (World == null || !World.IsBuilt || Handle.id == 0 || collection == null || _transforms == null) return;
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
            var t = _transforms[node];
            return t.pos.ToUnity() + t.rot.ToUnity() * Vector3.Scale(nodes[node].rest.pos.ToUnity(), t.scale.ToUnity());
        }
#endif

        void Draw()
        {
            var mesh = collection.renderMesh;
            if (mesh == null || Ages.AgesGraphics.ShadersCompiling) return;
            // Bounds over the live pieces, each taken as the whole mesh's size.
            var local = mesh.bounds;
            float size = local.extents.magnitude * 2;
            float extent = local.center.magnitude;
            var bounds = new Bounds(transform.position, Vector3.zero);
            bool any = false;
            foreach (var t in _transforms)
            {
                var sc = t.scale.ToUnity();
                float k = Mathf.Max(sc.x, Mathf.Max(sc.y, sc.z));
                if (k <= 0) continue;
                var piece = new Bounds(t.pos.ToUnity(), Vector3.one * (size + 2 * extent) * k);
                if (any) bounds.Encapsulate(piece);
                else bounds = piece;
                any = true;
            }
            if (!any) return;
            _block.SetBuffer("_AgesPieces", _pieces);
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                var material = collection.MaterialForSubmesh(s);
                if (material == null) continue;
                var rp = new RenderParams(material)
                {
                    worldBounds = bounds,
                    matProps = _block,
                    layer = gameObject.layer,
                    shadowCastingMode = ShadowCastingMode.On,
                    receiveShadows = true,
                };
                Graphics.RenderMesh(rp, mesh, s, Matrix4x4.identity);
            }
        }
    }
}
