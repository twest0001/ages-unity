// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using Unity.Jobs;
using UnityEngine;

namespace Ages.Ability
{
    public delegate void AbilityEventHandler(AbilityWorld world, in AgesAbEvent e);

    /// <summary>How a world is created.</summary>
    [Serializable]
    public struct AbilityWorldSettings
    {
        [Tooltip("The same seed and the same calls give the same results.")] public ulong seed;
        [Tooltip("Expected maximum number of actors, used to reserve memory up front; 0 lets the world grow.")]
        public uint maxActorsHint;
        [Tooltip("Periods run at most this many times in one long frame; 0 means no limit.")] public uint maxPeriodCatchup;
        [Tooltip("Step the world once a frame from the player loop.")] public bool autoStep;
        [Tooltip("AGES_AB_NET_*: 0 standalone, 1 server, 2 client.")] public int netMode;

        public static AbilityWorldSettings Default => new AbilityWorldSettings { seed = 1, maxActorsHint = 64, autoStep = true };
    }

    /// <summary>How a networked actor is known; all zero for a local, authoritative one.</summary>
    public struct ActorNetIdentity
    {
        public ulong netId;
        public ulong ownerPeer;
        /// <summary>AGES_AB_ROLE_*: 0 authority, 1 autonomous, 2 simulated.</summary>
        public int role;
    }

    /// <summary>
    /// One native ability world and its host side: it steps the frame job, hands events
    /// to behaviours, waits, cues and actors, and offers every library call in C# types.
    /// Main thread only.
    /// </summary>
    public sealed unsafe class AbilityWorld : IDisposable
    {
        struct Running
        {
            public AbilityBehaviour Behaviour;
            public AbilityContext Context;
            public bool PerActivation;
        }

        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
        static readonly List<AbilityWorld> s_Live = new List<AbilityWorld>();
        public static IReadOnlyList<AbilityWorld> Live => s_Live;

        readonly Dictionary<ulong, AbilityActor> _components = new Dictionary<ulong, AbilityActor>();
        readonly Dictionary<ulong, Running> _running = new Dictionary<ulong, Running>();
        readonly Dictionary<ulong, AbilityBehaviour> _perGrant = new Dictionary<ulong, AbilityBehaviour>();
        readonly Dictionary<ulong, Stack<AbilityBehaviour>> _pool = new Dictionary<ulong, Stack<AbilityBehaviour>>();
        readonly HashSet<(ulong, int, uint)> _watched = new HashSet<(ulong, int, uint)>();
        AgesAbEvent[] _events = new AgesAbEvent[256];
        int _head, _tail;
        bool _pumping, _warnedLoop;
        NativeArray<int> _status;
        AgesAbWorld _world;

        public AgesAbWorld Handle => _world;
        public bool IsCreated => _world.id != 0;
        /// <summary>Seconds simulated since the world was created.</summary>
        public double Time { get; private set; }
        public long Frame { get; private set; }
        public bool AutoStep { get; set; }
        public WaitScheduler Waits { get; } = new WaitScheduler();
        public CueManager Cues { get; }
        /// <summary>Whether the last frame job ran as Burst code.</summary>
        public bool LastJobWasBursted { get; private set; }
        /// <summary>Every event, after behaviours, waits and cues have seen it.</summary>
        public event AbilityEventHandler Event;
        public IEnumerable<AbilityActor> Actors => _components.Values;

        AbilityWorld(in AbilityWorldSettings settings)
        {
            var desc = new AgesAbWorldDesc
            {
                size = (uint)sizeof(AgesAbWorldDesc),
                version = AgesAbilityH.AGES_AB_WORLD_DESC_VERSION,
                net_mode = settings.netMode,
                max_actors_hint = settings.maxActorsHint,
                max_period_catchup = settings.maxPeriodCatchup,
                seed = settings.seed,
            };
            AgesAbWorld world;
            Check(Abilities.Api.world_create(Abilities.Context, &desc, &world), "world_create");
            _world = world;
            _status = new NativeArray<int>(2, Allocator.Persistent);
            AutoStep = settings.autoStep;
            Cues = new CueManager(this);
            s_Live.Add(this);
            AbilitySwap.Install();
            AbilityPlayerLoop.Install();
        }

