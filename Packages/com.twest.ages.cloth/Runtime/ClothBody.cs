// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.Cloth
{
    /// <summary>
    /// One AgesCloth inside a ClothScheduler: its native instance, skeleton, colliders and
    /// render copy. Every method here is a MAIN call: the scheduler completes its jobs first.
    /// </summary>
    sealed unsafe class ClothBody : IDisposable
    {
        public readonly AgesCloth Cloth;
        public AgesClothInstance Handle;
        public bool Created => Handle.id != 0;

        /// <summary>Instance bones: the asset's bones, then the transforms that carry shapes.</summary>
        public readonly List<Transform> Skeleton = new List<Transform>();
        public Transform Component;
        public Transform CharacterRoot;
        public ClothRenderCopy Render;
        public ulong[] BindingIds = Array.Empty<ulong>();
        public int Lod;
        public bool Simulating = true;
        public bool WorldCollision;
        public uint LastFlags;
        public Bounds WorldBounds;

        // Layout in the scheduler's shared arrays.
        public int BoneOffset, VertexOffset, WorldSlot = -1;
        /// <summary>Time of frames the cloth skipped (distance LOD), added to its next simulated step.</summary>
        public float SkippedTime;

        // Sleep: a cloth at rest with unchanged inputs is not stepped until something disturbs it.
        public bool Asleep;
        public int CalmFrames, SleepHash;
        public Vector3 SleepWind, LastWind;
        /// <summary>Settings, shapes or commands changed this frame (set by Update, read by the scheduler).</summary>
        public bool Disturbed;
        /// <summary>This frame's step really simulated (not asleep, not skipped by a distance or visibility limit).</summary>
        public bool Stepped;
        /// <summary>Frames this cloth has really simulated since it was created, teleported or reset: it is not stopped before it has settled.</summary>
        public int SimulatedFrames;

        /// <summary>A hash of the transforms the solver reads: the component, its bones and the shape carriers.</summary>
        public int InputHash()
        {
            int h = HashTransform(17, Component);
            for (int i = 0; i < Skeleton.Count; i++) h = HashTransform(h, Skeleton[i]);
            return h;
        }

        static int HashTransform(int h, Transform t)
        {
            if (!t) return h * 31;
            var m = t.localToWorldMatrix;
            unchecked
            {
                for (int i = 0; i < 16; i++) h = h * 16777619 ^ BitConverter.SingleToInt32Bits(m[i]);
            }
            return h;
        }

        readonly List<AgesClothShape> _shapes = new List<AgesClothShape>();
        ulong _assetId;
        int _boneCount; // asset bones

        // What the instance was built from; a change rebuilds the matching part.
        AgesClothAsset _asset;
        byte[] _cooked;
        int _structure, _config, _colliders;

        public ClothBody(AgesCloth cloth)
        {
            Cloth = cloth;
            Component = cloth.transform;
        }

        // ---- change detection (allocation free) --------------------------------

        int StructureSignature() => HashCode.Combine(Cloth.worldCollision.value != 0, Cloth.resetAfterTeleport,
            Cloth.teleportDistance, Cloth.teleportRotation);

        int ConfigSignature()
        {
            var s = Cloth.settings;
            var d = Cloth.asset ? Cloth.asset.defaultSettings : null;
            return HashCode.Combine(Cloth.Version, s ? s.GetHashCode() : 0, s ? s.Version : 0,
                d ? d.GetHashCode() : 0, d ? d.Version : 0);
        }

        int ColliderSignature()
        {
            int h = _shapes.Count;
            foreach (var s in _shapes) h = HashCode.Combine(h, s.GetHashCode(), s.Version);
            return h;
        }

        int ClampedLod() => Cloth.asset ? Mathf.Clamp(Cloth.lod, 0, Mathf.Max(0, Cloth.asset.lods.Count - 1)) : 0;

        /// <summary>True if the instance has to be destroyed and made again.</summary>
        public bool NeedsRebuild()
        {
            if (Cloth.asset != _asset || (_asset && !ReferenceEquals(_asset.Cooked, _cooked))) return true;
            if (StructureSignature() != _structure) return true;
            if (!Created) return false; // a failed instance waits for one of the changes above
            Cloth.CollectShapes(_shapes);
            // A shape on a transform the instance has no bone for changes the bone count.
            foreach (var s in _shapes)
                if (!Skeleton.Contains(s.transform))
                    return true;
            return false;
        }

        // ---- creation ----------------------------------------------------------

        public void Create()
        {
            Destroy();
            Cloth.Error = null;
            // A new instance starts whole: pins are pushed again, tearing is set up again.
            Cloth.PinsChanged = true;
            Cloth.TearList.Clear();
            _tearSeen = 0;
            _tearStretch = -1;
            _pushedPins = 0;
            _reported = 0;
            Asleep = false; CalmFrames = 0; Disturbed = false; SimulatedFrames = 0;
            _asset = Cloth.asset;
            _cooked = _asset ? _asset.Cooked : null;
            _structure = StructureSignature();
            try
            {
                if (!_asset) throw new InvalidOperationException("no cloth asset assigned");
                if (!_asset.IsCooked) throw new InvalidOperationException("the cloth asset is not cooked: " + _asset.CookError);
                if (_asset.render.VertexCount == 0 || _asset.BindingCount == 0)
                    throw new InvalidOperationException("the cloth asset has no render data: create it from a skinned mesh");
                CreateInstance();
            }
            catch (Exception e) // including a missing library: the cloth reports it and stays as it was
            {
                Cloth.Error = e.Message;
                Debug.LogWarning($"[ages] cloth '{Cloth.name}': {e.Message}", Cloth);
                Destroy();
            }
        }

        void CreateInstance()
        {
            var smr = Cloth.Renderer;
            CharacterRoot = smr.rootBone ? smr.rootBone : Component;
            ResolveSkeleton(smr);
            Cloth.CollectShapes(_shapes);
            foreach (var s in _shapes)
                if (!Skeleton.Contains(s.transform))
                    Skeleton.Add(s.transform);
            if (Skeleton.Count > AgesClothH.AGES_CLOTH_MAX_BONES) throw new InvalidOperationException("too many bones and shapes");

            _assetId = ClothSystem.Acquire(_asset.Cooked, false);
            BindingIds = new ulong[_asset.BindingCount];
            for (int i = 0; i < BindingIds.Length; i++) BindingIds[i] = ClothSystem.Acquire(_asset.Binding(i), true);

            Lod = ClampedLod();
            Simulating = Cloth.simulate;
            WorldCollision = Cloth.worldCollision.value != 0;
            _config = ConfigSignature();
            _colliders = ColliderSignature();
            var config = BuildConfig();

            var map = new uint[_boneCount];
            for (int i = 0; i < map.Length; i++) map[i] = (uint)i;

            using (var pins = new ColliderBuffer(this))
            fixed (uint* m = map)
            {
                var desc = new AgesClothInstanceDesc
                {
                    size = (uint)sizeof(AgesClothInstanceDesc),
                    version = AgesClothH.AGES_CLOTH_DESC_VERSION,
                    asset_id = _assetId,
                    config = &config,
                    bone_map = m,
                    colliders = pins.Pointer,
                    collider_count = (uint)pins.Count,
                    bone_count = (uint)Skeleton.Count,
                    lod = (uint)Lod,
                    flags = (Simulating ? 0u : AgesClothH.AGES_CLOTH_INSTANCE_DISABLED) |
                            (Cloth.resetAfterTeleport ? AgesClothH.AGES_CLOTH_INSTANCE_RESET_AFTER_TELEPORT : 0u) |
                            (WorldCollision ? AgesClothH.AGES_CLOTH_INSTANCE_WORLD_COLLISION : 0u),
                    teleport_distance = Cloth.teleportDistance,
                    teleport_rotation = Cloth.teleportRotation * Mathf.Deg2Rad,
                };
                var system = ClothSystem.Handle;
                AgesClothInstance instance;
                int r = system.Api.instance_create(system.Context, &desc, &instance);
                AgesHost.DrainLog();
                AgesCore.Check(r, "cloth instance_create");
                Handle = instance;
            }

            WorldBounds = smr.bounds;
            LastFlags = 0;
            Render = new ClothRenderCopy(smr, _asset.render);
        }

        void ResolveSkeleton(SkinnedMeshRenderer smr)
        {
            Skeleton.Clear();
            var bones = smr.bones;
            var byName = new Dictionary<string, Transform>();
            foreach (var b in bones)
                if (b && !byName.ContainsKey(b.name))
                    byName[b.name] = b;
            _boneCount = _asset.boneNames.Length;
            for (int i = 0; i < _boneCount; i++)
            {
                if (i < bones.Length && bones[i] && bones[i].name == _asset.boneNames[i]) Skeleton.Add(bones[i]);
                else if (byName.TryGetValue(_asset.boneNames[i], out var t)) Skeleton.Add(t);
                else if (bones.Length == 0) Skeleton.Add(smr.transform); // an unskinned source: one bone
                else throw new InvalidOperationException($"the renderer has no bone named '{_asset.boneNames[i]}'");
            }
        }

        AgesClothConfig BuildConfig()
        {
            var config = ClothSystem.DefaultConfig();
            if (_asset.defaultSettings) _asset.defaultSettings.Apply(ref config);
            if (Cloth.settings) Cloth.settings.Apply(ref config);
            Cloth.overrides.Apply(ref config);
            return config;
        }

        // ---- per-frame updates -------------------------------------------------

        /// <summary>Pushes changed settings and shapes into the instance, and appends the commands it needs.</summary>
        public int Update(AgesClothCommand* commands)
        {
            var system = ClothSystem.Handle;
            int config = ConfigSignature();
            if (config != _config)
            {
                _config = config;
                Disturbed = true;
                var c = BuildConfig();
                Report(system.Api.instance_set_config(system.Context, Handle, &c), "instance_set_config");
            }
            // _shapes was refreshed by NeedsRebuild.
            int colliders = ColliderSignature();
            if (colliders != _colliders)
            {
                _colliders = colliders;
                Disturbed = true;
                using (var pins = new ColliderBuffer(this))
                    Report(system.Api.instance_set_colliders(system.Context, Handle, pins.Pointer, (uint)pins.Count),
                        "instance_set_colliders");
            }

            int n = 0;
            if (Cloth.simulate != Simulating)
            {
                Simulating = Cloth.simulate;
                commands[n++] = Command(Simulating ? AgesClothH.AGES_CLOTH_CMD_ENABLE : AgesClothH.AGES_CLOTH_CMD_DISABLE, 0);
            }
            if (Cloth.PendingReset)
            {
                Cloth.PendingReset = false;
                commands[n++] = Command(AgesClothH.AGES_CLOTH_CMD_RESET, 0);
            }
            // A disabled instance is not stepped, so a LOD change waits until it is enabled again.
            int lod = ClampedLod();
            if (Simulating && lod != Lod)
            {
                Lod = lod;
                commands[n++] = Command(AgesClothH.AGES_CLOTH_CMD_SET_LOD, (uint)lod);
                // Tears are per LOD: the native switch mends them.
                Cloth.TearList.Clear();
                _tearSeen = 0;
                Render?.ShowAllTriangles(Cloth.asset ? Cloth.asset.render : null);
            }
            if (n > 0) Disturbed = true;
            PushRuntime(system);
            return n;
        }

        // ---- runtime pins and tearing ----------------------------------------------

        AgesClothPin[] _pinBuffer = Array.Empty<AgesClothPin>();
        AgesClothPinState[] _stateBuffer = Array.Empty<AgesClothPinState>();
        AgesClothTear[] _tearBuffer = Array.Empty<AgesClothTear>();
        int[] _pairBuffer = Array.Empty<int>();
        int _pushedPins;
        uint _tearSeen;
        float _tearStretch = -1;
        int _tearMax;
        readonly List<ClothPinBreak> _breaks = new List<ClothPinBreak>();
        readonly List<ClothTear> _newTears = new List<ClothTear>();
        NativeArray<Vector3> _particles;
        int _particleStamp = -1, _stepStamp;

        /// <summary>Sends pins, tearing settings and tear replays (MAIN, before the step).</summary>
        void PushRuntime(SystemHandle<AgesClothApi> system)
        {
            var cloth = Cloth;
            float stretch = cloth.tearStretch > 1 ? cloth.tearStretch : 0;
            int max = Mathf.Clamp(cloth.maxTearsPerFrame, 1, (int)AgesClothH.AGES_CLOTH_MAX_TEARS_PER_STEP);
            if (stretch != _tearStretch || max != _tearMax || cloth.PendingRepair)
            {
                var t = new AgesClothTearing
                {
                    size = (uint)sizeof(AgesClothTearing), version = AgesClothH.AGES_CLOTH_DESC_VERSION,
                    stretch_limit = stretch, max_per_step = (uint)max,
                    flags = cloth.PendingRepair ? AgesClothH.AGES_CLOTH_TEARING_REPAIR : 0u,
                };
                Report(system.Api.instance_set_tearing(system.Context, Handle, &t), "instance_set_tearing");
                if (cloth.PendingRepair)
                {
                    cloth.TearList.Clear();
                    _tearSeen = 0;
                    Render?.ShowAllTriangles(cloth.asset.render);
                    Disturbed = true;
                }
                cloth.PendingRepair = false;
                _tearStretch = stretch;
                _tearMax = max;
            }
            if (cloth.PendingTears.Count >= 2)
            {
                int pairs = cloth.PendingTears.Count / 2;
                if (_pairBuffer.Length < pairs * 2) _pairBuffer = new int[pairs * 2];
                cloth.PendingTears.CopyTo(0, _pairBuffer, 0, pairs * 2);
                cloth.PendingTears.Clear();
                fixed (int* p = _pairBuffer)
                    Report(system.Api.instance_tear_edges(system.Context, Handle, (uint*)p, (uint)pairs), "instance_tear_edges");
                Disturbed = true;
            }

            var slots = cloth.Pins;
            int count = slots.Count;
            while (count > 0 && !slots[count - 1].used) count--;
            if (count == 0 && _pushedPins == 0 && !cloth.PinsChanged) return;
            if (_pinBuffer.Length < count) _pinBuffer = new AgesClothPin[Mathf.NextPowerOfTwo(count)];
            int particles = cloth.ParticleCount;
            bool moved = cloth.PinsChanged || count != _pushedPins;
            for (int i = 0; i < count; i++)
            {
                var slot = slots[i];
                ref var pin = ref _pinBuffer[i];
                var target = slot.CurrentTarget();
                bool on = slot.used && slot.particle >= 0 && slot.particle < particles;
                uint flags = on ? AgesClothH.AGES_CLOTH_PIN_ENABLED : 0u;
                if (on && slot.teleport) flags |= AgesClothH.AGES_CLOTH_PIN_TELEPORT;
                if (on && slot.rearm) flags |= AgesClothH.AGES_CLOTH_PIN_REARM;
                var t = ClothCook.Vec(target);
                if (t.x != pin.target.x || t.y != pin.target.y || t.z != pin.target.z || flags != pin.flags) moved = true;
                pin = new AgesClothPin
                {
                    particle = on ? (uint)slot.particle : 0u, flags = flags, target = t,
                    strength = slot.strength, max_distance = slot.maxDistance, break_force = slot.breakForce,
                };
                slot.teleport = slot.rearm = false;
            }
            fixed (AgesClothPin* p = _pinBuffer)
                Report(system.Api.instance_set_pins(system.Context, Handle, p, (uint)count), "instance_set_pins");
            _pushedPins = count;
            cloth.PinsChanged = false;
            if (moved) Disturbed = true;
        }

        /// <summary>Reads pin states and new tears after the step (MAIN, after the jobs). Events wait for <see cref="RaiseEvents"/>.</summary>
        public void AfterStep()
        {
            _stepStamp++;
            var system = ClothSystem.Handle;
            var cloth = Cloth;
            if (_pushedPins > 0)
            {
                if (_stateBuffer.Length < _pushedPins) _stateBuffer = new AgesClothPinState[_pinBuffer.Length];
                uint n = 0;
                int r;
                fixed (AgesClothPinState* p = _stateBuffer)
                    r = system.Api.instance_read_pins(system.Context, Handle, p, (uint)_stateBuffer.Length, &n);
                Report(r, "instance_read_pins");
                for (int i = 0; i < n && i < cloth.Pins.Count; i++)
                {
                    var slot = cloth.Pins[i];
                    var st = _stateBuffer[i];
                    slot.state = new ClothPinState
                    {
                        force = new Vector3(st.force.x, st.force.y, st.force.z),
                        peakForce = st.peak,
                        position = new Vector3(st.position.x, st.position.y, st.position.z),
                        status = Status(st.flags),
                    };
                    if (slot.used && slot.state.status == ClothPinStatus.Broke)
                        _breaks.Add(new ClothPinBreak { pin = i, particle = slot.particle, force = slot.state.force, position = slot.state.position });
                }
            }
            uint total = 0;
            system.Api.instance_read_tears(system.Context, Handle, 0, null, 0, &total);
            if (total > _tearSeen)
            {
                int fresh = (int)(total - _tearSeen);
                if (_tearBuffer.Length < fresh) _tearBuffer = new AgesClothTear[Mathf.NextPowerOfTwo(fresh)];
                fixed (AgesClothTear* t = _tearBuffer)
                    system.Api.instance_read_tears(system.Context, Handle, _tearSeen, t, (uint)fresh, &total);
                var positions = Particles();
                for (int i = 0; i < fresh; i++)
                {
                    var t = _tearBuffer[i];
                    var tear = new ClothTear
                    {
                        a = (int)t.a, b = (int)t.b,
                        triangle0 = t.triangles[0] == AgesClothH.AGES_CLOTH_INDEX_NONE ? -1 : (int)t.triangles[0],
                        triangle1 = t.triangles[1] == AgesClothH.AGES_CLOTH_INDEX_NONE ? -1 : (int)t.triangles[1],
                        stretch = t.stretch,
                    };
                    if (positions.HasValue && t.a < positions.Value.Length && t.b < positions.Value.Length)
                        tear.position = (positions.Value[(int)t.a] + positions.Value[(int)t.b]) * 0.5f;
                    cloth.TearList.Add(tear);
                    _newTears.Add(tear);
                }
                _tearSeen = total;
                if (cloth.hideTornTriangles && Render != null && cloth.asset && cloth.asset.lods.Count > 0)
                {
                    int lod = Mathf.Clamp(Lod, 0, cloth.asset.lods.Count - 1);
                    Render.HideTorn(cloth.asset.render, cloth.asset.lods[lod], lod, cloth.TearList);
                }
            }
        }

        /// <summary>Raises the pin-break and tear events gathered by AfterStep.</summary>
        public void RaiseEvents()
        {
            if (_breaks.Count == 0 && _newTears.Count == 0) return;
            var cloth = Cloth;
            for (int i = 0; i < _breaks.Count; i++) cloth.RaisePinBroke(_breaks[i]);
            for (int i = 0; i < _newTears.Count; i++) cloth.RaiseTorn(_newTears[i]);
            _breaks.Clear();
            _newTears.Clear();
        }

        static ClothPinStatus Status(uint flags)
        {
            if ((flags & AgesClothH.AGES_CLOTH_PIN_STATE_HOLDING) != 0) return ClothPinStatus.Holding;
            if ((flags & AgesClothH.AGES_CLOTH_PIN_STATE_BROKE) != 0) return ClothPinStatus.Broke;
            if ((flags & AgesClothH.AGES_CLOTH_PIN_STATE_RELEASED) != 0) return ClothPinStatus.Released;
            if ((flags & AgesClothH.AGES_CLOTH_PIN_STATE_KINEMATIC) != 0) return ClothPinStatus.Kinematic;
            return ClothPinStatus.Off;
        }

        /// <summary>World positions of the active LOD's particles after the last step, copied at most once per step; null before the first step.</summary>
        public NativeArray<Vector3>? Particles()
        {
            if (!Created || _stepStamp == 0) return null;
            if (_particleStamp == _stepStamp && _particles.IsCreated) return _particles;
            Cloth.Owner?.Finish();
            int n = Cloth.ParticleCount;
            if (!_particles.IsCreated || _particles.Length != n)
            {
                if (_particles.IsCreated) _particles.Dispose();
                _particles = new NativeArray<Vector3>(n, Allocator.Persistent, NativeArrayOptions.UninitializedMemory);
            }
            var view = new AgesView { data = NativeArrayUnsafeUtility.GetUnsafePtr(_particles), count = (ulong)n, stride = (uint)sizeof(Vector3) };
            uint count = 0;
            var system = ClothSystem.Handle;
            if (system.Api.instance_read_particles(system.Context, Handle, AgesClothH.AGES_CLOTH_SPACE_WORLD, &view, null, &count) < 0) return null;
            _particleStamp = _stepStamp;
            return _particles;
        }

        /// <summary>Particles were overwritten: the next read copies them again.</summary>
        public void InvalidateParticles() => _particleStamp = -1;

        public const int MaxCommands = 3;

        public ulong BindingId => BindingIds[Mathf.Min(Lod, BindingIds.Length - 1)];

        AgesClothCommand Command(int type, uint arg) => new AgesClothCommand { instance = Handle, type = type, arg = arg };

        int _reported;

        /// <summary>Keeps a failure on the component; the same code is logged once.</summary>
        public void Report(int result, string what)
        {
            if (result >= 0 || result == _reported) return;
            _reported = result;
            AgesHost.DrainLog();
            Cloth.Error = $"cloth {what} failed: {AgesCore.ResultName(result)} ({result})";
            Debug.LogWarning("[ages] " + Cloth.Error, Cloth);
        }

        // ---- teardown ----------------------------------------------------------

        public void Destroy()
        {
            var system = ClothSystem.Handle;
            if (Created && ClothSystem.IsOpen)
            {
                system.Complete(); // another scheduler's jobs may be in the library
                system.Api.instance_destroy(system.Context, Handle);
            }
            Handle = default;
            for (int i = BindingIds.Length - 1; i >= 0; i--)
                if (BindingIds[i] != 0)
                    ClothSystem.Release(BindingIds[i]);
            BindingIds = Array.Empty<ulong>();
            if (_assetId != 0) ClothSystem.Release(_assetId);
            _assetId = 0;
            Render?.Dispose();
            Render = null;
            if (_particles.IsCreated) _particles.Dispose();
            _particles = default;
            _stepStamp = 0;
            _particleStamp = -1;
        }

        public void Dispose() => Destroy();

        /// <summary>The library is closing: forget the native side without calling it.</summary>
        public void Forget()
        {
            Handle = default;
            BindingIds = Array.Empty<ulong>();
            _assetId = 0;
            _asset = null; // forces a rebuild
            Render?.Dispose();
            Render = null;
            if (_particles.IsCreated) _particles.Dispose();
            _particles = default;
            _stepStamp = 0;
        }

        // ---- colliders ---------------------------------------------------------

        /// <summary>The native colliders of a body's shapes, with convex data pinned for one call.</summary>
        struct ColliderBuffer : IDisposable
        {
            readonly List<GCHandle> _pins;
            GCHandle _colliders;
            public readonly int Count;

            public AgesClothCollider* Pointer => Count == 0 ? null : (AgesClothCollider*)_colliders.AddrOfPinnedObject();

            public ColliderBuffer(ClothBody body)
            {
                _pins = new List<GCHandle>();
                var list = new AgesClothCollider[Mathf.Min(body._shapes.Count, (int)AgesClothH.AGES_CLOTH_MAX_COLLIDERS)];
                int n = 0;
                float component = Largest(body.Component.lossyScale);
                for (int i = 0; i < body._shapes.Count && n < list.Length; i++)
                {
                    var shape = body._shapes[i];
                    int bone = body.Skeleton.IndexOf(shape.transform);
                    if (bone < 0) continue;
                    // The library places sphere and capsule points in an unscaled bone frame, so the
                    // bone's scale relative to the component is applied here.
                    float scale = component > 0 ? Largest(shape.transform.lossyScale) / component : 1;
                    if (Convert(shape, scale, _pins, ref list[n]))
                    {
                        list[n].bone = (uint)bone;
                        n++;
                    }
                }
                Count = n;
                _colliders = GCHandle.Alloc(list, GCHandleType.Pinned);
            }

            static float Largest(Vector3 v) => Mathf.Max(Mathf.Abs(v.x), Mathf.Max(Mathf.Abs(v.y), Mathf.Abs(v.z)));

            static bool Convert(AgesClothShape s, float scale, List<GCHandle> pins, ref AgesClothCollider c)
            {
                c.rotation = new AgesQuat { w = 1 };
                var q = s.LocalRotation;
                switch (s.type)
                {
                    case ClothShapeType.Sphere:
                        c.type = AgesClothH.AGES_CLOTH_COLLIDER_SPHERE;
                        c.p0 = ClothCook.Vec(s.center * scale);
                        c.radius0 = s.radius * scale;
                        return true;
                    case ClothShapeType.Capsule:
                    case ClothShapeType.TaperedCapsule:
                    {
                        s.Segment(out var a, out var b);
                        bool tapered = s.type == ClothShapeType.TaperedCapsule;
                        c.type = tapered ? AgesClothH.AGES_CLOTH_COLLIDER_TAPERED_CAPSULE : AgesClothH.AGES_CLOTH_COLLIDER_CAPSULE;
                        c.p0 = ClothCook.Vec(a * scale);
                        c.p1 = ClothCook.Vec(b * scale);
                        c.radius0 = s.radius * scale;
                        c.radius1 = (tapered ? s.endRadius : s.radius) * scale;
                        if (tapered && s.oneSided)
                        {
                            c.flags = AgesClothH.AGES_CLOTH_COLLIDER_ONE_SIDED;
                            c.one_sided_normal = ClothCook.Vec(q * Vector3.forward);
                        }
                        return true;
                    }
                    case ClothShapeType.Box:
                        // The library scales the centre of a framed shape with the bone.
                        c.type = AgesClothH.AGES_CLOTH_COLLIDER_BOX;
                        c.p0 = ClothCook.Vec(s.center);
                        c.rotation = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
                        c.half_extents = ClothCook.Vec(s.halfExtents * scale);
                        return true;
                    case ClothShapeType.Convex:
                    {
                        if (!ClothHull.TryBuild(s.convexMesh, Vector3.one * scale, out var hull)) return false;
                        var planes = new AgesClothVec4[hull.planes.Length];
                        for (int i = 0; i < planes.Length; i++)
                        {
                            var p = hull.planes[i];
                            planes[i] = new AgesClothVec4 { x = p.x, y = p.y, z = p.z, w = p.w };
                        }
                        var points = new AgesVec3[hull.points.Length];
                        for (int i = 0; i < points.Length; i++) points[i] = ClothCook.Vec(hull.points[i]);
                        c.type = AgesClothH.AGES_CLOTH_COLLIDER_CONVEX;
                        c.p0 = ClothCook.Vec(s.center);
                        c.rotation = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
                        var planePin = GCHandle.Alloc(planes, GCHandleType.Pinned);
                        pins.Add(planePin);
                        c.planes = (AgesClothVec4*)planePin.AddrOfPinnedObject();
                        c.plane_count = (uint)planes.Length;
                        if (points.Length > 0)
                        {
                            var pointPin = GCHandle.Alloc(points, GCHandleType.Pinned);
                            pins.Add(pointPin);
                            c.points = (AgesVec3*)pointPin.AddrOfPinnedObject();
                            c.point_count = (uint)points.Length;
                        }
                        return true;
                    }
                    default:
                        return false;
                }
            }

            public void Dispose()
            {
                foreach (var h in _pins) h.Free();
                _pins.Clear();
                if (_colliders.IsAllocated) _colliders.Free();
            }
        }
    }
}
