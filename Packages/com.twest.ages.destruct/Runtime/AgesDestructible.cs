// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Destruct
{
    /// <summary>A collection in the scene. Draws all its pieces as one mesh.</summary>
    [AddComponentMenu("AGES/Destruction/AGES Destructible")]
    [DisallowMultipleComponent]
    [UnityEngine.Icon("Packages/com.twest.ages.destruct/Editor/Icons/AgesDestructComponent.png")]
    public sealed unsafe class AgesDestructible : MonoBehaviour
    {
        [Tooltip("Destruction collection asset this object breaks into.")]
        public DestructCollectionAsset collection;
        [Tooltip("Stays in place until broken; only anchored pieces stay after.")] public bool anchored;
        [Tooltip("Start with the pieces asleep, so they do not simulate until something disturbs them.")]
        public bool startAsleep;
        [Tooltip("Collisions do not damage it; only strain and fields do.")] public bool ignoreImpacts;
        [Tooltip("Debris is never removed.")] public bool keepDebris;
        [Min(0), Tooltip("Multiplies the break thresholds.")] public float damageScale = 1;

        public AgesDestructionWorld World { get; private set; }
        public AgesDestructObject Handle { get; private set; }
        internal ulong User { get; private set; }
        public bool IsBroken { get; private set; }

        public event Action<AgesDestructEvent> onEvent;

        GraphicsBuffer _pieces;
        AgesTransform[] _transforms;
        MaterialPropertyBlock _block;

        internal uint Flags =>
            (anchored ? AgesDestructH.AGES_DESTRUCT_OBJECT_ANCHORED : 0u) |
            (startAsleep ? AgesDestructH.AGES_DESTRUCT_OBJECT_SLEEPING : 0u) |
            (ignoreImpacts ? AgesDestructH.AGES_DESTRUCT_OBJECT_NO_IMPACT : 0u) |
            (keepDebris ? AgesDestructH.AGES_DESTRUCT_OBJECT_NO_REMOVAL : 0u);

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
            if (e.kind == AgesDestructH.AGES_DESTRUCT_EVENT_BREAK) IsBroken = true;
            onEvent?.Invoke(e);
        }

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
            return t.pos.ToUnity() + t.rot.ToUnity() * (nodes[node].rest.pos.ToUnity() * t.scale.x); // AGES-AXIS-OK: uniform scale
        }
#endif

        void Draw()
        {
            var mesh = collection.renderMesh;
            if (mesh == null || Ages.AgesGraphics.ShadersCompiling) return;
            // Bounds over the live pieces, each taken as the whole mesh's size.
            var local = mesh.bounds;
            float size = local.extents.magnitude * 2;
            var bounds = new Bounds(transform.position, Vector3.zero);
            bool any = false;
            foreach (var t in _transforms)
            {
                if (t.scale.x <= 0) continue; // AGES-AXIS-OK: uniform scale
                var centre = t.pos.ToUnity() + t.rot.ToUnity() * local.center;
                var piece = new Bounds(centre, Vector3.one * size);
                if (any) bounds.Encapsulate(piece);
                else bounds = piece;
                any = true;
            }
            if (!any) return;
            _block.SetBuffer("_AgesPieces", _pieces);
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                var material = s == 1 && collection.interiorMaterial != null ? collection.interiorMaterial : collection.material;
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