        /// <summary>Registers the database's content (if any) and creates a world.</summary>
        public static AbilityWorld Create(AbilityDatabase database = null, AbilityWorldSettings? settings = null)
        {
            Abilities.Open();
            if (database != null) AssetStore.Add(database.assets, database.tags, database.cues);
            return new AbilityWorld(settings ?? AbilityWorldSettings.Default);
        }

        public void Dispose()
        {
            if (!IsCreated) return;
            s_Live.Remove(this);
            Waits.Clear();
            Cues.Clear();
            _running.Clear();
            _perGrant.Clear();
            _pool.Clear();
            _components.Clear();
            _watched.Clear();
            _head = _tail = 0;
            if (Abilities.Handle.IsAttached)
            {
                Abilities.Handle.Complete();
                Abilities.Api.world_destroy(Abilities.Context, _world);
                AgesHost.DrainLog();
            }
            _world = default;
            if (_status.IsCreated) _status.Dispose();
        }

        static void Check(int result, string what)
        {
            AgesHost.DrainLog();
            AgesCore.Check(result, what);
        }

        void* Ctx => Abilities.Context;
        ref AgesAbilityApi Api => ref Abilities.Handle.Api;

        // ---- actors ----------------------------------------------------------------

        public AgesAbActor CreateActor(AttributeSchema schema, float level = 1, ulong user = 0, TagContainer initialTags = null,
                                       ActorNetIdentity net = default)
        {
            var desc = Describe(schema, level, user, initialTags);
            desc.net_id = net.netId;
            desc.owner_peer = net.ownerPeer;
            desc.net_role = net.role;
            AgesAbActor actor;
            Check(Api.actors_create(Ctx, _world, &desc, 1, &actor), "actors_create");
            Pump();
            return actor;
        }

        /// <summary>An actor from a full description (net id, owner peer and role for adapters).</summary>
        public AgesAbActor CreateActor(AgesAbActorDesc desc)
        {
            AgesAbActor actor;
            Check(Api.actors_create(Ctx, _world, &desc, 1, &actor), "actors_create");
            Pump();
            return actor;
        }

        /// <summary>Delivers events raised by calls made straight on <see cref="Abilities.Api"/>.</summary>
        public void DispatchEvents() => Pump();

        /// <summary>Many data-only actors at once (crowds).</summary>
        public void CreateActors(AttributeSchema schema, NativeArray<AgesAbActor> into, float level = 1)
        {
            var descs = new NativeArray<AgesAbActorDesc>(into.Length, Allocator.Temp);
            var desc = Describe(schema, level, 0, null);
            for (int i = 0; i < descs.Length; i++) descs[i] = desc;
            Check(Api.actors_create(Ctx, _world, (AgesAbActorDesc*)descs.GetUnsafePtr(), (uint)descs.Length,
                (AgesAbActor*)into.GetUnsafePtr()), "actors_create");
            descs.Dispose();
            Pump();
        }

        AgesAbActorDesc Describe(AttributeSchema schema, float level, ulong user, TagContainer tags)
        {
            if (schema == null) throw new ArgumentNullException(nameof(schema));
            if (AssetStore.Asset(schema.Id) == null) AssetStore.Add(new AbilityAsset[] { schema });
            return new AgesAbActorDesc
            {
                schema = schema.Id,
                level = level,
                user = user,
                initial_tags = tags != null ? tags.ToSet() : default,
            };
        }

        public void DestroyActor(AgesAbActor actor)
        {
            if (!IsCreated) return;
            Check(Api.actors_destroy(Ctx, _world, &actor, 1), "actors_destroy");
            Pump();
            _components.Remove(actor.id);
            Cues.Forget(actor);
        }

        public void DestroyActors(NativeArray<AgesAbActor> actors)
        {
            if (!IsCreated || actors.Length == 0) return;
            Check(Api.actors_destroy(Ctx, _world, (AgesAbActor*)actors.GetUnsafePtr(), (uint)actors.Length), "actors_destroy");
            Pump();
        }

        internal void Bind(AbilityActor component)
        {
            _components[component.Handle.id] = component;
            Watch(component.Handle, AgesAbilityH.AGES_AB_WATCH_ALL_ATTRIBUTES, 0);
            Watch(component.Handle, AgesAbilityH.AGES_AB_WATCH_ALL_TAGS, 0);
        }

        /// <summary>The component of an actor, or null for a data-only actor.</summary>
        public AbilityActor Find(AgesAbActor actor) => _components.TryGetValue(actor.id, out var a) ? a : null;

