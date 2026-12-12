// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using Unity.Collections;
using UnityEngine;
using UnityEngine.TestTools;

namespace Ages.Stream.Tests
{
    /// <summary>Acceptance 3: activations that cost 1 ms each, against a 2 ms budget.</summary>
    public class BudgetTests
    {
        sealed class SpinOnEnable : MonoBehaviour
        {
            void OnEnable()
            {
                var clock = Stopwatch.StartNew();
                while (clock.Elapsed.TotalMilliseconds < 1.0) { }
            }
        }

        sealed class ObjectLoader : ICellLoader
        {
            public readonly List<GameObject> roots = new List<GameObject>();
            public int Active => roots.FindAll(r => r.activeSelf).Count;

            public ObjectLoader(int count)
            {
                for (int i = 0; i < count; i++)
                {
                    var root = new GameObject("Cell " + i);
                    root.SetActive(false);
                    root.AddComponent<SpinOnEnable>();
                    roots.Add(root);
                }
            }

            public void Load(int cell, CellEntry entry) { }
            public void Activate(int cell, CellEntry entry) => roots[cell].SetActive(true);
            public void Deactivate(int cell, CellEntry entry) => roots[cell].SetActive(false);
            public void Unload(int cell, CellEntry entry) { }
            public void Poll(List<AgesStreamCellReport> reports) { }
            public GameObject Root(int cell) => roots[cell];
            public void UnloadAll() => roots.ForEach(Object.DestroyImmediate);
        }

        static NativeArray<AgesStreamCommand> Activations(int first, int count, uint flags)
        {
            var commands = new NativeArray<AgesStreamCommand>(count, Allocator.Persistent);
            for (int i = 0; i < count; i++)
                commands[i] = new AgesStreamCommand { op = AgesStreamH.AGES_STREAM_OP_ACTIVATE, index = (uint)(first + i), flags = flags };
            return commands;
        }

        [UnityTest]
        public IEnumerator ActivationsSpreadOverFrames()
        {
            var loader = new ObjectLoader(40);
            var entries = new List<CellEntry>();
            for (int i = 0; i < 40; i++) entries.Add(new CellEntry());
            var executor = new CommandExecutor(entries, loader) { budgetMilliseconds = 2f };
            var none = new NativeArray<AgesStreamCommand>(0, Allocator.Persistent);
            var normal = Activations(0, 20, 0);
            var urgent = Activations(20, 20, AgesStreamH.AGES_STREAM_CMD_BLOCKING);
            try
            {
                executor.Execute(normal, 20);
                int frames = 1, most = executor.Stats.activations;
                float worst = executor.Stats.milliseconds;
                while (executor.Waiting > 0 && frames < 100)
                {
                    yield return null;
                    executor.Execute(none, 0);
                    frames++;
                    most = Mathf.Max(most, executor.Stats.activations);
                    worst = Mathf.Max(worst, executor.Stats.milliseconds);
                }
                TestWorld.Log(frames >= 8 && loader.Active == 20 && most <= 2, "ws-c-3-budget",
                              $"20 x 1 ms activations took {frames} frames, at most {most} a frame, worst frame {worst:F2} ms (budget 2)");

                yield return null;
                executor.Execute(urgent, 20);
                TestWorld.Log(loader.Active == 40 && executor.Waiting == 0, "ws-c-3-blocking",
                              $"20 blocking activations ran at once in {executor.Stats.milliseconds:F2} ms");
            }
            finally
            {
                none.Dispose();
                normal.Dispose();
                urgent.Dispose();
                loader.UnloadAll();
            }
        }
    }
}
