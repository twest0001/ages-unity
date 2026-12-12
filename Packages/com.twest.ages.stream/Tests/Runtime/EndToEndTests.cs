// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.TestTools;

namespace Ages.Stream.Tests
{
    /// <summary>
    /// Acceptance 4: a source moving across a 3x3 world, with the native library,
    /// async scene loads and the player-loop tick.
    /// </summary>
    public class EndToEndTests
    {
        StreamingWorld _world;
        StreamingSource _source;

        [UnityTearDown]
        public IEnumerator TearDown()
        {
            if (_world != null) Object.Destroy(_world.gameObject);
            if (_source != null) Object.Destroy(_source.gameObject);
            yield return null;
        }

        IEnumerator Settle(string expected)
        {
            for (int frame = 0; frame < 900; frame++)
            {
                if (TestWorld.States(_world) == expected) break;
                yield return null;
            }
            for (int i = 0; i < 10; i++) yield return null; // proxies follow the reports
        }

        // For each of the nine proxies: 1 = drawn, 0 = not.
        string Proxies()
        {
            var root = _world.CellRoot(TestWorld.ProxyCell);
            if (root == null) return "-";
            var bits = new char[TestWorld.Cells];
            foreach (var proxy in root.GetComponentsInChildren<StreamProxy>(true))
                bits[proxy.proxyIndex] = proxy.gameObject.activeInHierarchy && !proxy.GetComponent<Renderer>().forceRenderingOff ? '1' : '0';
            return new string(bits);
        }

        static string ProxiesExcept(params int[] active) =>
            new string(Enumerable.Range(0, TestWorld.Cells).Select(i => active.Contains(i) ? '0' : '1').ToArray());

        [UnityTest]
        public IEnumerator SourceMovesAcrossTheWorld()
        {
            var layout = TestWorld.Build();
            (_world, _source) = TestWorld.Spawn(layout, new Vector3(5, 0, 5), true);
            var activated = new List<int>();
            var unloaded = new List<int>();
            yield return null; // Start creates the world
            _world.CellActivated += (cell, entry) => activated.Add(cell);
            _world.CellUnloaded += (cell, entry) => unloaded.Add(cell);

            yield return Settle(TestWorld.Expect(0, 1, 3, 4));
            string states = TestWorld.States(_world), proxies = Proxies();
            TestWorld.Log(states == TestWorld.Expect(0, 1, 3, 4) && proxies == ProxiesExcept(0, 1, 3, 4), "ws-c-4-near",
                          $"cells {states}, proxies drawn {proxies}, IsCellLoaded(100) {_world.IsCellLoaded(100)}");

            for (int i = 1; i <= 60; i++)
            {
                _source.transform.position = Vector3.Lerp(new Vector3(5, 0, 5), new Vector3(25, 0, 25), i / 60f);
                yield return null;
            }
            yield return Settle(TestWorld.Expect(4, 5, 7, 8));
            states = TestWorld.States(_world);
            proxies = Proxies();
            TestWorld.Log(states == TestWorld.Expect(4, 5, 7, 8) && proxies == ProxiesExcept(4, 5, 7, 8) &&
                          unloaded.Contains(0) && activated.Contains(8), "ws-c-4-moved",
                          $"cells {states}, proxies drawn {proxies}, {activated.Count} activations, {unloaded.Count} unloads");

            var layer = layout.layers[0];
            _world.SetLayerState(layer, StreamLayerState.Unloaded);
            yield return Settle(TestWorld.Expect(4, 5, 7));
            states = TestWorld.States(_world);
            TestWorld.Log(states == TestWorld.Expect(4, 5, 7) && _world.GetLayerState(layer) == StreamLayerState.Unloaded,
                          "ws-c-4-layer", $"layer {layer.layerName} unloaded: cells {states}");

            activated.Clear();
            var wait = _world.WaitUntilLoaded(new Vector3(5, 0, 25), 4f).GetAwaiter();
            for (int frame = 0; frame < 900 && !wait.IsCompleted; frame++) yield return null;
            bool done = wait.IsCompleted;
            if (done) wait.GetResult();
            TestWorld.Log(done && activated.Contains(6), "ws-c-4-wait-until-loaded",
                          $"completed {done}, cell 6 was activated {activated.Contains(6)}");
        }
    }
}
