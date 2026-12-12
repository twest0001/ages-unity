// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages;
using Ages.Ability;
using UnityEngine;

namespace Ages.Samples.AbilityArena
{
    /// <summary>The fight's numbers, with buttons for the crowd and a mid-fight hot swap.</summary>
    public sealed class ArenaOverlay : MonoBehaviour
    {
        public ArenaFight fight;
        public int crowdSize = 10000;
        string _swap = "";

        void OnGUI()
        {
            if (fight == null || fight.World == null || !fight.World.IsCreated) return;
            var world = fight.World;
            float scale = Mathf.Max(1, Screen.height / 720f);
            GUI.matrix = Matrix4x4.Scale(new Vector3(scale, scale, 1));
            GUILayout.BeginArea(new Rect(10, 10, 330, 320), GUI.skin.box);
            GUILayout.Label($"Ability Arena   t={world.Time,5:0.0}s   casts {fight.Casts}   knock-outs {fight.KnockOuts}");
            foreach (var hero in fight.heroes)
            {
                var a = hero.Actor;
                if (!a.IsRegistered) continue;
                GUILayout.Label($"{a.name}   HP {a.Get("Health"),4:0}  MP {a.Get("Mana"),4:0}  SH {a.Get("Shield"),3:0}" +
                                (a.HasTag("Status.Stun") ? "  STUN" : "") + (a.HasTag("Status.Burning") ? "  BURN" : ""));
            }
            GUILayout.Label($"Frame job: {(world.LastJobWasBursted ? "Burst" : "managed")}");
            GUILayout.BeginHorizontal();
            if (GUILayout.Button("Hot swap")) Swap();
            if (GUILayout.Button(fight.crowd != null && fight.crowd.Count > 0 ? "Remove crowd" : $"Crowd {crowdSize}"))
            {
                if (fight.crowd.Count > 0) fight.crowd.Clear();
                else fight.BeginCrowd(crowdSize);
            }
            GUILayout.EndHorizontal();
            if (_swap.Length > 0) GUILayout.Label(_swap);
            GUILayout.EndArea();
        }

        void Swap()
        {
#if UNITY_EDITOR
            // Runs at the next frame boundary; the fight carries on in the new library.
            HotSwap.Request("ability");
            _swap = "Swap requested.";
#else
            _swap = "Hot swapping is compiled out of players.";
#endif
        }
    }
}
