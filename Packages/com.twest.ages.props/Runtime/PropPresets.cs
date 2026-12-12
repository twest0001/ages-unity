// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;

namespace Ages.Props
{
    /// <summary>What a prop is made of. Drives density, friction, bounce, break strength and how it catches the wind.</summary>
    public enum PropMaterialKind
    {
        Wood, Metal, Plastic, Glass, Stone, Concrete, Fabric, Foliage, Rubber, Cardboard, Ceramic
    }

    /// <summary>How big a prop is, when its mesh is not known. Each class has a nominal edge length.</summary>
    public enum PropSizeClass
    {
        Tiny, Small, Medium, Large, Huge
    }

    /// <summary>Weight bands shown to designers and used for gameplay rules (carry alone, needs two, never moves).</summary>
    public enum PropWeightClass
    {
        Featherweight, Light, Medium, Heavy, Immovable
    }

    /// <summary>Physical numbers of one material.</summary>
    [Serializable]
    public struct PropMaterialData
    {
        [Tooltip("Density of the solid material in kg per cubic meter.")] public float density;
        [Tooltip("How much of the bounding box is solid. A metal bin is mostly air, a log is not.")] public float fill;
        [Tooltip("Surface friction against the ground, 0 to 1.")] public float friction;
        [Tooltip("Bounciness, 0 to 1.")] public float bounce;
        [Tooltip("Impulse in newton seconds per kilogram of mass that breaks it.")] public float breakStrength;
        [Tooltip("How much of the wind it catches compared with a solid flat face, 0 to 1.")] public float windCatch;
    }

    /// <summary>The tables behind the tagger: material and size presets, the weight bands and the mass estimate.</summary>
    public static class PropPresets
    {
        /// <summary>Numbers for a material.</summary>
        public static PropMaterialData Material(PropMaterialKind kind)
        {
            switch (kind)
            {
                case PropMaterialKind.Wood: return new PropMaterialData { density = 600, fill = 0.55f, friction = 0.55f, bounce = 0.15f, breakStrength = 6, windCatch = 0.7f };
                case PropMaterialKind.Metal: return new PropMaterialData { density = 7800, fill = 0.04f, friction = 0.4f, bounce = 0.1f, breakStrength = 40, windCatch = 0.6f };
                case PropMaterialKind.Plastic: return new PropMaterialData { density = 950, fill = 0.08f, friction = 0.35f, bounce = 0.3f, breakStrength = 10, windCatch = 0.8f };
                case PropMaterialKind.Glass: return new PropMaterialData { density = 2500, fill = 0.05f, friction = 0.3f, bounce = 0.05f, breakStrength = 1.5f, windCatch = 0.5f };
                case PropMaterialKind.Stone: return new PropMaterialData { density = 2600, fill = 0.9f, friction = 0.7f, bounce = 0.05f, breakStrength = 60, windCatch = 0.3f };
                case PropMaterialKind.Concrete: return new PropMaterialData { density = 2300, fill = 0.9f, friction = 0.75f, bounce = 0.03f, breakStrength = 80, windCatch = 0.3f };
                case PropMaterialKind.Fabric: return new PropMaterialData { density = 300, fill = 0.03f, friction = 0.9f, bounce = 0f, breakStrength = 20, windCatch = 1f };
                case PropMaterialKind.Foliage: return new PropMaterialData { density = 400, fill = 0.1f, friction = 0.6f, bounce = 0.05f, breakStrength = 4, windCatch = 0.9f };
                case PropMaterialKind.Rubber: return new PropMaterialData { density = 1100, fill = 0.35f, friction = 0.95f, bounce = 0.6f, breakStrength = 30, windCatch = 0.5f };
                case PropMaterialKind.Cardboard: return new PropMaterialData { density = 700, fill = 0.03f, friction = 0.6f, bounce = 0.02f, breakStrength = 2, windCatch = 0.95f };
                case PropMaterialKind.Ceramic: return new PropMaterialData { density = 2400, fill = 0.25f, friction = 0.5f, bounce = 0.08f, breakStrength = 2, windCatch = 0.5f };
                default: return new PropMaterialData { density = 700, fill = 0.3f, friction = 0.5f, bounce = 0.1f, breakStrength = 8, windCatch = 0.7f };
            }
        }

        /// <summary>Nominal size of a class: the box edge in meters, per axis ratio of a typical prop.</summary>
        public static Vector3 NominalSize(PropSizeClass size)
        {
            float e;
            switch (size)
            {
                case PropSizeClass.Tiny: e = 0.12f; break;
                case PropSizeClass.Small: e = 0.35f; break;
                case PropSizeClass.Medium: e = 0.8f; break;
                case PropSizeClass.Large: e = 1.8f; break;
                default: e = 6f; break;
            }
            return new Vector3(e, e, e);
        }

        /// <summary>The size class of a bounding box: from its longest edge.</summary>
        public static PropSizeClass ClassOf(Vector3 size)
        {
            float m = Mathf.Max(size.x, Mathf.Max(size.y, size.z));
            if (m < 0.2f) return PropSizeClass.Tiny;
            if (m < 0.6f) return PropSizeClass.Small;
            if (m < 1.4f) return PropSizeClass.Medium;
            if (m < 4f) return PropSizeClass.Large;
            return PropSizeClass.Huge;
        }

        /// <summary>Mass in kilograms of a box of this size made of this material.</summary>
        public static float EstimateMass(PropMaterialKind kind, Vector3 size)
        {
            var m = Material(kind);
            float volume = Mathf.Abs(size.x * size.y * size.z);
            return Mathf.Max(0.05f, volume * m.fill * m.density);
        }

        /// <summary>Weight band of a mass.</summary>
        public static PropWeightClass WeightOf(float kg)
        {
            if (kg < 1f) return PropWeightClass.Featherweight;
            if (kg < 12f) return PropWeightClass.Light;
            if (kg < 60f) return PropWeightClass.Medium;
            if (kg < 400f) return PropWeightClass.Heavy;
            return PropWeightClass.Immovable;
        }

        /// <summary>Frontal area guess in square meters: the largest face of the box, times how much the material catches.</summary>
        public static float EstimateWindArea(PropMaterialKind kind, Vector3 size)
        {
            float a = Mathf.Max(size.x * size.y, Mathf.Max(size.y * size.z, size.x * size.z));
            return Mathf.Max(0.001f, a * Material(kind).windCatch);
        }
    }
}
