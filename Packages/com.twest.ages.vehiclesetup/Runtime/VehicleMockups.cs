// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.VehicleSetup
{
    /// <summary>
    /// Trucks built from boxes and cylinders, for trying the setup before a real model is imported and for tests:
    /// a pickup, a box truck and a bucket truck with a boom and a basket. They carry no physics until the setup runs.
    /// </summary>
    public static class VehicleMockups
    {
        static Material Paint(Color c, float smooth = 0.4f) => OutfitMaterial(c, smooth);

        static Material OutfitMaterial(Color colour, float smoothness)
        {
            var shader = Shader.Find("Universal Render Pipeline/Lit") ?? Shader.Find("Standard");
            var m = new Material(shader) { name = "Mockup #" + ColorUtility.ToHtmlStringRGB(colour) };
            if (m.HasProperty("_BaseColor")) m.SetColor("_BaseColor", colour);
            if (m.HasProperty("_Color")) m.SetColor("_Color", colour);
            if (m.HasProperty("_Smoothness")) m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        static GameObject Box(Transform parent, string name, Vector3 pos, Vector3 size, Material m)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.localPosition = pos;
            go.transform.localScale = size;
            go.GetComponent<Renderer>().sharedMaterial = m;
            return go;
        }

        static void Wheel(Transform parent, string name, Vector3 centre, float radius, float width, Material tyre)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
            go.name = name;
            Object.DestroyImmediate(go.GetComponent<Collider>());
            go.transform.SetParent(parent, false);
            go.transform.localPosition = centre;
            go.transform.localRotation = Quaternion.Euler(0f, 0f, 90f);
            go.transform.localScale = new Vector3(radius * 2f, width * 0.5f, radius * 2f);
            go.GetComponent<Renderer>().sharedMaterial = tyre;
        }

        static void FourWheels(Transform root, float track, float front, float rear, float radius, float width, Material tyre, bool named, bool dualRear = false)
        {
            int n = 0;
            string Name(string label) => named ? label : "Part_" + (n++).ToString("00");
            foreach (var (z, axle) in new[] { (front, "F"), (rear, "R") })
                foreach (float side in new[] { -1f, 1f })
                {
                    string s = side < 0 ? "L" : "R";
                    Wheel(root, Name($"Wheel_{axle}{s}"), new Vector3(side * track * 0.5f, radius, z), radius, width, tyre);
                    if (dualRear && axle == "R")
                        Wheel(root, Name($"Wheel_{axle}{s}_Inner"), new Vector3(side * (track * 0.5f - width * 1.05f), radius, z), radius, width, tyre);
                }
        }

        /// <summary>A pickup: cab, bed, four wheels and a spare on the bed.</summary>
        public static GameObject Pickup(string name = "Pickup Model", bool namedWheels = true, Color? colour = null)
        {
            var root = new GameObject(name);
            var paint = Paint(colour ?? new Color(0.75f, 0.12f, 0.1f));
            var dark = Paint(new Color(0.08f, 0.09f, 0.1f), 0.8f);
            var tyre = Paint(new Color(0.05f, 0.05f, 0.055f), 0.15f);
            Box(root.transform, "Chassis", new Vector3(0f, 0.62f, 0f), new Vector3(2.0f, 0.5f, 5.4f), paint);
            Box(root.transform, "Cab", new Vector3(0f, 1.3f, 0.9f), new Vector3(1.9f, 0.9f, 1.9f), paint);
            Box(root.transform, "Windscreen", new Vector3(0f, 1.38f, 1.88f), new Vector3(1.7f, 0.55f, 0.05f), dark);
            Box(root.transform, "Bed Floor", new Vector3(0f, 0.92f, -1.5f), new Vector3(1.9f, 0.1f, 2.1f), dark);
            FourWheels(root.transform, 1.8f, 1.75f, -1.7f, 0.38f, 0.28f, tyre, namedWheels);
            Wheel(root.transform, "Spare Wheel", new Vector3(0f, 1.25f, -2.4f), 0.38f, 0.28f, tyre);
            root.GetComponentInChildren<Transform>();
            return root;
        }

        /// <summary>A box truck: cab, a tall box and dual rear wheels.</summary>
        public static GameObject BoxTruck(string name = "Box Truck Model", bool namedWheels = true, Color? colour = null)
        {
            var root = new GameObject(name);
            var paint = Paint(colour ?? new Color(0.9f, 0.9f, 0.92f));
            var cab = Paint(new Color(0.15f, 0.3f, 0.6f));
            var dark = Paint(new Color(0.08f, 0.09f, 0.1f), 0.8f);
            var tyre = Paint(new Color(0.05f, 0.05f, 0.055f), 0.15f);
            Box(root.transform, "Chassis", new Vector3(0f, 0.8f, 0f), new Vector3(2.3f, 0.4f, 7.2f), dark);
            Box(root.transform, "Cab", new Vector3(0f, 1.65f, 2.7f), new Vector3(2.3f, 1.7f, 1.8f), cab);
            Box(root.transform, "Windscreen", new Vector3(0f, 1.9f, 3.62f), new Vector3(2.0f, 0.7f, 0.05f), dark);
            Box(root.transform, "Box", new Vector3(0f, 2.2f, -1.2f), new Vector3(2.4f, 2.7f, 4.8f), paint);
            FourWheels(root.transform, 2.1f, 2.8f, -1.9f, 0.5f, 0.3f, tyre, namedWheels, dualRear: true);
            return root;
        }

        /// <summary>A bucket truck: cab, utility bed, outriggers, a turret, two boom sections and a basket, stowed along the truck.</summary>
        public static GameObject BucketTruck(string name = "Bucket Truck Model", bool namedWheels = true, Color? colour = null)
        {
            var root = new GameObject(name);
            var paint = Paint(colour ?? new Color(0.95f, 0.55f, 0.05f));
            var dark = Paint(new Color(0.08f, 0.09f, 0.1f), 0.8f);
            var steel = Paint(new Color(0.55f, 0.57f, 0.6f), 0.5f);
            var white = Paint(new Color(0.92f, 0.92f, 0.9f));
            var tyre = Paint(new Color(0.05f, 0.05f, 0.055f), 0.15f);
            Box(root.transform, "Chassis", new Vector3(0f, 0.8f, 0f), new Vector3(2.3f, 0.4f, 7.0f), dark);
            Box(root.transform, "Cab", new Vector3(0f, 1.65f, 2.5f), new Vector3(2.3f, 1.7f, 1.9f), paint);
            Box(root.transform, "Windscreen", new Vector3(0f, 1.9f, 3.46f), new Vector3(2.0f, 0.7f, 0.05f), dark);
            Box(root.transform, "Utility Bed", new Vector3(0f, 1.3f, -1.1f), new Vector3(2.4f, 0.9f, 4.0f), steel);
            FourWheels(root.transform, 2.0f, 2.4f, -2.2f, 0.5f, 0.32f, tyre, namedWheels);

            // outriggers: a leg at each corner of the bed that folds down
            foreach (float z in new[] { -2.7f, 0.5f })
                foreach (float side in new[] { -1f, 1f })
                    Box(root.transform, $"Outrigger {(z > 0 ? "F" : "R")}{(side < 0 ? "L" : "R")}", new Vector3(side * 1.35f, 0.95f, z), new Vector3(0.18f, 0.3f, 0.18f), paint);

            var turret = Box(root.transform, "Turret", new Vector3(0f, 1.95f, -2.5f), new Vector3(0.9f, 0.3f, 0.9f), steel).transform;
            var lower = new GameObject("Lower Boom").transform;
            lower.SetParent(turret, false);
            lower.position = root.transform.position + new Vector3(0f, 2.15f, -2.5f); // on top of the turret
            Box(lower, "Lower Boom Mesh", new Vector3(0f, 0f, 1.35f), new Vector3(0.28f, 0.34f, 2.7f), paint);
            var upper = new GameObject("Upper Boom").transform;
            upper.SetParent(lower, false);
            upper.localPosition = new Vector3(0f, 0f, 2.7f);
            Box(upper, "Upper Boom Mesh", new Vector3(0f, 0f, 1.2f), new Vector3(0.22f, 0.28f, 2.4f), paint);
            var basket = new GameObject("Basket").transform;
            basket.SetParent(upper, false);
            basket.localPosition = new Vector3(0f, 0f, 2.4f);
            Box(basket, "Basket Floor", new Vector3(0f, -0.4f, 0f), new Vector3(1.0f, 0.08f, 1.0f), white);
            foreach (float s in new[] { -0.5f, 0.5f })
            {
                Box(basket, "Basket Wall X", new Vector3(s, 0.1f, 0f), new Vector3(0.05f, 1.0f, 1.0f), white);
                Box(basket, "Basket Wall Z", new Vector3(0f, 0.1f, s), new Vector3(1.0f, 1.0f, 0.05f), white);
            }
            return root;
        }

        public static GameObject Build(VehiclePresetKind kind, bool namedWheels = true)
        {
            switch (kind)
            {
                case VehiclePresetKind.BoxTruck: return BoxTruck(namedWheels: namedWheels);
                case VehiclePresetKind.BucketTruck: return BucketTruck(namedWheels: namedWheels);
                default: return Pickup(namedWheels: namedWheels);
            }
        }
    }
}