        public AgesAbActorInfo Info(AgesAbActor actor)
        {
            var info = new AgesAbActorInfo { size = (uint)sizeof(AgesAbActorInfo), version = AgesAbilityH.AGES_AB_ACTOR_INFO_VERSION };
            Check(Api.actor_info(Ctx, _world, actor, &info), "actor_info");
            return info;
        }

        public void SetLevel(AgesAbActor actor, float level, bool resetBases = false)
        {
            Check(Api.actor_set_level(Ctx, _world, actor, level, resetBases ? 1u : 0u), "actor_set_level");
            Pump();
        }

        /// <summary>Asks for change events (component actors report all of theirs already).</summary>
        public uint Watch(AgesAbActor actor, int kind, uint key)
        {
            if (_watched.Add((actor.id, kind, key)))
            {
                var watch = new AgesAbWatch { actor = actor, kind = kind, key = key, enable = 1 };
                Check(Api.watches_set(Ctx, _world, &watch, 1), "watches_set");
            }
            return key;
        }

        // ---- attributes and tags ---------------------------------------------------

        /// <summary>Current value; NaN if the actor lacks the attribute.</summary>
        public float Get(AgesAbActor actor, uint attribute)
        {
            var r = new AgesAbAttrRef { actor = actor, attribute = attribute };
            float current = float.NaN;
            Check(Api.attributes_read(Ctx, _world, &r, 1, &current, null), "attributes_read");
            return current;
        }

        public float Get(AgesAbActor actor, string attribute) => Get(actor, AgesName.Id(attribute));

        public float GetBase(AgesAbActor actor, string attribute)
        {
            var r = new AgesAbAttrRef { actor = actor, attribute = AgesName.Id(attribute) };
            float value = float.NaN;
            Check(Api.attributes_read(Ctx, _world, &r, 1, null, &value), "attributes_read");
            return value;
        }

        public void SetBase(AgesAbActor actor, string attribute, float value)
        {
            var w = new AgesAbAttrWrite { actor = actor, attribute = AgesName.Id(attribute), value = value };
            Check(Api.attributes_set_base(Ctx, _world, &w, 1), "attributes_set_base");
            Pump();
        }

        /// <summary>One attribute over many actors (health bars).</summary>
        public void ReadColumn(uint attribute, NativeArray<AgesAbActor> actors, NativeArray<float> current)
        {
            if (current.Length < actors.Length) throw new ArgumentException("output is shorter than the actor list", nameof(current));
            Check(Api.attributes_read_column(Ctx, _world, attribute, (AgesAbActor*)actors.GetUnsafeReadOnlyPtr(),
                (uint)actors.Length, (float*)current.GetUnsafePtr(), null), "attributes_read_column");
        }

        /// <summary>The modifiers behind an attribute's current value.</summary>
        public void Modifiers(AgesAbActor actor, uint attribute, List<AgesAbModInfo> into)
        {
            into.Clear();
            uint count = 0;
            Api.attribute_mods(Ctx, _world, actor, attribute, null, 0, &count);
            AgesHost.DrainLog();
            if (count == 0) return;
            var mods = new NativeArray<AgesAbModInfo>((int)count, Allocator.Temp);
            Check(Api.attribute_mods(Ctx, _world, actor, attribute, (AgesAbModInfo*)mods.GetUnsafePtr(), count, &count), "attribute_mods");
            for (int i = 0; i < count; i++) into.Add(mods[i]);
            mods.Dispose();
        }

        public void AddTag(AgesAbActor actor, string tag, int count = 1)
        {
            var delta = new AgesAbTagDelta { actor = actor, tag = AgesTagId.Of(tag), delta = count };
            Check(Api.tags_add_loose(Ctx, _world, &delta, 1), "tags_add_loose");
            Pump();
        }

        public void RemoveTag(AgesAbActor actor, string tag, int count = 1) => AddTag(actor, tag, -count);

        /// <summary>How often the actor has the tag or a child of it.</summary>
        public int TagCount(AgesAbActor actor, string tag)
        {
            int n = 0;
            Check(Api.tags_count(Ctx, _world, actor, AgesTagId.Of(tag), &n), "tags_count");
            return n;
        }

        public bool HasTag(AgesAbActor actor, string tag) => TagCount(actor, tag) > 0;

