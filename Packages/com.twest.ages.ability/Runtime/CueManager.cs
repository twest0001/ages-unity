// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Turns cue events into pooled handler instances.</summary>
    public sealed class CueManager
    {
        struct Instance
        {
            public CueHandler Handler, Prefab;
            public Transform Follow;
            public ulong Actor;
            public uint Tag;
            public float Remaining;
            public bool Lasting;
        }

        readonly AbilityWorld _world;
        readonly List<Instance> _active = new List<Instance>(32);
        readonly Dictionary<CueHandler, Stack<CueHandler>> _pool = new Dictionary<CueHandler, Stack<CueHandler>>();
        Transform _root;

        public CueLibrary Library { get; set; }
        /// <summary>Report cues but spawn nothing (tools and headless worlds).</summary>
        public bool Muted { get; set; }
        public int ActiveCount => _active.Count;
        /// <summary>Every cue, also the ones with no handler.</summary>
        public event Action<int, CueParameters> Cue;

        internal CueManager(AbilityWorld world) => _world = world;

        internal void Handle(in AgesAbEvent e)
        {
            var target = _world.Find(e.actor);
            var p = new CueParameters
            {
                World = _world, Actor = e.actor, Target = target, Instigator = _world.Find(e.other), Tag = e.tag,
                Position = new Vector3(e.pos.x, e.pos.y, e.pos.z), Normal = new Vector3(e.normal.x, e.normal.y, e.normal.z),
                RawMagnitude = e.f0, NormalizedMagnitude = e.f1, Level = e.f2, AbilityLevel = e.f3, Predicted = e.i2 != 0,
            };
            if (p.Position == Vector3.zero && target != null) p.Position = target.CueAnchor.position;
            Cue?.Invoke(e.i0, p);
            if (Muted) return;

            var handlers = AssetStore.Handlers;
            if (e.i1 < 0 || e.i1 >= handlers.Count) return;
            var prefab = handlers[e.i1];
            if (prefab == null) return;

            if (e.i0 == AgesAbilityDefsH.AGES_AB_CUE_EXECUTED)
            {
                var one = Spawn(prefab, p.Position);
                _active.Add(new Instance { Handler = one, Prefab = prefab, Actor = e.actor.id, Tag = e.tag, Remaining = one.lifetime });
                one.OnExecuted(p);
                return;
            }

            int at = Find(e.actor.id, e.tag);
            if (e.i0 == AgesAbilityDefsH.AGES_AB_CUE_REMOVED)
            {
                if (at < 0) return;
                var gone = _active[at];
                gone.Handler.OnRemoved(p);
                // Let what is still fading finish, then pool it.
                gone.Lasting = false;
                gone.Follow = null;
                gone.Remaining = gone.Handler.lifetime;
                _active[at] = gone;
                return;
            }
            if (at < 0)
            {
                var handler = Spawn(prefab, p.Position);
                at = _active.Count;
                _active.Add(new Instance
                {
                    Handler = handler, Prefab = prefab, Actor = e.actor.id, Tag = e.tag, Lasting = true,
                    Follow = target != null ? target.CueAnchor : null,
                });
            }
            if (e.i0 == AgesAbilityDefsH.AGES_AB_CUE_ON_ACTIVE) _active[at].Handler.OnActive(p);
            else _active[at].Handler.WhileActive(p);
        }

        int Find(ulong actor, uint tag)
        {
            for (int i = 0; i < _active.Count; i++)
                if (_active[i].Lasting && _active[i].Actor == actor && _active[i].Tag == tag) return i;
            return -1;
        }

        CueHandler Spawn(CueHandler prefab, Vector3 position)
        {
            if (_root == null) _root = new GameObject("AGES Cues") { hideFlags = HideFlags.DontSave }.transform;
            CueHandler instance = null;
            if (_pool.TryGetValue(prefab, out var free))
                while (free.Count > 0 && instance == null) instance = free.Pop();
            if (instance == null) instance = UnityEngine.Object.Instantiate(prefab, _root);
            instance.transform.SetPositionAndRotation(position + prefab.offset, prefab.transform.rotation);
            instance.gameObject.SetActive(true);
            return instance;
        }

        void Release(int at)
        {
            var instance = _active[at];
            _active[at] = _active[_active.Count - 1];
            _active.RemoveAt(_active.Count - 1);
            if (instance.Handler == null) return;
            instance.Handler.Recycle();
            instance.Handler.gameObject.SetActive(false);
            if (!_pool.TryGetValue(instance.Prefab, out var free)) _pool[instance.Prefab] = free = new Stack<CueHandler>();
            free.Push(instance.Handler);
        }

        internal void Advance(float dt)
        {
            for (int i = _active.Count - 1; i >= 0; i--)
            {
                var instance = _active[i];
                if (instance.Handler == null) { Release(i); continue; }
                if (instance.Follow != null) instance.Handler.transform.position = instance.Follow.position + instance.Handler.offset;
                instance.Handler.Tick(dt);
                if (instance.Lasting) continue;
                instance.Remaining -= dt;
                _active[i] = instance;
                if (instance.Remaining <= 0) Release(i);
            }
        }

        /// <summary>A destroyed actor's lasting cues end.</summary>
        internal void Forget(AgesAbActor actor)
        {
            for (int i = _active.Count - 1; i >= 0; i--)
                if (_active[i].Actor == actor.id && _active[i].Lasting) Release(i);
        }

        internal void Clear()
        {
            _active.Clear();
            _pool.Clear();
            if (_root == null) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(_root.gameObject);
            else UnityEngine.Object.DestroyImmediate(_root.gameObject);
            _root = null;
        }
    }
}
