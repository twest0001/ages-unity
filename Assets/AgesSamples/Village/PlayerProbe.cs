// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using Ages.Hsm;
using Ages.SmartObjects;
using UnityEngine;

namespace Ages.Samples
{
    /// <summary>
    /// `&lt;player&gt; -batchmode -nographics -agesProbe N` runs N simulated frames from
    /// the player's own plugin folder, logs AGES-PLAYER-PASS or -FAIL and quits.
    /// </summary>
    static class PlayerProbe
    {
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.AfterSceneLoad)]
        static void Run()
        {
            if (Application.isEditor) return;
            var args = Environment.GetCommandLineArgs();
            int at = Array.IndexOf(args, "-agesProbe");
            if (at < 0 || at + 1 >= args.Length || !int.TryParse(args[at + 1], out int frames)) return;
            int code = 1;
            try
            {
                foreach (var demo in UnityEngine.Object.FindObjectsByType<VillageDemo>(FindObjectsInactive.Exclude))
                    demo.enabled = false; // one village at a time
                string sobj = SystemPaths.Resolve(Sobj.Handle), hsm = SystemPaths.Resolve(HsmSystem.Handle);
                using (var sim = new VillageSim(VillageSim.Settings.Default))
                {
                    for (int i = 0; i < frames; i++) sim.Tick(1f / 60f);
                    AgesHost.DrainLog();
                    bool ok = sim.Claims > 0 && sim.Releases > 0 && File.Exists(sobj) && File.Exists(hsm);
                    code = ok ? 0 : 1;
                    Debug.Log($"AGES-PLAYER-{(ok ? "PASS" : "FAIL")} frames={frames} claims={sim.Claims} releases={sim.Releases} " +
                              $"burstQueries={sim.QueriesRanAsBurst} burstTicks={sim.Machines.RanAsBurst} sobj={sobj} hsm={hsm}");
                }
            }
            catch (Exception e)
            {
                Debug.Log("AGES-PLAYER-FAIL " + e);
            }
            // Unity 6000.7's Linux HID input thread (started when the new Input System is active) crashes
            // the player if it quits while that thread is still making its first device scan, about one
            // to two seconds after launch. The probe finishes inside that window, so it quits on a later
            // frame once the player has been up for a few seconds.
            var quitter = new GameObject("AGES Player Probe Quit") { hideFlags = HideFlags.HideAndDontSave };
            UnityEngine.Object.DontDestroyOnLoad(quitter);
            quitter.AddComponent<QuitWhenSettled>().Code = code;
        }

        sealed class QuitWhenSettled : MonoBehaviour
        {
            const float SettleSeconds = 5f;
            public int Code;
            void Update()
            {
                if (Time.realtimeSinceStartup >= SettleSeconds) Application.Quit(Code);
            }
        }
    }
}
