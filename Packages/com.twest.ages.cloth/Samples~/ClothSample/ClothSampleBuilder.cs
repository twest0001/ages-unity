// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Cloth.Samples
{
    public enum ClothSampleKind { CapeRun, Skirt, FlagInWind, CurtainAndSpheres, CrowdOfCapes, HotSwap }

    /// <summary>One built sample: its objects, cloths, animation and where the cloth should stay.</summary>
    public sealed class ClothSample : IDisposable
    {
        public ClothSampleKind Kind;
        public GameObject Root;
        public readonly List<AgesCloth> Cloths = new List<AgesCloth>();
        public readonly List<Object> Owned = new List<Object>();
        /// <summary>Poses the characters for a time in seconds. Deterministic.</summary>
        public Action<float> Animate = _ => { };
        /// <summary>Every cloth's bounds stay inside this box.</summary>
        public Bounds Expected;

        public void Dispose()
        {
            if (Root) Destroy(Root);
            foreach (var o in Owned)
                if (o)
                    Destroy(o);
            Cloths.Clear();
            Owned.Clear();
        }

        static void Destroy(Object o)
        {
            if (Application.isPlaying) Object.Destroy(o);
            else Object.DestroyImmediate(o);
        }
    }

    /// <summary>Builds the six sample scenes from code.</summary>
    public static class ClothSampleBuilder
    {
        public static ClothSample Build(ClothSampleKind kind)
        {
            var sample = new ClothSample { Kind = kind, Root = new GameObject("Cloth sample: " + kind) };
            switch (kind)
            {
                case ClothSampleKind.CapeRun:
                case ClothSampleKind.HotSwap:
                    CapeRun(sample);
                    break;
                case ClothSampleKind.Skirt:
                    Skirt(sample);
                    break;
                case ClothSampleKind.FlagInWind:
                    Flag(sample);
                    break;
                case ClothSampleKind.CurtainAndSpheres:
                    Curtain(sample);
                    break;
                default:
                    Crowd(sample);
                    break;
            }
            return sample;
        }

        static SkinnedMeshRenderer CapeMesh(SampleCharacter c)
        {
            // Behind the shoulders, normals facing away from the back.
            var smr = SampleMeshes.Grid(c.Root, "cape", c.Spine, 17, 25,
                (u, v) => new Vector3(Mathf.Lerp(-0.3f, 0.3f, u) * (1 + 0.25f * v), 1.5f - 1.15f * v, -0.19f - 0.04f * v),
                new Color(0.75f, 0.12f, 0.12f));
            smr.rootBone = c.Hips; // so the cloth also finds the leg shapes
            return smr;
        }

        static AgesClothAsset Cook(ClothSample sample, SkinnedMeshRenderer smr, ClothPreset preset, ClothBuildOptions options,
            Action<AgesClothAsset> paint = null)
        {
            var asset = ScriptableObject.CreateInstance<AgesClothAsset>();
            asset.name = sample.Kind + " " + smr.name;
            ClothBuilder.Build(asset, smr, options);
            paint?.Invoke(asset);
            var settings = ClothPresets.Create(preset);
            asset.defaultSettings = settings;
            sample.Owned.Add(asset);
            sample.Owned.Add(settings);
            if (!asset.Cook()) Debug.LogError($"[ages] cloth sample: cooking {asset.name} failed: {asset.CookError}");
            return asset;
        }

        static AgesCloth Attach(ClothSample sample, SkinnedMeshRenderer smr, AgesClothAsset asset)
        {
            var cloth = smr.gameObject.AddComponent<AgesCloth>();
            cloth.asset = asset;
            sample.Cloths.Add(cloth);
            return cloth;
        }

        static ClothBuildOptions Pinned(float maxDistance)
        {
            var options = ClothBuildOptions.Default;
            options.pin = ClothPinMode.TopBand;
            options.pinBand = 0.05f;
            options.maxDistance = maxDistance;
            return options;
        }

        static void CapeRun(ClothSample sample)
        {
            var c = SampleCharacter.Create(sample.Root.transform, "runner", new Vector3(3, 0, 0));
            var smr = CapeMesh(c);
            Attach(sample, smr, Cook(sample, smr, ClothPreset.Cape, Pinned(1.2f)));
            sample.Animate = t => c.Run(t, Vector3.zero, 3, 2.5f);
            sample.Animate(0);
            sample.Expected = new Bounds(new Vector3(0, 1.2f, 0), new Vector3(10, 5, 10));
        }

        static void Skirt(ClothSample sample)
        {
            var c = SampleCharacter.Create(sample.Root.transform, "walker", Vector3.zero);
            var smr = SampleMeshes.Grid(c.Root, "skirt", c.Hips, 33, 14, (u, v) =>
            {
                // Counter-clockwise seen from above, so the normals (and the backstop) face outwards.
                float angle = u * Mathf.PI * 2, radius = Mathf.Lerp(0.22f, 0.42f, v);
                return new Vector3(Mathf.Cos(angle) * radius, 1.05f - 0.65f * v, Mathf.Sin(angle) * radius);
            }, new Color(0.15f, 0.35f, 0.7f));
            var asset = Cook(sample, smr, ClothPreset.Skirt, Pinned(0.5f), a =>
            {
                // A backstop behind the surface keeps the cloth from folding into the legs.
                foreach (var lod in a.lods)
                {
                    var distance = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_DISTANCE, 0.03f);
                    var radius = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_BACKSTOP_RADIUS, 0.2f);
                    for (int i = 0; i < distance.values.Length; i++)
                    {
                        distance.values[i] = 0.03f;
                        radius.values[i] = 0.2f;
                    }
                }
            });
            Attach(sample, smr, asset);
            sample.Animate = t =>
            {
                c.Root.position = new Vector3(0, Mathf.Abs(Mathf.Sin(t * 4)) * 0.03f, 0);
                c.Walk(t * 4, 28);
            };
            sample.Expected = new Bounds(new Vector3(0, 0.8f, 0), new Vector3(2.5f, 2, 2.5f));
        }

        static void Flag(ClothSample sample)
        {
            var pole = SampleCharacter.Create(sample.Root.transform, "pole", Vector3.zero, false);
            var smr = SampleMeshes.Grid(pole.Root, "flag", pole.Hips, 25, 17,
                (u, v) => new Vector3(0, 3 - 0.9f * v, 0.2f + 1.4f * u), new Color(0.9f, 0.75f, 0.1f));
            var options = ClothBuildOptions.Default;
            options.pin = ClothPinMode.None;
            var asset = Cook(sample, smr, ClothPreset.Flag, options, a =>
            {
                foreach (var lod in a.lods)
                {
                    var max = lod.GetOrAddMap(AgesClothConfigH.AGES_CLOTH_MAP_MAX_DISTANCE, 0).values;
                    for (int i = 0; i < max.Length; i++) max[i] = lod.positions[i].z < 0.21f ? 0 : 3;
                }
            });
            Attach(sample, smr, asset);
            var wind = new GameObject("wind").AddComponent<AgesClothWind>();
            wind.transform.SetParent(sample.Root.transform, false);
            wind.speed = 7;
            wind.gustStrength = 0.6f;
            sample.Expected = new Bounds(new Vector3(0, 2, 0.9f), new Vector3(4, 4, 5));
        }

        static void Curtain(ClothSample sample)
        {
            var rail = SampleCharacter.Create(sample.Root.transform, "rail", Vector3.zero, false);
            // The curtain hangs below its rail.
            rail.Root.position = new Vector3(0, 2.5f, 0);
            var smr = SampleMeshes.Grid(rail.Root, "curtain", rail.Hips, 25, 29,
                (u, v) => new Vector3(Mathf.Lerp(-1, 1, u), -0.1f - 2.2f * v, 0.5f), new Color(0.2f, 0.55f, 0.3f));
            var cloth = Attach(sample, smr, Cook(sample, smr, ClothPreset.Curtain, Pinned(2)));
            cloth.worldCollision = ~0;

            var bodies = new List<Rigidbody>();
            for (int i = 0; i < 4; i++)
            {
                var go = GameObject.CreatePrimitive(i == 3 ? PrimitiveType.Cube : PrimitiveType.Sphere);
                go.transform.SetParent(sample.Root.transform, false);
                go.transform.localScale = Vector3.one * 0.4f;
                go.transform.position = new Vector3(-0.8f + 0.5f * i, 3.2f + 0.7f * i, 0.55f);
                bodies.Add(go.AddComponent<Rigidbody>());
            }
            var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
            floor.transform.SetParent(sample.Root.transform, false);
            floor.transform.localScale = new Vector3(10, 0.2f, 10);
            floor.transform.position = new Vector3(0, -0.4f, 0);

            // Drop them again every four seconds.
            float next = 4;
            sample.Animate = t =>
            {
                if (t < next) return;
                next += 4;
                for (int i = 0; i < bodies.Count; i++)
                {
                    bodies[i].position = new Vector3(-0.8f + 0.5f * i, 3.2f + 0.7f * i, 0.55f);
                    bodies[i].linearVelocity = Vector3.zero;
                }
            };
            sample.Expected = new Bounds(new Vector3(0, 1.3f, 0.5f), new Vector3(5, 4, 4));
        }

        static void Crowd(ClothSample sample)
        {
            AgesClothAsset asset = null;
            var characters = new List<SampleCharacter>();
            for (int i = 0; i < 32; i++)
            {
                var c = SampleCharacter.Create(sample.Root.transform, "cape " + i, new Vector3(i % 8 * 1.5f - 5.25f, 0, i / 8 * 1.8f));
                var smr = CapeMesh(c);
                if (!asset) asset = Cook(sample, smr, ClothPreset.Cape, Pinned(1.2f));
                Attach(sample, smr, asset);
                characters.Add(c);
            }
            sample.Animate = t =>
            {
                for (int i = 0; i < characters.Count; i++)
                {
                    var p = characters[i].Root.position;
                    p.z = i / 8 * 1.8f + Mathf.Sin(t * 2 + i) * 0.4f;
                    characters[i].Root.position = p;
                    characters[i].Walk(t * 6 + i, 30);
                }
            };
            sample.Expected = new Bounds(new Vector3(0, 1.2f, 2.7f), new Vector3(15, 4, 10));
        }
    }
}
