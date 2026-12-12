// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Vehicles.Samples
{
    /// <summary>The sample's chase camera and HUD. 1, 2 and 3 pick the vehicle you drive.</summary>
    public sealed class VehicleSampleDirector : MonoBehaviour
    {
        public AgesWheeledVehicle[] vehicles;
        public Camera view;
        public float distance = 9f, height = 3.2f;

        int _current;
        GUIStyle _style;

        AgesWheeledVehicle Current => vehicles != null && vehicles.Length > 0 ? vehicles[_current % vehicles.Length] : null;

        void Start() => Select(0);

        public void Select(int index)
        {
            if (vehicles == null || index < 0 || index >= vehicles.Length) return;
            _current = index;
#if ENABLE_INPUT_SYSTEM
            // Only the chosen vehicle listens; the others hold their brakes.
            for (int i = 0; i < vehicles.Length; i++)
            {
                foreach (var component in vehicles[i].GetComponents<MonoBehaviour>())
                    if (component.GetType().Name == "AgesVehicleInputSystem") component.enabled = i == index;
                if (i == index) continue;
                vehicles[i].Throttle = vehicles[i].Steering = 0;
                vehicles[i].Handbrake = 1;
            }
#endif
        }

        void LateUpdate()
        {
            var v = Current;
            if (v == null || view == null) return;
            var forward = Vector3.ProjectOnPlane(v.transform.forward, Vector3.up).normalized;
            if (forward.sqrMagnitude < 0.5f) forward = Vector3.forward;
            var wanted = v.transform.position - forward * distance + Vector3.up * height;
            view.transform.position = Vector3.Lerp(view.transform.position, wanted, 1 - Mathf.Exp(-6 * Time.deltaTime));
            view.transform.LookAt(v.transform.position + Vector3.up);
        }

        void OnGUI()
        {
            var e = Event.current;
            if (e.type == EventType.KeyDown && e.keyCode >= KeyCode.Alpha1 && e.keyCode <= KeyCode.Alpha9)
                Select(e.keyCode - KeyCode.Alpha1);
            var v = Current;
            if (v == null) return;
            if (_style == null) _style = new GUIStyle(GUI.skin.label) { fontSize = 20 };
            var t = v.Telemetry;
            string gear = t.gear < 0 ? "R" : t.gear == 0 ? "N" : t.gear.ToString();
            GUILayout.BeginArea(new Rect(16, 12, 420, 200));
            GUILayout.Label($"{v.name}   {Mathf.Abs(v.SpeedKmh):F0} km/h", _style);
            GUILayout.Label($"Gear {gear}   {t.engine_rpm:F0} rpm", _style);
            GUILayout.Label("1-3 vehicle · WASD drive · Space handbrake · E/Q shift · R reset");
            GUILayout.EndArea();
        }
    }
}