        public void Tags(AgesAbActor actor, List<(uint tag, int count)> into, bool withParents = false)
        {
            into.Clear();
            uint flags = withParents ? AgesAbilityH.AGES_AB_TAGS_WITH_PARENTS : AgesAbilityH.AGES_AB_TAGS_EXPLICIT;
            uint total = 0;
            Api.tags_read(Ctx, _world, actor, flags, null, null, 0, &total);
            AgesHost.DrainLog();
            if (total == 0) return;
            var ids = new NativeArray<uint>((int)total, Allocator.Temp);
            var counts = new NativeArray<int>((int)total, Allocator.Temp);
            Check(Api.tags_read(Ctx, _world, actor, flags, (uint*)ids.GetUnsafePtr(), (int*)counts.GetUnsafePtr(), total, &total), "tags_read");
            for (int i = 0; i < total; i++) into.Add((ids[i], counts[i]));
            ids.Dispose();
            counts.Dispose();
        }

        // ---- effects ---------------------------------------------------------------

        /// <summary>A spec to adjust (set-by-caller values, dynamic tags) before applying.</summary>
        public AgesAbEffectSpec Spec(EffectDefinition effect, AgesAbActor target, AgesAbActor source = default, float level = 1)
        {
            if (effect == null) throw new ArgumentNullException(nameof(effect));
            if (AssetStore.Asset(effect.Id) == null) AssetStore.Add(new AbilityAsset[] { effect });
            return new AgesAbEffectSpec
            {
                def = effect.Id,
                target = target,
                source = source.id != 0 ? source : target,
                level = level,
                ability_level = 1,
                stack_count = 1,
            };
        }

        public AgesAbApplyResult Apply(in AgesAbEffectSpec spec)
        {
            var s = spec;
            AgesAbApplyResult result;
            Check(Api.effects_apply(Ctx, _world, &s, 1, &result), "effects_apply");
            Pump();
            return result;
        }

        public AgesAbApplyResult Apply(EffectDefinition effect, AgesAbActor target, AgesAbActor source = default, float level = 1) =>
            Apply(Spec(effect, target, source, level));

        public void ApplyBatch(NativeArray<AgesAbEffectSpec> specs, NativeArray<AgesAbApplyResult> results = default)
        {
            if (specs.Length == 0) return;
            var temp = results.IsCreated ? results : new NativeArray<AgesAbApplyResult>(specs.Length, Allocator.Temp);
            Check(Api.effects_apply(Ctx, _world, (AgesAbEffectSpec*)specs.GetUnsafePtr(), (uint)specs.Length,
                (AgesAbApplyResult*)temp.GetUnsafePtr()), "effects_apply");
            if (!results.IsCreated) temp.Dispose();
            Pump();
        }

        /// <summary>Removes stacks of an active effect; -1 removes it whole.</summary>
        public void Remove(AgesAbEffect effect, int stacks = -1)
        {
            var r = new AgesAbEffectRemove { effect = effect, stacks = stacks };
            Check(Api.effects_remove(Ctx, _world, &r, 1), "effects_remove");
            Pump();
        }

        public int RemoveWithTags(AgesAbActor actor, TagContainer effectOrGrantedTags)
        {
            var filter = new AgesAbEffectFilter { any_owning_tags = effectOrGrantedTags.ToSet() };
            uint removed = 0;
            Check(Api.effects_remove_matching(Ctx, _world, actor, &filter, -1, &removed), "effects_remove_matching");
            Pump();
            return (int)removed;
        }

        public void Effects(AgesAbActor actor, List<AgesAbEffect> into)
        {
            into.Clear();
            uint count = 0;
            Api.effects_list(Ctx, _world, actor, null, null, 0, &count);
            AgesHost.DrainLog();
            if (count == 0) return;
            var list = new NativeArray<AgesAbEffect>((int)count, Allocator.Temp);
            Check(Api.effects_list(Ctx, _world, actor, null, (AgesAbEffect*)list.GetUnsafePtr(), count, &count), "effects_list");
            for (int i = 0; i < count; i++) into.Add(list[i]);
            list.Dispose();
        }

        public bool TryInfo(AgesAbEffect effect, out AgesAbEffectInfo info)
        {
            var i = new AgesAbEffectInfo { size = (uint)sizeof(AgesAbEffectInfo), version = AgesAbilityH.AGES_AB_EFFECT_INFO_VERSION };
            int r = Api.effect_info(Ctx, _world, effect, &i);
            AgesHost.DrainLog();
            info = i;
            return r >= 0;
        }

