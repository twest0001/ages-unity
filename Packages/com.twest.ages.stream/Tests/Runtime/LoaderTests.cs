// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using Unity.Collections;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.TestTools;

namespace Ages.Stream.Tests
{
    /// <summary>Acceptance 2: scripted commands against the scene loader, no native library.</summary>
    public class LoaderTests
    {
        static void Issue(CommandExecutor executor, uint op, IEnumerable<int> cells)
        {
            var list = cells.ToArray();
            using var commands = new NativeArray<AgesStreamCommand>(list.Length, Allocator.Temp);
            var write = commands;
            for (int i = 0; i < list.Length; i++)
                write[i] = new AgesStreamCommand { op = op, index = (uint)list[i], payload = (ulong)list[i], flags = AgesStreamH.AGES_STREAM_CMD_BLOCKING };
            executor.Execute(commands, list.Length);
        }

        static IEnumerator Collect(ICellLoader loader, List<AgesStreamCellReport> into, int count)
        {
            for (int frame = 0; frame < 600; frame++)
            {
                loader.Poll(into);
                if (into.Count >= count) yield break;
                yield return null;
            }
        }

        [UnityTest]
        public IEnumerator CommandsProduceReportsInOrder()
        {
            var entries = new List<CellEntry>();
            for (int i = 0; i < 4; i++) entries.Add(new CellEntry { scenePath = TestWorld.CellScene(i) });
            entries.Add(new CellEntry { scenePath = TestWorld.Folder + "/Missing.unity" });
            var loader = new SceneCellLoader(entries);
            var executor = new CommandExecutor(entries, loader);
            var four = Enumerable.Range(0, 4).ToArray();
            var reports = new List<AgesStreamCellReport>();

            Issue(executor, AgesStreamH.AGES_STREAM_OP_LOAD, four);
            yield return Collect(loader, reports, 4);
            bool inactive = four.All(i => loader.Root(i) != null && !loader.Root(i).activeSelf);
            Issue(executor, AgesStreamH.AGES_STREAM_OP_ACTIVATE, four);
            yield return Collect(loader, reports, 8);
            bool active = four.All(i => loader.Root(i).activeInHierarchy);
            Issue(executor, AgesStreamH.AGES_STREAM_OP_DEACTIVATE, four);
            yield return Collect(loader, reports, 12);
            Issue(executor, AgesStreamH.AGES_STREAM_OP_UNLOAD, four);
            yield return Collect(loader, reports, 16);

            var sequences = four.Select(i => string.Join(",", reports.Where(r => r.cell == i).Select(r => r.state))).ToArray();
            bool unloaded = four.All(i => !SceneManager.GetSceneByPath(TestWorld.CellScene(i)).isLoaded);
            TestWorld.Log(inactive && active && unloaded && sequences.All(s => s == "1,2,1,0"), "ws-c-2-loader",
                          $"reports per cell [{string.Join(" | ", sequences)}], root inactive when loaded {inactive}, " +
                          $"active when activated {active}, scenes gone {unloaded}");

            reports.Clear();
            Issue(executor, AgesStreamH.AGES_STREAM_OP_LOAD, new[] { 4 });
            yield return Collect(loader, reports, 1);
            TestWorld.Log(reports.Count == 1 && reports[0].state == AgesStreamH.AGES_STREAM_FAILED, "ws-c-2-missing-scene",
                          $"{reports.Count} report(s), state {(reports.Count > 0 ? reports[0].state : 99)}");
        }
    }
}
