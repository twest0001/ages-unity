// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Move
{
    /// <summary>
    /// An empty edit-mode scene with a hand-stepped motion world. Edit mode runs no
    /// OnEnable, so motors and bodies are added here.
    /// </summary>
    sealed class Stage : IDisposable
    {
        public const float Radius = 0.35f, Height = 1.8f;
        public readonly AgesMotionWorld World;
        public readonly AgesMovementSet Set;
        readonly List<Object> _owned = new List<Object>();

        public Stage(bool floor = true, AgesSpeculation speculation = AgesSpeculation.PreviousTick)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            AgesMotionBody.All.Clear();
            World = new GameObject("World").AddComponent<AgesMotionWorld>();
            World.automatic = false;
            World.tickSeconds = 0.02f;
            World.speculation = speculation;
            World.Create();
            Set = ScriptableObject.CreateInstance<AgesMovementSet>();
            _owned.Add(Set);
            if (floor) Box("Floor", new Vector3(0, -0.5f, 0), new Vector3(60, 1, 60));
        }

        public GameObject Box(string name, Vector3 center, Vector3 size, Quaternion? rotation = null)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.SetPositionAndRotation(center, rotation ?? Quaternion.identity);
            go.transform.localScale = size;
            return go;
        }

        /// <summary>A ramp whose top starts at `foot` and rises towards +X.</summary>
        public GameObject Ramp(Vector3 foot, float degrees, float length = 6f)
        {
            float a = degrees * Mathf.Deg2Rad;
            var along = new Vector3(Mathf.Cos(a), Mathf.Sin(a), 0);
            var normal = new Vector3(-Mathf.Sin(a), Mathf.Cos(a), 0);
            return Box($"Ramp {degrees}", foot + along * (length * 0.5f) - normal * 0.25f, new Vector3(length, 0.5f, 3f),
                Quaternion.Euler(0, 0, degrees));
        }

        /// <summary>`count` steps of height `rise` going up towards +X from x = start.</summary>
        public void Stairs(float start, float rise, int count = 5, float run = 0.4f, float z = 0f)
        {
            for (int i = 0; i < count; i++)
            {
                float length = i == count - 1 ? 8f : run;
                float height = (i + 1) * rise;
                Box($"Step {rise} #{i}", new Vector3(start + i * run + length * 0.5f, height * 0.5f, z), new Vector3(length, height, 2f));
            }
        }

        public AgesMotionBody Body(GameObject go)
        {
            var body = go.AddComponent<AgesMotionBody>();
            AgesMotionBody.Register(body);
            return body;
        }

        /// <summary>A motor whose feet start at `feet`.</summary>
        public AgesCharacterMotor Motor(Vector3 feet, AgesMovementSet set = null)
        {
            var go = new GameObject("Character", typeof(CapsuleCollider));
            go.transform.position = feet + Vector3.up * 0.02f;
            var capsule = go.GetComponent<CapsuleCollider>();
            capsule.radius = Radius;
            capsule.height = Height;
            capsule.center = new Vector3(0, Height * 0.5f, 0);
            var motor = go.AddComponent<AgesCharacterMotor>();
            motor.movementSet = set != null ? set : Set;
            World.Add(motor);
            return motor;
        }

        public void Run(int ticks, Action<int> each = null)
        {
            for (int i = 0; i < ticks; i++)
            {
                each?.Invoke(i);
                World.Step();
            }
        }

        public static float Feet(AgesCharacterMotor motor) => motor.Position.y - Height * 0.5f;

        public void Dispose()
        {
            World.Release();
            AgesMotionBody.All.Clear();
            foreach (var o in _owned) Object.DestroyImmediate(o);
        }
    }
}