        // ---- abilities -------------------------------------------------------------

        public AgesAbGrant Grant(AgesAbActor actor, AbilityDefinition ability, float level = 1, int inputId = -1, ulong sourceObject = 0)
        {
            if (ability == null) throw new ArgumentNullException(nameof(ability));
            if (AssetStore.Asset(ability.Id) == null) AssetStore.Add(new AbilityAsset[] { ability });
            var desc = new AgesAbGrantDesc
            {
                actor = actor, def = ability.Id, level = level, input_id = inputId, source_object = sourceObject,
            };
            AgesAbGrant grant;
            Check(Api.abilities_grant(Ctx, _world, &desc, 1, &grant), "abilities_grant");
            Pump();
            return grant;
        }

        public void RemoveGrant(AgesAbGrant grant)
        {
            Check(Api.abilities_remove(Ctx, _world, &grant, 1, 0), "abilities_remove");
            Pump();
        }

        public void Grants(AgesAbActor actor, List<AgesAbGrant> into)
        {
            into.Clear();
            uint count = 0;
            Api.grants_list(Ctx, _world, actor, null, 0, &count);
            AgesHost.DrainLog();
            if (count == 0) return;
            var list = new NativeArray<AgesAbGrant>((int)count, Allocator.Temp);
            Check(Api.grants_list(Ctx, _world, actor, (AgesAbGrant*)list.GetUnsafePtr(), count, &count), "grants_list");
            for (int i = 0; i < count; i++) into.Add(list[i]);
            list.Dispose();
        }

        public AgesAbGrantInfo Info(AgesAbGrant grant)
        {
            var info = new AgesAbGrantInfo { size = (uint)sizeof(AgesAbGrantInfo), version = AgesAbilityH.AGES_AB_GRANT_INFO_VERSION };
            Check(Api.grant_info(Ctx, _world, grant, &info), "grant_info");
            return info;
        }

        public AgesAbCanActivate CanActivate(AgesAbGrant grant)
        {
            AgesAbCanActivate can;
            Check(Api.abilities_can_activate(Ctx, _world, grant, &can), "abilities_can_activate");
            return can;
        }

        public AgesAbActivateResult TryActivate(AgesAbGrant grant) =>
            Activate(new AgesAbActivateReq { mode = AgesAbilityH.AGES_AB_ACTIVATE_BY_GRANT, grant = grant });

        public AgesAbActivateResult TryActivate(AgesAbActor actor, AbilityDefinition ability) =>
            Activate(new AgesAbActivateReq { mode = AgesAbilityH.AGES_AB_ACTIVATE_BY_DEF, actor = actor, def = ability.Id });

        /// <summary>Every ability of the actor that has one of the tags.</summary>
        public AgesAbActivateResult TryActivate(AgesAbActor actor, TagContainer tags) =>
            Activate(new AgesAbActivateReq { mode = AgesAbilityH.AGES_AB_ACTIVATE_BY_TAGS, actor = actor, tags = tags.ToSet() });

        AgesAbActivateResult Activate(AgesAbActivateReq request)
        {
            AgesAbActivateResult result;
            Check(Api.abilities_try_activate(Ctx, _world, &request, 1, &result), "abilities_try_activate");
            Pump();
            return result;
        }

        /// <summary>Pays the cost and starts the cooldown.</summary>
        public bool Commit(AgesAbActivation activation)
        {
            int result = 0;
            Check(Api.abilities_commit(Ctx, _world, &activation, 1, AgesAbilityH.AGES_AB_COMMIT_ALL, &result), "abilities_commit");
            Pump();
            return result == AgesAbilityH.AGES_AB_ACT_OK;
        }

        public void End(AgesAbActivation activation, bool cancelled = false)
        {
            if (!IsActive(activation)) return;
            Check(Api.abilities_end(Ctx, _world, &activation, 1, cancelled ? AgesAbilityH.AGES_AB_END_CANCELLED : 0u), "abilities_end");
            Pump();
        }

        public void CancelAbilities(AgesAbActor actor, TagContainer withTags = null, TagContainer withoutTags = null)
        {
            var request = new AgesAbCancelReq
            {
                actor = actor,
                with_tags = withTags != null ? withTags.ToSet() : default,
                without_tags = withoutTags != null ? withoutTags.ToSet() : default,
            };
            Check(Api.abilities_cancel(Ctx, _world, &request, 1), "abilities_cancel");
            Pump();
        }

