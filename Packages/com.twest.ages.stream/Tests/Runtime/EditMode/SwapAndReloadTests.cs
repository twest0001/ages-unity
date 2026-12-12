// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.TestTools;

namespace Ages.Stream.Tests
{
    /// <summary>Acceptance 5 and 6, on the manual Tick path (synchronous loads, so runs repeat exactly).</summary>
    public class SwapAndReloadTests
    {
        const float Step = 1f / 30f;
        const int Ticks = 90, SwapAt = 31;

        static Vector3 Path(int tick) => Vector3.Lerp(new Vector3(5, 0, 5), new Vector3(25, 0, 25), (tick - 10) / 50f);

        static void Destroy()
        {
            foreach (var w in Object.FindObjectsByType<StreamingWorld>()) Object.DestroyImmediate(w.gameObject);
            foreach (var s in Object.FindObjectsByType<StreamingSource>()) Object.DestroyImmediate(s.gameObject);
        }

        [TearDown]
        public void TearDown() => Destroy();

        // The command log of one run; `swap` hot-swaps the library before tick SwapAt.
        static List<string> Run(StreamingLayout layout, bool swap, out string detail)
        {
            var log = new List<string>();
            var (world, source) = TestWorld.Spawn(layout, Path(0), false);
            world.Create();
            var resyncs = new List<int>();
            world.Resynced += resyncs.Add;
            detail = "";
            for (int tick = 0; tick < Ticks; tick++)
            {
                if (swap && tick == SwapAt)
                {
                    uint before = StreamSystem.Handle.Generation;
                    int records = HotSwap.History.Count;
                    HotSwap.Request(StreamSystem.Name);
                    HotSwap.ProcessPending();
                    var record = HotSwap.History.Count > records ? HotSwap.History[HotSwap.History.Count - 1] : null;
                    detail = $"swap {(record != null && record.Succeeded ? "ok" : "FAILED")}, generation {before} -> " +
                             $"{StreamSystem.Handle.Generation}, resync reports {string.Join("+", resyncs)}";
                }
                source.transform.position = Path(tick);
                world.Tick(Step);
                foreach (var c in world.LastCommands) log.Add($"{tick}:{c.op}:{c.index}");
            }
            log.Add("end " + TestWorld.States(world));
            Destroy();
            return log;
        }

        [Test]
        public void HotSwapMidRunChangesNothing()
        {
            var layout = TestWorld.Build();
            var plain = Run(layout, false, out _);
            var swapped = Run(layout, true, out string detail);
            int first = Enumerable.Range(0, Mathf.Min(plain.Count, swapped.Count)).FirstOrDefault(i => plain[i] != swapped[i]);
            bool same = plain.SequenceEqual(swapped);
            int after = plain.Count(l => !l.StartsWith("end") && int.Parse(l.Split(':')[0]) >= SwapAt);
            TestWorld.Log(same && after > 0 && detail.StartsWith("swap ok") && !detail.EndsWith("reports "), "ws-c-5-hot-swap",
                          $"{detail}; {plain.Count - 1} commands ({after} after the swap), logs identical {same}" +
                          (same ? "" : $", first difference at {first}: {plain[first]} vs {swapped[first]}") + $"; {plain.Last()}");
        }

        static string Snapshot(StreamingWorld world) => $"{world.Handle.id}/{TestWorld.States(world)}";

        [UnityTest]
        public IEnumerator ScriptReloadKeepsTheWorld()
        {
            var (world, _) = TestWorld.Spawn(TestWorld.Build(), new Vector3(5, 0, 5), false);
            world.Create();
            for (int i = 0; i < 10; i++) world.Tick(Step);
            SessionState.SetString("Ages.Stream.Tests.Reload", Snapshot(world));

            EditorUtility.RequestScriptReload();
            yield return new WaitForDomainReload();

            // Nothing managed from before the reload is used from here on.
            var after = Object.FindObjectsByType<StreamingWorld>().Single();
            string before = SessionState.GetString("Ages.Stream.Tests.Reload", "");
            bool kept = after.IsCreated && Snapshot(after) == before;
            int resync = after.LastResyncCount;
            var commands = new StringBuilder();
            for (int i = 0; i < 10; i++)
            {
                after.Tick(Step);
                foreach (var c in after.LastCommands) commands.Append($"{c.op}:{c.index} ");
            }
            TestWorld.Log(kept && resync == 5 && commands.Length == 0 && Snapshot(after) == before &&
                          after.CellRoot(0) != null && after.CellRoot(0).activeSelf, "ws-c-6-reattach",
                          $"handle/states {before} -> {Snapshot(after)}, resync reports {resync}, " +
                          $"commands after reload '{commands}'");
        }
    }
}
