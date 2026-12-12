// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Hsm;
using Ages.SmartObjects;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Samples
{
    /// <summary>Runs the village in Play Mode: benches as boxes, agents instanced, counters on screen.</summary>
    public sealed class VillageDemo : MonoBehaviour
    {
        public VillageSim.Settings settings = VillageSim.Settings.Default;
        public Mesh agentMesh;
        public Mesh benchMesh;
        public Material agentMaterial;
        public Material benchMaterial;

        VillageSim _sim;
        Matrix4x4[] _matrices;

        public VillageSim Sim => _sim;

        void OnEnable() => Build();

        public void Build()
        {
            if (_sim != null) return;
            _sim = new VillageSim(settings);
            _matrices = new Matrix4x4[_sim.Agents.Length];
            if (benchMesh == null || benchMaterial == null) return;
            foreach (var bench in _sim.Benches)
            {
                var visual = new GameObject("Seat") { hideFlags = HideFlags.DontSave };
                visual.transform.SetParent(bench.transform, false);
                visual.transform.localPosition = new Vector3(0, 0.25f, -0.35f);
                visual.transform.localScale = new Vector3(1.8f, 0.5f, 0.5f);
                visual.AddComponent<MeshFilter>().sharedMesh = benchMesh;
                visual.AddComponent<MeshRenderer>().sharedMaterial = benchMaterial;
            }
        }

        public void Teardown()
        {
            _sim?.Dispose();
            _sim = null;
        }

        void OnDisable() => Teardown();

        void Update()
        {
            if (_sim == null) return;
            _sim.Tick(Mathf.Min(Time.deltaTime, 1f / 30f));
            Draw();
        }

        /// <summary>Submits the agents for this frame.</summary>
        public void Draw()
        {
            if (_sim == null || agentMesh == null || agentMaterial == null) return;
            for (int i = 0; i < _matrices.Length; i++)
                _matrices[i] = Matrix4x4.TRS(_sim.Agents[i].position + new Vector3(0, 0.5f, 0), Quaternion.identity,
                                             new Vector3(0.5f, 0.5f, 0.5f));
            var parameters = new RenderParams(agentMaterial)
            {
                shadowCastingMode = ShadowCastingMode.On,
                worldBounds = new Bounds(Vector3.zero, new Vector3(settings.size * 2, 10, settings.size * 2)),
            };
            for (int start = 0; start < _matrices.Length; start += 1023)
                Graphics.RenderMeshInstanced(parameters, agentMesh, 0, _matrices, Mathf.Min(1023, _matrices.Length - start), start);
        }

        void OnGUI()
        {
            if (_sim == null) return;
            string swaps = "";
#if UNITY_EDITOR
            int ok = 0, failed = 0;
            foreach (var r in HotSwap.History)
                if (r.Succeeded) ok++;
                else failed++;
            swaps = $"\nswaps {ok} (failed {failed})  generations sobj {Sobj.Handle.Generation}, hsm {HsmSystem.Handle.Generation}" +
                    $"\n{Sobj.Handle.BuildId}  |  {HsmSystem.Handle.BuildId}";
#endif
            GUI.Box(new Rect(8, 8, 460, 96), "");
            GUI.Label(new Rect(16, 12, 450, 90),
                $"agents {settings.agents}  benches {settings.benches}\n" +
                $"claims {_sim.Claims}  lost races {_sim.FailedClaims}  releases {_sim.Releases}{swaps}");
        }
    }
}
