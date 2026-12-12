// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Ability;
using UnityEngine;

namespace Ages.Samples.AbilityArena
{
    /// <summary>
    /// A scripted two-against-two fight. Everything follows from the frame number and a
    /// seeded generator, so two runs are the same and the validator can check them.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // set by Begin and cleared by End
    public sealed class ArenaFight : MonoBehaviour, IAbilityValidationScene
    {
        public const float FixedDt = 1f / 60f;
        public const int LoopFrames = 30 * 60;
        const int TurnFrames = 30;

        public AbilityWorldHost host;
        public ArenaHero[] heroes = new ArenaHero[0];
        public AbilityActor[] dummies = new AbilityActor[0];
        public AbilityDefinition fireball, heal, haste, stun, shield, regen;
        public EffectDefinition dummyHit;
        public AttributeSchema crowdSchema;
        public EffectDefinition crowdRegen, crowdBurning;
        public ArenaCrowd crowd;
        public Transform projectileTemplate;
        [Tooltip("Run the script in Play mode.")] public bool autoRun = true;

        struct Projectile
        {
            public Transform Body;
            public Vector3 From, To;
            public float Elapsed, Seconds;
        }

        public static ArenaFight Current { get; private set; }

        public AbilityWorld World { get; private set; }
        public int Frame { get; private set; }
        public int KnockOuts { get; private set; }
        public int Casts { get; private set; }
        /// <summary>The checksum after every 60th frame since Begin.</summary>
        public readonly List<ulong> Checkpoints = new List<ulong>(256);

        readonly List<Projectile> _projectiles = new List<Projectile>(16);
        readonly Stack<Transform> _spare = new Stack<Transform>();
        uint _random;
        float _behind;
        bool _ownsWorld;
        uint _health, _maxHealth, _mana, _shieldId;

        public string ValidationId => "ability-arena";

        void Start()
        {
            if (autoRun) Begin();
        }

        void Update()
        {
            // Fixed ticks whatever the frame rate: the script is a function of the tick count.
            if (!autoRun || World == null || !World.IsCreated) return;
            _behind = Mathf.Min(_behind + Time.deltaTime, 4 * FixedDt);
            while (_behind >= FixedDt - 1e-5f)
            {
                _behind -= FixedDt;
                Tick(FixedDt);
            }
        }

        void OnDisable() => End();

        public AbilityWorld Begin()
        {
            if (World != null && World.IsCreated) return World;
            Current = this;
            _random = 0x9E3779B9u;
            Frame = KnockOuts = Casts = 0;
            _behind = 0;
            Checkpoints.Clear();
            _health = AgesName.Id("Health");
            _maxHealth = AgesName.Id("MaxHealth");
            _mana = AgesName.Id("Mana");
            _shieldId = AgesName.Id("Shield");
            _ownsWorld = !Application.isPlaying;
            if (_ownsWorld)
            {
                // Edit mode (the batch validator): no component callbacks run.
                World = AbilityWorld.Create(host.database, host.settings);
                World.Cues.Muted = true;
                foreach (var hero in heroes) hero.Actor.Register(World);
                foreach (var dummy in dummies) dummy.Register(World);
            }
            else World = host.World;
            World.AutoStep = false;
            return World;
        }

        public void End()
        {
            if (_ownsWorld) World?.Dispose();
            World = null;
            _projectiles.Clear();
            _spare.Clear();
            if (Current == this) Current = null;
        }

        /// <summary>Starts the fight over in a fresh world (Play mode).</summary>
        public void Restart()
        {
            foreach (var hero in heroes) hero.gameObject.SetActive(false);
            foreach (var dummy in dummies) dummy.gameObject.SetActive(false);
            if (crowd != null) crowd.Clear();
            host.enabled = false;
            host.enabled = true;
            foreach (var hero in heroes) hero.gameObject.SetActive(true);
            foreach (var dummy in dummies) dummy.gameObject.SetActive(true);
            World = null;
            Begin();
        }

        uint Next()
        {
            _random ^= _random << 13;
            _random ^= _random >> 17;
            _random ^= _random << 5;
            return _random;
        }