        public bool IsActive(AgesAbActivation activation) => TryInfo(activation, out _);

        public bool TryInfo(AgesAbActivation activation, out AgesAbActivationInfo info)
        {
            var i = new AgesAbActivationInfo { size = (uint)sizeof(AgesAbActivationInfo), version = AgesAbilityH.AGES_AB_ACTIVATION_INFO_VERSION };
            int r = IsCreated ? Api.activation_info(Ctx, _world, activation, &i) : -1;
            AgesHost.DrainLog();
            info = i;
            return r >= 0;
        }

        public void Activations(AgesAbActor actor, List<AgesAbActivation> into)
        {
            into.Clear();
            uint count = 0;
            Api.activations_list(Ctx, _world, actor, null, 0, &count);
            AgesHost.DrainLog();
            if (count == 0) return;
            var list = new NativeArray<AgesAbActivation>((int)count, Allocator.Temp);
            Check(Api.activations_list(Ctx, _world, actor, (AgesAbActivation*)list.GetUnsafePtr(), count, &count), "activations_list");
            for (int i = 0; i < count; i++) into.Add(list[i]);
            list.Dispose();
        }

        // ---- input, events, cues ---------------------------------------------------

        public void Input(AgesAbActor actor, int inputId, bool pressed)
        {
            var input = new AgesAbInput { actor = actor, input_id = inputId, pressed = pressed ? 1 : 0 };
            Check(Api.inputs_send(Ctx, _world, &input, 1), "inputs_send");
            Pump();
        }

        /// <summary>Answers the actor's WaitConfirmCancel.</summary>
        public void Confirm(AgesAbActor actor, bool confirmed = true) => Waits.Confirm(actor.id, confirmed);

        /// <summary>A gameplay event: runs triggered abilities and completes waits. Returns how many triggered.</summary>
        public int SendEvent(AgesAbActor target, string tag, float magnitude = 0, AgesAbActor instigator = default, ulong user = 0)
        {
            var e = new AgesAbGameplayEvent
            {
                target = target, instigator = instigator, tag = AgesTagId.Of(tag), magnitude = magnitude, user = user,
            };
            uint triggered = 0;
            Check(Api.gameplay_events_send(Ctx, _world, &e, 1, &triggered), "gameplay_events_send");
            Pump();
            return (int)triggered;
        }

        /// <summary>A cue not tied to an effect (animation events, scripts).</summary>
        public void SendCue(AgesAbActor actor, string tag, int op = AgesAbilityH.AGES_AB_CUE_OP_EXECUTE,
                            float magnitude = 0, Vector3? location = null)
        {
            var cue = new AgesAbCueSend { actor = actor, instigator = actor, tag = AgesTagId.Of(tag), op = op, raw_magnitude = magnitude, level = 1 };
            if (location.HasValue)
            {
                cue.location = new AgesVec3 { x = location.Value.x, y = location.Value.y, z = location.Value.z };
                cue.flags = AgesAbilityH.AGES_AB_SPEC_HAS_ORIGIN;
            }
            Check(Api.cues_send(Ctx, _world, &cue, 1), "cues_send");
            Pump();
        }

        /// <summary>The library's description of an actor, for debugging.</summary>
        public string DebugJson(AgesAbActor actor)
        {
            var world = _world;
            return System.Text.Encoding.UTF8.GetString(Abilities.Capture(
                w => Abilities.Api.debug_actor_json(Abilities.Context, world, actor, (AgesWriter*)w), "debug_actor_json"));
        }

        // ---- frame -----------------------------------------------------------------

        /// <summary>Advances timers, periods and expiry by dt, then delivers events and due waits.</summary>
        public void Step(float dt)
        {
            if (!IsCreated) return;
            Abilities.Handle.Complete();
            Pump();
            uint count = 0;
            Check(Api.frame_begin(Ctx, _world, dt, &count), "frame_begin");
            if (count > 0)
            {
                _status[0] = 0;
                new AbilityFrameJob { World = _world, Count = (int)count, Status = _status }
                    .Schedule(AbilityFrameJob.Batches((int)count), 1).Complete();
                LastJobWasBursted = _status[1] != 0;
                if (_status[0] < 0) Check(_status[0], "frame_advance_range");
            }
            Check(Api.frame_end(Ctx, _world), "frame_end");
            Time += dt;
            Frame++;
            Pump();
            Waits.Advance(Time);
            Cues.Advance(dt);
        }

