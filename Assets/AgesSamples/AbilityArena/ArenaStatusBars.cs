// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Ability;
using UnityEngine;

namespace Ages.Samples.AbilityArena
{
    /// <summary>Health, mana and shield bars with names and states, in the world.</summary>
    public sealed class ArenaStatusBars : MonoBehaviour
    {
        struct Row
        {
            public AbilityActor Actor;
            public Transform Health, Mana, Shield;
            public TextMesh Text;
            public string Shown;
        }

        public ArenaFight fight;
        public Material health, mana, shield;
        public string banner = "";

        readonly List<Row> _rows = new List<Row>();
        TextMesh _banner;
        const float Width = 1.4f;

        Transform Bar(Material material, Vector3 at)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            Destroy(go.GetComponent<Collider>());
            go.transform.SetParent(transform, false);
            go.transform.position = at;
            go.GetComponent<MeshRenderer>().sharedMaterial = material;
            return go.transform;
        }

        TextMesh Label(Vector3 at, float size)
        {
            var go = new GameObject("Label");
            go.transform.SetParent(transform, false);
            go.transform.position = at;
            var text = go.AddComponent<TextMesh>();
            var font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            text.font = font;
            go.GetComponent<MeshRenderer>().sharedMaterial = font.material;
            text.fontSize = 64;
            text.characterSize = size;
            text.anchor = TextAnchor.LowerCenter;
            text.alignment = TextAlignment.Center;
            return text;
        }

        void Add(AbilityActor actor, bool full)
        {
            var at = actor.transform.position + Vector3.up * 1.5f;
            var row = new Row { Actor = actor, Health = Bar(health, at), Text = Label(at + Vector3.up * 0.22f, 0.035f) };
            if (full)
            {
                row.Mana = Bar(mana, at + Vector3.down * 0.14f);
                row.Shield = Bar(shield, at + Vector3.down * 0.28f);
            }
            _rows.Add(row);
        }

        void Start()
        {
            foreach (var hero in fight.heroes) Add(hero.Actor, true);
            foreach (var dummy in fight.dummies) Add(dummy, false);
            _banner = Label(new Vector3(0, 4.2f, 2), 0.06f);
        }

        static void Fill(Transform bar, float fraction)
        {
            if (bar == null) return;
            fraction = Mathf.Clamp01(fraction);
            bar.gameObject.SetActive(fraction > 0.001f);
            bar.localScale = new Vector3(Width * fraction, 0.1f, 0.05f);
        }

        void LateUpdate()
        {
            if (_banner != null) _banner.text = banner;
            // Bars and names face whichever camera looks at them.
            var camera = Camera.main;
            if (camera != null)
                foreach (Transform child in transform) child.rotation = camera.transform.rotation;
            for (int i = 0; i < _rows.Count; i++)
            {
                var row = _rows[i];
                var actor = row.Actor;
                if (actor == null || !actor.IsRegistered) continue;
                Fill(row.Health, actor.Get("Health") / actor.Get("MaxHealth"));
                if (row.Mana != null)
                {
                    Fill(row.Mana, actor.Get("Mana") / actor.Get("MaxMana"));
                    Fill(row.Shield, actor.Get("Shield") / 40f);
                }
                string state = (actor.HasTag("Status.Stun") ? " STUNNED" : "") + (actor.HasTag("Status.Burning") ? " burning" : "") +
                               (actor.HasTag("Status.Shielded") ? " shielded" : "");
                string text = state.Length == 0 ? actor.name : actor.name + "\n" + state.TrimStart();
                if (text == row.Shown) continue;
                row.Text.text = row.Shown = text;
                _rows[i] = row;
            }
        }
    }
}
