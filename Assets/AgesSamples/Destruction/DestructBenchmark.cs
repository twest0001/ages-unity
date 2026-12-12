// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using Ages.Destruct;
using Ages.Physics;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Samples.Destruction
{
    /// <summary>
    /// Debris cost in a player: breaks 20 cubes of 50 pieces each (1000 bodies) over a
    /// floor, then measures the AGES Physics step and the destruction step for 6 s of
    /// simulation at 60 Hz, once without and once with a debris budget. Prints
    /// AGES-BENCH lines and quits. Run the player with -batchmode -nographics.
    /// </summary>
    public sealed class DestructBenchmark : MonoBehaviour
    {
        public int objects = 20;
        public int piecesEach = 50;
        public float seconds = 6;

        DestructCollectionAsset _collection;

        IEnumerator Start()
        {
            Application.targetFrameRate = -1;
            Time.fixedDeltaTime = 1f / 60f;
            Time.maximumDeltaTime = 1f; // never drop steps: each fixed step is measured
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = cube.GetComponent<MeshFilter>().sharedMesh;
            Destroy(cube);
            var recipe = new FractureRecipe();
            recipe.steps[0].pieces = piecesEach;
            recipe.steps[0].seed = 3;
            var watch = System.Diagnostics.Stopwatch.StartNew();
            _collection = DestructCollectionBuild.Create(mesh, recipe, null);
            Debug.Log($"AGES-BENCH destruct runtime build: cube into {piecesEach} pieces in {watch.Elapsed.TotalMilliseconds:0} ms " +
                      $"({_collection.nodeCount} nodes)");
            yield return Phase("no budget", false);
            yield return Phase("budget (cap 400, freeze after 1 s asleep)", true);
            _collection.settings.sleepThresholdScale = 4;
            yield return Phase("budget and sleep threshold x4", true);
            Debug.Log("AGES-BENCH done");
            Application.Quit(0);
        }

        IEnumerator Phase(string name, bool budget)
        {
            var root = new GameObject("Bench " + name);
            var physics = new GameObject("AGES Physics World");
            physics.transform.SetParent(root.transform);
            var physicsWorld = physics.AddComponent<AgesPhysicsWorld>();
            var floor = GameObject.CreatePrimitive(PrimitiveType.Cube);
            floor.transform.SetParent(root.transform);
            floor.transform.position = new Vector3(0, -0.5f, 0);
            floor.transform.localScale = new Vector3(80, 1, 80);
            floor.AddComponent<AgesBoxCollider>();
            var destruction = new GameObject("AGES Destruction World");
            destruction.transform.SetParent(root.transform);
            destruction.SetActive(false);
            var world = destruction.AddComponent<AgesDestructionWorld>();
            world.physicsWorld = physicsWorld;
            if (budget)
            {
                world.maxDebrisBodies = 400;
                world.freezeOverCap = true;
                world.freezeAfterSleep = 1;
            }
            destruction.SetActive(true);

            var items = new List<AgesDestructible>();
            for (int i = 0; i < objects; i++)
            {
                var go = new GameObject("Cube " + i);
                go.SetActive(false);
                go.transform.SetParent(root.transform);
                go.transform.position = new Vector3((i % 5 - 2) * 3f, 1.2f, (i / 5 - 1.5f) * 3f);
                go.transform.localScale = Vector3.one * 1.5f;
                var d = go.AddComponent<AgesDestructible>();
                d.collection = _collection;
                d.keepDebris = true;
                go.SetActive(true);
                items.Add(d);
            }
            for (int i = 0; i < 10; i++) yield return new WaitForFixedUpdate();
            foreach (var d in items) world.ApplyStrain(d.transform.position, 2f, 1e9f);
            yield return new WaitForFixedUpdate();
            yield return new WaitForFixedUpdate();
            var start = world.Stats();

            var phys = new List<double>();
            var destruct = new List<double>();
            var dynamicBodies = new List<int>();
            int steps = Mathf.RoundToInt(seconds / Time.fixedDeltaTime);
            uint last = physicsWorld.StepCount;
            while (phys.Count < steps)
            {
                yield return new WaitForFixedUpdate();
                if (physicsWorld.StepCount == last) continue;
                last = physicsWorld.StepCount;
                phys.Add(physicsWorld.LastStepMilliseconds);
                destruct.Add(world.LastStepMilliseconds);
                dynamicBodies.Add((int)world.Stats().dynamic_bodies);
            }
            var end = world.Stats();
            int second = Mathf.Min(60, steps);
            Debug.Log($"AGES-BENCH destruct {name}: {start.bodies} bodies after the break ({start.dynamic_bodies} dynamic); " +
                      $"AGES Physics step first 1 s median {Median(phys.Take(second))} ms, p95 {P95(phys.Take(second))} ms, max {phys.Take(second).Max():0.00} ms; " +
                      $"whole {seconds:0} s median {Median(phys)} ms, p95 {P95(phys)} ms; " +
                      $"destruct step median {Median(destruct)} ms, p95 {P95(destruct)} ms; " +
                      $"at the end {end.dynamic_bodies} dynamic, {end.sleeping_bodies} asleep, {end.frozen_bodies} frozen; " +
                      $"{SystemInfo.processorCount} threads, {SystemInfo.processorType}");
            Destroy(root);
            yield return null;
            yield return null;
        }

        static string Median(IEnumerable<double> values)
        {
            var sorted = values.OrderBy(v => v).ToList();
            return sorted.Count == 0 ? "-" : sorted[sorted.Count / 2].ToString("0.00");
        }

        static string P95(IEnumerable<double> values)
        {
            var sorted = values.OrderBy(v => v).ToList();
            return sorted.Count == 0 ? "-" : sorted[Mathf.Min(sorted.Count - 1, (int)(sorted.Count * 0.95f))].ToString("0.00");
        }
    }
}