        public void Tick(float dt)
        {
            int inLoop = Frame % TurnFrames;
            int turn = Frame / TurnFrames;
            for (int i = 0; i < heroes.Length; i++)
            {
                var hero = heroes[i];
                if (!hero.Actor.IsRegistered) continue;
                if (inLoop == i * 7 % TurnFrames) Act(i, turn);
            }
            if (Frame % 20 == 0)
                for (int i = 0; i < dummies.Length; i++)
                    if (dummies[i].IsRegistered && (Frame / 20 + i) % 3 == 0)
                        World.Apply(dummyHit, dummies[i].Handle, heroes[i % heroes.Length].Actor.Handle);
            World.Step(dt);
            Revive();
            MoveProjectiles(dt);
            Frame++;
            if (Frame % 60 == 0 && Checkpoints.Count < Checkpoints.Capacity) Checkpoints.Add(Checksum());
        }

        void Act(int index, int turn)
        {
            var hero = heroes[index];
            var actor = hero.Actor;
            hero.target = PickTarget(hero.team);
            int choice = (int)((turn + index * 3 + Next() % 2) % 10);
            AbilityDefinition ability = null;
            switch (choice)
            {
                case 0: case 1: case 2: case 3: ability = fireball; break;
                case 4: ability = World.Get(actor.Handle, _health) < 350 ? heal : fireball; break;
                case 5: ability = haste; break;
                case 6: ability = stun; break;
                case 7: World.Input(actor.Handle, 5, true); Casts++; return;   // raise the shield
                case 8: World.Input(actor.Handle, 5, false); return;           // and lower it
                default: ability = fireball; break;
            }
            if (actor.TryActivate(ability).activation.id != 0) Casts++;
        }

        AbilityActor PickTarget(int team)
        {
            int start = (int)(Next() % (uint)heroes.Length);
            for (int i = 0; i < heroes.Length; i++)
            {
                var other = heroes[(start + i) % heroes.Length];
                if (other.team != team && other.Actor.IsRegistered) return other.Actor;
            }
            return null;
        }

        void Revive()
        {
            foreach (var hero in heroes) Revive(hero.Actor);
            foreach (var dummy in dummies) Revive(dummy);
        }

        void Revive(AbilityActor actor)
        {
            if (!actor.IsRegistered || World.Get(actor.Handle, _health) > 0) return;
            KnockOuts++;
            World.SetBase(actor.Handle, "Health", World.Get(actor.Handle, _maxHealth));
        }

        /// <summary>Shows a projectile; the gameplay does not depend on it.</summary>
        public void Launch(Vector3 from, Vector3 to, float seconds)
        {
            if (!Application.isPlaying && !_ownsWorld) return;
            if (projectileTemplate == null) return;
            var body = _spare.Count > 0 ? _spare.Pop() : Instantiate(projectileTemplate, transform);
            if (_ownsWorld) body.gameObject.hideFlags = HideFlags.DontSave;
            body.position = from;
            body.gameObject.SetActive(true);
            _projectiles.Add(new Projectile { Body = body, From = from, To = to, Seconds = Mathf.Max(0.05f, seconds) });
        }

        void MoveProjectiles(float dt)
        {
            for (int i = _projectiles.Count - 1; i >= 0; i--)
            {
                var p = _projectiles[i];
                p.Elapsed += dt;
                if (p.Body != null) p.Body.position = Vector3.Lerp(p.From, p.To, p.Elapsed / p.Seconds);
                _projectiles[i] = p;
                if (p.Elapsed < p.Seconds) continue;
                if (p.Body != null)
                {
                    p.Body.gameObject.SetActive(false);
                    _spare.Push(p.Body);
                }
                _projectiles.RemoveAt(i);
            }
        }

        public ulong Checksum()
        {
            ulong hash = 1469598103934665603UL;
            static void Mix(ref ulong hash, float value)
            {
                uint bits = unchecked((uint)System.BitConverter.SingleToInt32Bits(value));
                for (int i = 0; i < 4; i++) hash = unchecked((hash ^ ((bits >> (8 * i)) & 0xff)) * 1099511628211UL);
            }
            foreach (var hero in heroes)
            {
                Mix(ref hash, World.Get(hero.Actor.Handle, _health));
                Mix(ref hash, World.Get(hero.Actor.Handle, _mana));
                Mix(ref hash, World.Get(hero.Actor.Handle, _shieldId));
                Mix(ref hash, World.Get(hero.Actor.Handle, "MoveSpeed"));
            }
            foreach (var dummy in dummies) Mix(ref hash, World.Get(dummy.Handle, _health));
            Mix(ref hash, KnockOuts);
            Mix(ref hash, Casts);
            return hash;
        }

        public void BeginCrowd(int count)
        {
            if (crowd != null) crowd.Begin(World, crowdSchema, crowdRegen, crowdBurning, count);
        }
    }
}
