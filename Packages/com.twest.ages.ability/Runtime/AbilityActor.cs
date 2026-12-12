// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
#if AGES_INPUTSYSTEM
using UnityEngine.InputSystem;
#endif

namespace Ages.Ability
{
    /// <summary>
    /// A component implementing this registers its Ability Actor itself (a network
    /// adapter, once the object has spawned); the actor then does not on enable.
    /// </summary>
    public interface IAbilityActorRegistrar { }

    /// <summary>A GameObject that has attributes, effects and abilities.</summary>
    [DefaultExecutionOrder(-100)]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Ability/Ability Actor")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/AbilityActor.png")]
    public sealed class AbilityActor : MonoBehaviour
    {
        [Serializable]
        public sealed class StartAbility
        {
            [Tooltip("Ability definition granted to this actor at start.")]
            public AbilityDefinition ability;
            [Tooltip("Level the ability is granted at; scalable values are evaluated against it.")]
            public float level = 1;
            [Tooltip("Input id the ability answers to; -1 for none.")] public int inputId = -1;
#if AGES_INPUTSYSTEM
            [Tooltip("Pressing and releasing this action sends the input id.")] public InputActionReference input;
#endif
        }

        [Tooltip("World to live in; the scene's Ability World if empty.")] public AbilityWorldHost host;
        [Tooltip("Attribute schema that defines which attributes this actor has and their limits.")]
        public AttributeSchema schema;
        [Tooltip("Level this actor starts at; scalable values are evaluated against it.")]
        public float level = 1;
        [Tooltip("Abilities granted to this actor when it registers with the world.")]
        public List<StartAbility> abilities = new List<StartAbility>();
        [Tooltip("Effects applied to this actor once, when it registers with the world.")]
        public List<EffectDefinition> startupEffects = new List<EffectDefinition>();
        [Tooltip("Gameplay tags the actor starts with.")]
        public TagContainer initialTags = new TagContainer();
        [Tooltip("Where cues without a position appear; this transform if empty.")] public Transform cueAnchor;

        public AbilityWorld World { get; private set; }
        public AgesAbActor Handle { get; private set; }
        public bool IsRegistered => World != null && World.IsCreated && Handle.id != 0;
        public Transform CueAnchor => cueAnchor != null ? cueAnchor : transform;

        /// <summary>Every event of this actor.</summary>
        public event AbilityEventHandler Event;
        /// <summary>(attribute id, new value, old value).</summary>
        public event Action<uint, float, float> AttributeChanged;
        /// <summary>(tag id, new count).</summary>
        public event Action<uint, int> TagChanged;

        readonly Dictionary<AbilityDefinition, AgesAbGrant> _grants = new Dictionary<AbilityDefinition, AgesAbGrant>();
#if AGES_INPUTSYSTEM
        readonly List<(InputAction action, Action<InputAction.CallbackContext> down, Action<InputAction.CallbackContext> up, bool enabled)> _inputs =
            new List<(InputAction, Action<InputAction.CallbackContext>, Action<InputAction.CallbackContext>, bool)>();
#endif

        void OnEnable()
        {
            if (TryGetComponent<IAbilityActorRegistrar>(out _)) return;
            var owner = host != null ? host : AbilityWorldHost.Current;
            if (owner == null || owner.World == null)
            {
                Debug.LogError($"{name}: no Ability World in the scene (GameObject > AGES > Abilities > Ability World)", this);
                return;
            }
            if (schema == null)
            {
                Debug.LogError($"{name}: Ability Actor needs an attribute schema", this);
                return;
            }
            Register(owner.World);
        }

        /// <summary>Joins a world made from code; scene actors do this on enable.</summary>
        public void Register(AbilityWorld world) => Register(world, default);

        /// <summary>
        /// Joins as a networked actor. Without authority the startup effects and
        /// abilities are not applied here: they replicate from the server.
        /// </summary>
        public void Register(AbilityWorld world, ActorNetIdentity net)
        {
            if (IsRegistered) return;
            UnbindInput();
            _grants.Clear();
            World = world;
            Handle = world.CreateActor(schema, level, EntityId.ToULong(GetEntityId()), initialTags, net);
            world.Bind(this);
            bool authority = net.role == AgesAbilityH.AGES_AB_ROLE_AUTHORITY;
            if (authority)
                foreach (var effect in startupEffects)
                    if (effect != null) world.Apply(effect, Handle, Handle, level);
            foreach (var entry in abilities)
            {
                if (entry?.ability == null) continue;
                if (authority) _grants[entry.ability] = world.Grant(Handle, entry.ability, entry.level, entry.inputId);
                BindInput(entry);
            }
        }

        void OnDisable()
        {
            UnbindInput();
            if (IsRegistered) World.DestroyActor(Handle);
            _grants.Clear();
            Handle = default;
            World = null;
        }

        void BindInput(StartAbility entry)
        {
#if AGES_INPUTSYSTEM
            var action = entry.input != null ? entry.input.action : null;
            if (action == null || entry.inputId < 0) return;
            int id = entry.inputId;
            Action<InputAction.CallbackContext> down = _ => { if (IsRegistered) World.Input(Handle, id, true); };
            Action<InputAction.CallbackContext> up = _ => { if (IsRegistered) World.Input(Handle, id, false); };
            action.started += down;
            action.canceled += up;
            bool enabledHere = !action.enabled;
            if (enabledHere) action.Enable();
            _inputs.Add((action, down, up, enabledHere));
#endif
        }

        void UnbindInput()
        {
#if AGES_INPUTSYSTEM
            foreach (var (action, down, up, enabledHere) in _inputs)
            {
                action.started -= down;
                action.canceled -= up;
                if (enabledHere) action.Disable();
            }
            _inputs.Clear();
#endif
        }

        internal void Raise(in AgesAbEvent e)
        {
            if (e.kind == AgesAbilityH.AGES_AB_EV_ATTRIBUTE_CHANGED) AttributeChanged?.Invoke(e.tag, e.f0, e.f1);
            else if (e.kind == AgesAbilityH.AGES_AB_EV_TAG_CHANGED) TagChanged?.Invoke(e.tag, e.i0);
            Event?.Invoke(World, e);
        }

        // ---- shortcuts -------------------------------------------------------------

        public float Get(string attribute) => IsRegistered ? World.Get(Handle, attribute) : float.NaN;
        public bool HasTag(string tag) => IsRegistered && World.HasTag(Handle, tag);

        public AgesAbGrant GrantOf(AbilityDefinition ability) =>
            ability != null && _grants.TryGetValue(ability, out var g) ? g : default;

        public AgesAbActivateResult TryActivate(AbilityDefinition ability)
        {
            var grant = GrantOf(ability);
            return grant.id != 0 ? World.TryActivate(grant) : World.TryActivate(Handle, ability);
        }

        public AgesAbApplyResult Apply(EffectDefinition effect, AbilityActor source = null, float effectLevel = 1) =>
            World.Apply(effect, Handle, source != null ? source.Handle : Handle, effectLevel);

        public int SendEvent(string tag, float magnitude = 0, AbilityActor instigator = null) =>
            World.SendEvent(Handle, tag, magnitude, instigator != null ? instigator.Handle : default);
    }
}