        // Copies the library's events out (its pointer dies at the next call), then
        // dispatches them in order. Handlers may call back in; their events queue here.
        void Pump()
        {
            if (_pumping) return;
            _pumping = true;
            try
            {
                for (int n = 0; ; n++)
                {
                    Drain();
                    if (_head == _tail) break;
                    if (n == 100000)
                    {
                        if (!_warnedLoop) Debug.LogWarning("[ages:ability] events keep producing events; the rest waits for the next call");
                        _warnedLoop = true;
                        break;
                    }
                    var e = _events[_head++];
                    try { Dispatch(e); }
                    catch (Exception ex) { Debug.LogException(ex); }
                }
            }
            finally { _pumping = false; }
        }

        void Drain()
        {
            AgesAbEvent* events = null;
            ulong count = 0;
            Check(Api.events_get(Ctx, _world, &events, &count), "events_get");
            if (_head == _tail) _head = _tail = 0;
            if (count == 0) return;
            int n = (int)count;
            if (_tail + n > _events.Length) Array.Resize(ref _events, Math.Max(_events.Length * 2, _tail + n));
            fixed (AgesAbEvent* into = &_events[_tail])
                UnsafeUtility.MemCpy(into, events, (long)n * sizeof(AgesAbEvent));
            _tail += n;
            Check(Api.events_consume(Ctx, _world, count), "events_consume");
        }

        void Dispatch(in AgesAbEvent e)
        {
            switch (e.kind)
            {
                case AgesAbilityH.AGES_AB_EV_ABILITY_ACTIVATED: Start(e); break;
                case AgesAbilityH.AGES_AB_EV_ABILITY_ENDED: Stop(e); break;
                case AgesAbilityH.AGES_AB_EV_ABILITY_REMOVED: _perGrant.Remove(e.handle); break;
                case AgesAbilityH.AGES_AB_EV_INPUT:
                    if (_running.TryGetValue(e.handle, out var running) && running.Behaviour != null)
                        running.Behaviour.OnInput(running.Context, e.i1 != 0);
                    break;
                case AgesAbilityH.AGES_AB_EV_CUE: Cues.Handle(e); break;
            }
            if (Waits.Pending > 0) Waits.OnEvent(e);
            Find(e.actor)?.Raise(e);
            Event?.Invoke(this, e);
        }

        void Start(in AgesAbEvent e)
        {
            var definition = AssetStore.Asset(e.asset) as AbilityDefinition;
            if (definition == null || definition.behaviour == null) return;
            bool perActivation = definition.instancing == Instancing.PerExecution;
            AbilityBehaviour behaviour = null;
            if (perActivation)
            {
                if (_pool.TryGetValue(e.asset, out var free) && free.Count > 0) behaviour = free.Pop();
            }
            else _perGrant.TryGetValue(e.handle2, out behaviour);
            if (behaviour == null)
            {
                behaviour = definition.behaviour.Clone();
                if (!perActivation) _perGrant[e.handle2] = behaviour;
            }
            var context = new AbilityContext(this, e, definition);
            _running[e.handle] = new Running { Behaviour = behaviour, Context = context, PerActivation = perActivation };
            // The script runs to its first await; auto-ended abilities end after it.
            behaviour.OnActivate(context);
        }

        void Stop(in AgesAbEvent e)
        {
            Waits.Cancel(e.handle);
            if (!_running.TryGetValue(e.handle, out var running)) return;
            _running.Remove(e.handle);
            running.Behaviour.OnEnd(running.Context, e.i0 != 0);
            if (!running.PerActivation) return;
            if (!_pool.TryGetValue(e.asset, out var free)) _pool[e.asset] = free = new Stack<AbilityBehaviour>();
            free.Push(running.Behaviour);
        }
    }

    /// <summary>Re-registers the content into a new image during a hot swap.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    sealed unsafe class AbilitySwap : IHotSwapParticipant
    {
        static readonly AbilitySwap s_Instance = new AbilitySwap();
        public static void Install() => HotSwap.Add(s_Instance);
        public string SystemName => "ability";
        public bool ReRegisterAssets(void* ctx, void* api) => AssetStore.ReRegister(ctx, api);
        public void OnSwapped(in AgesSwapReport report) { }
    }
}
