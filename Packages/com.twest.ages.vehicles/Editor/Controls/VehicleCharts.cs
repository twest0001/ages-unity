// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Vehicles.EditorTools
{
    /// <summary>The setup curves as charts, shared by the inspectors and the Vehicle Setup window.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    static class VehicleCharts
    {
        const int Samples = 64;

        public static void Torque(XYChart chart, EngineSetupAsset engine, float rpmNow = -1)
        {
            if (engine == null)
            {
                chart.Set(System.Array.Empty<(string, Vector2[], int)>());
                return;
            }
            var torque = new Vector2[Samples];
            var power = new Vector2[Samples];
            for (int i = 0; i < Samples; i++)
            {
                float rpm = Mathf.Lerp(0, engine.maxRpm, i / (Samples - 1f));
                float t = engine.TorqueAt(rpm);
                torque[i] = new Vector2(rpm, t);
                power[i] = new Vector2(rpm, t * rpm * 2 * Mathf.PI / 60 / 1000);
            }
            chart.Set(new[] { ("Torque (N·m)", torque, 0), ("Power (kW)", power, 1) }, new[] { engine.idleRpm });
        }

        public static void Gears(XYChart chart, TransmissionSetupAsset gearbox, EngineSetupAsset engine, float radius)
        {
            var box = gearbox != null ? gearbox : Defaults<TransmissionSetupAsset>();
            float maxRpm = engine != null ? engine.maxRpm : 4500, idle = engine != null ? engine.idleRpm : 1200;
            var lines = new List<(string, Vector2[], int)>();
            float top = 0;
            if (box.forwardRatios != null)
                for (int g = 0; g < box.forwardRatios.Length; g++)
                {
                    float ratio = box.forwardRatios[g];
                    var a = new Vector2(VehicleModel.SpeedAt(idle, ratio, box.finalDriveRatio, radius), idle);
                    var b = new Vector2(VehicleModel.SpeedAt(maxRpm, ratio, box.finalDriveRatio, radius), maxRpm);
                    top = Mathf.Max(top, b.x);
                    lines.Add(("Gears (rpm over km/h)", new[] { a, b }, 0));
                }
            if (box.type == TransmissionType.Automatic)
            {
                lines.Add(("Shift up", new[] { new Vector2(0, box.changeUpRpm), new Vector2(top, box.changeUpRpm) }, 5));
                lines.Add(("Shift down", new[] { new Vector2(0, box.changeDownRpm), new Vector2(top, box.changeDownRpm) }, 2));
            }
            chart.Set(lines);
        }

        public static void Steering(XYChart chart, SteeringSetupAsset steering, float maxSteerAngle)
        {
            var s = steering != null ? steering : Defaults<SteeringSetupAsset>();
            var points = new Vector2[Samples];
            float end = s.speedCurve != null && s.speedCurve.length > 0 ? s.speedCurve[s.speedCurve.length - 1].time : 50;
            for (int i = 0; i < Samples; i++)
            {
                float v = end * i / (Samples - 1f);
                float scale = s.speedCurve != null && s.speedCurve.length > 0 ? s.speedCurve.Evaluate(v) : 1;
                points[i] = new Vector2(v * 3.6f, scale * maxSteerAngle);
            }
            chart.Set(new[] { ("Steering lock (° over km/h)", points, 2) });
        }

        static readonly Dictionary<System.Type, ScriptableObject> s_Defaults = new Dictionary<System.Type, ScriptableObject>();

        static T Defaults<T>() where T : ScriptableObject
        {
            if (!s_Defaults.TryGetValue(typeof(T), out var asset) || asset == null)
            {
                asset = ScriptableObject.CreateInstance<T>();
                asset.hideFlags = HideFlags.HideAndDontSave;
                s_Defaults[typeof(T)] = asset;
            }
            return (T)asset;
        }
    }
}
