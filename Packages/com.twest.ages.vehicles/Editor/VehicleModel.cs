// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>
    /// What the editor can work out about a vehicle without the library: wheel layout,
    /// load per spring, ride frequencies, rest position and speed per gear. Used by the
    /// inspectors, the Vehicle Setup window, gizmos and validation.
    /// </summary>
    public sealed class VehicleModel
    {
        public struct Wheel
        {
            public AgesVehicleWheel Component;
            public WheelSetupAsset Setup;
            public Vector3 Position; // vehicle frame, metres
            public bool Driven;
            public float SprungMass; // kg carried at rest
            public float Frequency;  // Hz
            public float Sag;        // metres compressed from full drop at rest
            public float RestOffset; // metres above (+) the authored position at rest
            public float DampingRate; // N·s/m
        }

        public AgesWheeledVehicle Vehicle;
        public readonly List<Wheel> Wheels = new List<Wheel>();
        public Vector3 CentreOfMass;
        public float Mass;

        public static float Gravity => Mathf.Abs(Physics.gravity.y) > 0 ? Mathf.Abs(Physics.gravity.y) : 9.81f;

        public static VehicleModel Of(AgesWheeledVehicle vehicle)
        {
            var model = new VehicleModel { Vehicle = vehicle };
            var rb = vehicle.GetComponent<Rigidbody>();
            model.Mass = rb != null ? rb.mass : 0;
            model.CentreOfMass = vehicle.overrideCentreOfMass ? vehicle.centreOfMass : rb != null ? rb.centerOfMass : Vector3.zero;
            var t = vehicle.transform;
            var inverse = Quaternion.Inverse(t.rotation);
            var list = new List<AgesVehicleWheel>();
            vehicle.GetComponentsInChildren(false, list);
            float middle = 0;
            foreach (var w in list)
            {
                if (w.GetComponentInParent<AgesWheeledVehicle>() != vehicle) continue;
                var position = vehicle.IsSimulating && w.Vehicle == vehicle ? w.RestPosition : inverse * (w.transform.position - t.position);
                model.Wheels.Add(new Wheel { Component = w, Setup = w.setup, Position = position });
                middle += position.z;
            }
            if (model.Wheels.Count == 0) return model;
            middle /= model.Wheels.Count;

            var masses = SprungMasses(model.Wheels, model.CentreOfMass, model.Mass);
            var differential = vehicle.setup != null ? vehicle.setup.differential : Differential.RearWheelDrive;
            for (int i = 0; i < model.Wheels.Count; i++)
            {
                var w = model.Wheels[i];
                bool front = w.Component.axle == AxleMode.Front || (w.Component.axle == AxleMode.Automatic && w.Position.z > middle);
                bool rear = w.Component.axle == AxleMode.Rear || (w.Component.axle == AxleMode.Automatic && w.Position.z < middle);
                w.Driven = differential == Differential.AllWheelDrive ? front || rear
                    : differential == Differential.FrontWheelDrive ? front
                    : differential == Differential.RearWheelDrive ? rear
                    : w.Setup != null && (w.Setup.flags & WheelFlags.Engine) != 0;
                w.SprungMass = masses[i];
                if (w.Setup != null && w.SprungMass > 0 && w.Setup.springRate > 0)
                {
                    float k = w.Setup.springRate;
                    w.Frequency = Mathf.Sqrt(k / w.SprungMass) / (2 * Mathf.PI);
                    w.Sag = w.SprungMass * Gravity / k;
                    w.RestOffset = Mathf.Min(w.Sag, w.Setup.maxRaise + w.Setup.maxDrop) - w.Setup.maxDrop;
                    w.DampingRate = 2 * w.Setup.dampingRatio * Mathf.Sqrt(k * w.SprungMass);
                }
                model.Wheels[i] = w;
            }
            return model;
        }

        // The smallest set of loads that sums to the mass and balances at the centre of mass.
        static float[] SprungMasses(List<Wheel> wheels, Vector3 com, float mass)
        {
            int n = wheels.Count;
            var a = new float[3, n];
            for (int i = 0; i < n; i++)
            {
                a[0, i] = 1;
                a[1, i] = wheels[i].Position.x - com.x;
                a[2, i] = wheels[i].Position.z - com.z;
            }
            var g = new float[3, 4];
            for (int r = 0; r < 3; r++)
            {
                for (int c = 0; c < 3; c++)
                    for (int i = 0; i < n; i++) g[r, c] += a[r, i] * a[c, i];
                g[r, 3] = r == 0 ? mass : 0;
            }
            var x = new float[3];
            for (int c = 0; c < 3; c++)
            {
                if (Mathf.Abs(g[c, c]) < 1e-5f) continue; // no leverage on this axis
                for (int r = 0; r < 3; r++)
                {
                    if (r == c) continue;
                    float f = g[r, c] / g[c, c];
                    for (int k = c; k < 4; k++) g[r, k] -= f * g[c, k];
                }
            }
            for (int c = 0; c < 3; c++) x[c] = Mathf.Abs(g[c, c]) < 1e-5f ? 0 : g[c, 3] / g[c, c];
            var result = new float[n];
            for (int i = 0; i < n; i++)
                for (int r = 0; r < 3; r++) result[i] += a[r, i] * x[r];
            return result;
        }

        /// <summary>km/h at an engine speed in one gear, for a wheel radius.</summary>
        public static float SpeedAt(float rpm, float ratio, float finalDrive, float radius)
        {
            float overall = ratio * finalDrive;
            return overall <= 0 ? 0 : rpm / 60f * 2 * Mathf.PI * radius / overall * 3.6f;
        }

        public float DrivenRadius
        {
            get
            {
                foreach (var w in Wheels)
                    if (w.Driven && w.Setup != null) return w.Setup.radius;
                return Wheels.Count > 0 && Wheels[0].Setup != null ? Wheels[0].Setup.radius : 0.32f;
            }
        }
    }
}
