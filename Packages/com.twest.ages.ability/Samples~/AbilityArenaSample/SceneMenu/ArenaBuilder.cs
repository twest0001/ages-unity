// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Authors the sample's assets and scene. Re-running keeps the asset GUIDs.
// -batchmode -quit -executeMethod Ages.Samples.AbilityArena.EditorTools.ArenaBuilder.Build
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Ages.Ability;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace Ages.Samples.AbilityArena.EditorTools
{
    public static class ArenaBuilder
    {
        // In this repository the sample lives in Assets/AgesSamples (its tests open the scene there); in a
        // project that imported the package sample, the assets go below the AGES generated-files folder.
        const string RepoRoot = "Assets/AgesSamples/AbilityArena";
        static string Root => AssetDatabase.IsValidFolder(RepoRoot) ? RepoRoot : AgesPaths.Shared("AbilityArena");
        static string Content => Root + "/Content";

        static T Save<T>(string name, T fresh) where T : Object
        {
            string extension = typeof(T) == typeof(Material) ? ".mat" : ".asset";
            string path = $"{Content}/{name}{extension}";
            fresh.name = name;
            var existing = AssetDatabase.LoadAssetAtPath<T>(path);
            if (existing == null)
            {
                AssetDatabase.CreateAsset(fresh, path);
                return fresh;
            }
            EditorUtility.CopySerialized(fresh, existing);
            EditorUtility.SetDirty(existing);
            Object.DestroyImmediate(fresh);
            return existing;
        }

        static T Make<T>(string name, Action<T> fill) where T : ScriptableObject
        {
            var asset = ScriptableObject.CreateInstance<T>();
            fill(asset);
            return Save(name, asset);
        }

        static TagContainer Tags(params string[] names) => new TagContainer(names);

        static ModifierDef Mod(string attribute, float value, ModOp op = ModOp.AddBase) =>
            new ModifierDef { attribute = attribute, op = op, magnitude = new Magnitude(value) };

        static CueDef Cue(string tag, string magnitudeAttribute = "") =>
            new CueDef { tags = Tags(tag), magnitudeAttribute = magnitudeAttribute };

        static EffectDefinition Instant(string name, params ModifierDef[] modifiers) =>
            Make<EffectDefinition>(name, e => e.modifiers = modifiers.ToList());

        static EffectDefinition Timed(string name, float seconds, Action<EffectDefinition> more = null) =>
            Make<EffectDefinition>(name, e =>
            {
                e.duration = DurationPolicy.HasDuration;
                e.durationSeconds = new Magnitude(seconds);
                more?.Invoke(e);
            });

        static AbilityDefinition Action(string name, EffectDefinition cost, EffectDefinition cooldown, Action<AbilityDefinition> more) =>
            Make<AbilityDefinition>(name, a =>
            {
                a.cost = cost;
                a.cooldown = cooldown;
                a.autoCommit = true;
                a.autoEnd = true;
                a.abilityTags = Tags("Ability.Action." + name);
                more(a);
            });

        static ActivateEffectDef OnSelf(EffectDefinition effect) => new ActivateEffectDef { effect = effect, target = AbilityTarget.Self };

        static AttributeSchema.Attribute Attribute(string name, float value, string cap = null, bool meta = false)
        {
            var a = new AttributeSchema.Attribute { name = name, defaultValue = new Scalable(value), meta = meta };
            if (cap != null)
            {
                a.min = AttributeBound.Const(0);
                a.max = AttributeBound.Of(cap);
            }
            return a;
        }

        [MenuItem("Tools/AGES/Ability/Create Sample Scene")]
        public static void Build()
        {
            AgesPaths.Ensure(Content);
            AssetDatabase.Refresh();
            // The new scene comes first: opening one later would unload the assets made here.
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            // ---- tags ------------------------------------------------------------
            var tags = Make<TagRegistry>("ArenaTags", r =>
            {
                foreach (var tag in new[]
                {
                    "Ability.Action.Fireball", "Ability.Action.Heal", "Ability.Action.Haste", "Ability.Action.Stun",
                    "Ability.Shield", "Ability.Regen", "Ability.Panic", "Cooldown.Fireball", "Cooldown.Heal",
                    "Cooldown.Haste", "Cooldown.Stun", "Status.Stun", "Status.Burning", "Status.Shielded",
                    "Status.Panic", "Cue.Fireball.Impact", "Cue.Burning", "Cue.Heal", "Cue.Haste", "Cue.Stun", "Cue.Shield",
                })
                    r.tags.Add(new TagRegistry.Tag { name = tag });
            });

            // ---- attributes ------------------------------------------------------
            var curves = Make<CurveTable>("ArenaCurves", t => t.rows.Add(new CurveTable.Row
            {
                name = "Heal",
                curve = new AnimationCurve(new Keyframe(1, 20, 10, 10), new Keyframe(5, 60, 10, 10)),
            }));
            var shieldRule = Make<CalcFormula>("ShieldSoaksDamage", f =>
            {
                f.purpose = CalcPurpose.MetaRule;
                f.formula = "# the shield takes damage first; the rest comes off health\n" +
                            "Mod(Shield, Add) = -min(Target.Shield, Meta)\n" +
                            "Mod(Health, Add) = -(Meta - min(Target.Shield, Meta))";
            });
            var damageRules = new List<AttributeSchema.MetaRule>
            {
                new AttributeSchema.MetaRule { metaAttribute = "Damage", formula = shieldRule },
            };
            var hero = Make<AttributeSchema>("HeroAttributes", s =>
            {
                s.attributes = new List<AttributeSchema.Attribute>
                {
                    Attribute("MaxHealth", 500), Attribute("Health", 500, "MaxHealth"), Attribute("MaxMana", 200),
                    Attribute("Mana", 200, "MaxMana"), Attribute("MoveSpeed", 600), Attribute("Shield", 0),
                    Attribute("Damage", 0, meta: true),
                };
                s.metaRules = damageRules;
            });
            var dummy = Make<AttributeSchema>("DummyAttributes", s =>
            {
                s.attributes = new List<AttributeSchema.Attribute>
                {
                    Attribute("MaxHealth", 200), Attribute("Health", 200, "MaxHealth"), Attribute("Shield", 0),
                    Attribute("Damage", 0, meta: true),
                };
                s.metaRules = damageRules;
            });

            // ---- effects ---------------------------------------------------------
            var fireballCost = Instant("FireballCost", Mod("Mana", -20));
            var fireballCooldown = Timed("FireballCooldown", 2, e => e.grantedTags = Tags("Cooldown.Fireball"));
            var fireballHit = Make<EffectDefinition>("FireballHit", e =>
            {
                e.modifiers = new List<ModifierDef> { Mod("Damage", 30) };
                e.cues = new List<CueDef> { Cue("Cue.Fireball.Impact", "Damage") };
            });
            var burning = Timed("Burning", 3, e =>
            {
                e.period = new Scalable(1);
                e.modifiers = new List<ModifierDef> { Mod("Damage", 3) };
                e.stacking = StackingType.BySource;
                e.stackLimit = 3;
                e.grantedTags = Tags("Status.Burning");
                e.cues = new List<CueDef> { Cue("Cue.Burning") };
            });
            var healCost = Instant("HealCost", Mod("Mana", -10));
            var healCooldown = Timed("HealCooldown", 3, e => e.grantedTags = Tags("Cooldown.Heal"));
            var healEffect = Make<EffectDefinition>("HealEffect", e =>
            {
                var amount = Mod("Health", 1);
                amount.magnitude.value = new Scalable(1) { table = curves, row = "Heal" };
                e.modifiers = new List<ModifierDef> { amount };
                e.cues = new List<CueDef> { Cue("Cue.Heal") };
            });
            var hasteCost = Instant("HasteCost", Mod("Mana", -10));
            var hasteCooldown = Timed("HasteCooldown", 6, e => e.grantedTags = Tags("Cooldown.Haste"));
            var hasteEffect = Timed("HasteEffect", 5, e =>
            {
                e.modifiers = new List<ModifierDef> { Mod("MoveSpeed", 1.5f, ModOp.MultiplyAdditive) };
                e.stacking = StackingType.ByTarget;
                e.stackLimit = 1;
                e.cues = new List<CueDef> { Cue("Cue.Haste") };
            });
            var stunCost = Instant("StunCost", Mod("Mana", -15));
            var stunCooldown = Timed("StunCooldown", 7, e => e.grantedTags = Tags("Cooldown.Stun"));
            var stunEffect = Timed("StunEffect", 1.5f, e =>
            {
                e.grantedTags = Tags("Status.Stun");
                e.blockedAbilityTags = Tags("Ability.Action");
                e.cancelAbilitiesWithTags = Tags("Ability.Action");
                e.cues = new List<CueDef> { Cue("Cue.Stun") };
            });
            var shieldHeld = Make<EffectDefinition>("ShieldHeld", e =>
            {
                e.duration = DurationPolicy.Infinite;
                e.grantedTags = Tags("Status.Shielded");
                e.cues = new List<CueDef> { Cue("Cue.Shield") };
            });
            var shieldCharge = Instant("ShieldCharge", Mod("Shield", 40));
            var shieldDrop = Instant("ShieldDrop", Mod("Shield", 0, ModOp.Override));
            var regenEffect = Make<EffectDefinition>("RegenEffect", e =>
            {
                e.duration = DurationPolicy.Infinite;
                e.period = new Scalable(1);
                e.modifiers = new List<ModifierDef> { Mod("Health", 2), Mod("Mana", 5) };
                e.ongoingTags = new TagReqs { ignore = Tags("Status.Burning") };
            });
            var crowdRegen = Make<EffectDefinition>("CrowdRegen", e =>
            {
                e.duration = DurationPolicy.Infinite;
                e.period = new Scalable(1);
                e.modifiers = new List<ModifierDef> { Mod("Health", 2) };
                e.ongoingTags = new TagReqs { ignore = Tags("Status.Burning") };
            });
            var crowdBurning = Timed("CrowdBurning", 30, e =>
            {
                e.period = new Scalable(0.5f);
                e.modifiers = new List<ModifierDef> { Mod("Damage", 2) };
                e.grantedTags = Tags("Status.Burning");
            });
            var dummyHit = Instant("DummyHit", Mod("Damage", 8));

            // ---- abilities -------------------------------------------------------
            var fireball = Action("Fireball", fireballCost, fireballCooldown, a =>
            {
                a.autoEnd = false; // the script ends it when the projectile lands
                a.behaviour = new FireballBehaviour { hit = fireballHit, burning = burning };
            });
            var heal = Action("Heal", healCost, healCooldown, a => a.onActivate = new List<ActivateEffectDef> { OnSelf(healEffect) });
            var haste = Action("Haste", hasteCost, hasteCooldown, a => a.onActivate = new List<ActivateEffectDef> { OnSelf(hasteEffect) });
            var stun = Action("Stun", stunCost, stunCooldown, a =>
            {
                a.autoEndDelay = 0.1f;
                a.behaviour = new TargetEffectBehaviour { effect = stunEffect };
            });
            var shield = Make<AbilityDefinition>("Shield", a =>
            {
                a.abilityTags = Tags("Ability.Shield");
                a.blockedTags = Tags("Status.Stun");
                a.behaviour = new ShieldBehaviour { charge = shieldCharge, held = shieldHeld, drop = shieldDrop };
            });
            var regen = Make<AbilityDefinition>("Regen", a =>
            {
                a.activateOnGranted = true;
                a.abilityTags = Tags("Ability.Regen");
                a.onActivate = new List<ActivateEffectDef> { OnSelf(regenEffect) };
            });
            var panic = Make<AbilityDefinition>("Panic", a =>
            {
                a.abilityTags = Tags("Ability.Panic");
                a.ownedTags = Tags("Status.Panic");
                a.triggers = new List<TriggerDef> { new TriggerDef { tag = "Status.Burning", source = TriggerSource.OwnedTagPresent } };
            });

            // ---- cues ------------------------------------------------------------
            var particles = ParticleMaterial();
            var cues = Make<CueLibrary>("ArenaCues", l => l.handlers = new List<CueLibrary.Entry>
            {
                new CueLibrary.Entry { tag = "Cue.Fireball.Impact", handler = Burst("ImpactCue", particles, new Color(1, 0.5f, 0.1f), 40, 4) },
                new CueLibrary.Entry { tag = "Cue.Stun", handler = Burst("StunCue", particles, new Color(1, 1, 0.3f), 16, 1.5f) },
                new CueLibrary.Entry { tag = "Cue.Burning", handler = Flash("BurningCue", new Color(1.6f, 0.5f, 0.05f), 0.3f) },
                new CueLibrary.Entry { tag = "Cue.Heal", handler = Flash("HealCue", new Color(0.3f, 2, 0.4f), 0.5f) },
                new CueLibrary.Entry { tag = "Cue.Haste", handler = Flash("HasteCue", new Color(1.5f, 1.4f, 0.2f), 0.5f) },
                new CueLibrary.Entry { tag = "Cue.Shield", handler = Flash("ShieldCue", new Color(0.4f, 0.8f, 2.2f), 0.3f) },
            });

            var abilities = new[] { fireball, heal, haste, stun, shield, regen, panic };
            var database = Make<AbilityDatabase>("ArenaDatabase", d =>
            {
                d.tags = tags;
                d.cues = cues;
                d.assets = abilities.Cast<AbilityAsset>()
                    .Concat(new AbilityAsset[] { hero, dummy, curves, dummyHit, crowdRegen, crowdBurning }).ToList();
            });
            AssetDatabase.SaveAssets();

            BuildScene(database, hero, dummy, new[] { fireball, heal, haste, stun, shield, regen }, panic,
                       dummyHit, crowdRegen, crowdBurning);
            AssetDatabase.SaveAssets();
            Debug.Log("AGES-PASS arena sample built");
        }

        static Material Lit(string name, Color color)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit")) { color = color, enableInstancing = true };
            m.SetColor("_BaseColor", color);
            return Save(name, m);
        }

        static Material ParticleMaterial()
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Particles/Unlit"));
            m.SetColor("_BaseColor", Color.white);
            return Save("Particle", m);
        }

        static CueHandler Prefab(GameObject go)
        {
            var saved = PrefabUtility.SaveAsPrefabAsset(go, $"{Content}/{go.name}.prefab");
            Object.DestroyImmediate(go);
            return saved.GetComponent<CueHandler>();
        }

        static CueHandler Burst(string name, Material material, Color color, int count, float speed)
        {
            var go = new GameObject(name);
            var system = go.AddComponent<ParticleSystem>();
            system.useAutoRandomSeed = false;
            var main = system.main;
            main.duration = 0.5f;
            main.loop = false;
            main.playOnAwake = false;
            main.startLifetime = 0.6f;
            main.startSpeed = speed;
            main.startSize = 0.18f;
            main.startColor = color;
            main.simulationSpace = ParticleSystemSimulationSpace.World;
            var emission = system.emission;
            emission.rateOverTime = 0;
            emission.SetBursts(new[] { new ParticleSystem.Burst(0, (short)count) });
            var shape = system.shape;
            shape.shapeType = ParticleSystemShapeType.Sphere;
            shape.radius = 0.2f;
            var renderer = go.GetComponent<ParticleSystemRenderer>();
            renderer.sharedMaterial = material;
            renderer.renderMode = ParticleSystemRenderMode.Billboard;
            go.AddComponent<ParticleCue>().lifetime = 1.2f;
            return Prefab(go);
        }

        static CueHandler Flash(string name, Color color, float seconds)
        {
            var go = new GameObject(name);
            var flash = go.AddComponent<MaterialFlashCue>();
            flash.color = color;
            flash.flashSeconds = seconds;
            flash.lifetime = seconds + 0.1f;
            return Prefab(go);
        }

        static GameObject Primitive(PrimitiveType type, string name, Vector3 position, Material material, Transform parent = null)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.position = position;
            go.GetComponent<MeshRenderer>().sharedMaterial = material;
            return go;
        }

        static void BuildScene(AbilityDatabase database, AttributeSchema heroSchema, AttributeSchema dummySchema,
                               AbilityDefinition[] heroAbilities, AbilityDefinition panic, EffectDefinition dummyHit,
                               EffectDefinition crowdRegen, EffectDefinition crowdBurning)
        {
            var scene = EditorSceneManager.GetActiveScene();

            var camera = new GameObject("Main Camera", typeof(Camera), typeof(AudioListener)) { tag = "MainCamera" };
            camera.transform.SetPositionAndRotation(new Vector3(0, 7.5f, -10.5f), Quaternion.Euler(34, 0, 0));
            var view = camera.GetComponent<Camera>();
            view.fieldOfView = 50;
            view.clearFlags = CameraClearFlags.SolidColor;
            view.backgroundColor = new Color(0.08f, 0.09f, 0.12f);
            var sun = new GameObject("Sun", typeof(Light)).GetComponent<Light>();
            sun.type = LightType.Directional;
            sun.intensity = 1.2f;
            sun.shadows = LightShadows.Soft;
            sun.transform.rotation = Quaternion.Euler(48, -32, 0);
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = new Color(0.35f, 0.37f, 0.42f);

            var ground = Primitive(PrimitiveType.Plane, "Ground", Vector3.zero, Lit("Ground", new Color(0.22f, 0.24f, 0.28f)));
            ground.transform.localScale = new Vector3(2, 1, 1.4f);

            var host = new GameObject("Ability World").AddComponent<AbilityWorldHost>();
            host.database = database;

            var teams = new[] { Lit("TeamRed", new Color(0.75f, 0.22f, 0.2f)), Lit("TeamBlue", new Color(0.2f, 0.4f, 0.8f)) };
            var places = new[] { new Vector3(-4.5f, 1, -1.5f), new Vector3(-4.5f, 1, 2), new Vector3(4.5f, 1, -1.5f), new Vector3(4.5f, 1, 2) };
            var names = new[] { "Ember", "Ash", "Frost", "Brine" };
            var heroes = new ArenaHero[places.Length];
            for (int i = 0; i < places.Length; i++)
            {
                var go = Primitive(PrimitiveType.Capsule, names[i], places[i], teams[i / 2]);
                var actor = go.AddComponent<AbilityActor>();
                actor.schema = heroSchema;
                actor.abilities = heroAbilities.Select((a, n) => new AbilityActor.StartAbility
                {
                    ability = a, level = 1 + i % 2 * 2, inputId = n < 5 ? n + 1 : -1,
                }).ToList();
                heroes[i] = go.AddComponent<ArenaHero>();
                heroes[i].team = i / 2;
            }

            var straw = Lit("Straw", new Color(0.75f, 0.65f, 0.35f));
            var dummies = new AbilityActor[3];
            for (int i = 0; i < dummies.Length; i++)
            {
                var go = Primitive(PrimitiveType.Cylinder, "Dummy " + (i + 1), new Vector3(-2 + 2 * i, 0.9f, 3.8f), straw);
                go.transform.localScale = new Vector3(0.8f, 0.9f, 0.8f);
                var actor = dummies[i] = go.AddComponent<AbilityActor>();
                actor.schema = dummySchema;
                actor.abilities = new List<AbilityActor.StartAbility> { new AbilityActor.StartAbility { ability = panic } };
            }

            var projectile = Primitive(PrimitiveType.Sphere, "Projectile", Vector3.zero, Lit("Fire", new Color(1, 0.45f, 0.05f)));
            projectile.transform.localScale = Vector3.one * 0.35f;
            var fireMaterial = projectile.GetComponent<MeshRenderer>().sharedMaterial;
            fireMaterial.EnableKeyword("_EMISSION");
            fireMaterial.SetColor("_EmissionColor", new Color(3, 1.2f, 0.2f));
            projectile.SetActive(false);

            var crowd = new GameObject("Crowd").AddComponent<ArenaCrowd>();
            crowd.transform.position = new Vector3(-27, 0.1f, 8);
            crowd.barMesh = Resources.GetBuiltinResource<Mesh>("Cube.fbx");
            crowd.barMaterial = Lit("CrowdBar", new Color(0.35f, 0.85f, 0.35f));

            var fight = new GameObject("Arena Fight").AddComponent<ArenaFight>();
            fight.host = host;
            fight.heroes = heroes;
            fight.dummies = dummies;
            fight.fireball = heroAbilities[0];
            fight.heal = heroAbilities[1];
            fight.haste = heroAbilities[2];
            fight.stun = heroAbilities[3];
            fight.shield = heroAbilities[4];
            fight.regen = heroAbilities[5];
            fight.dummyHit = dummyHit;
            fight.crowdSchema = dummySchema;
            fight.crowdRegen = crowdRegen;
            fight.crowdBurning = crowdBurning;
            fight.crowd = crowd;
            fight.projectileTemplate = projectile.transform;
            fight.gameObject.AddComponent<ArenaOverlay>().fight = fight;

            EditorSceneManager.SaveScene(scene, Root + "/AbilityArena.unity");
        }
    }
}
