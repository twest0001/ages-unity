// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>The project's area types. Id 0 is not walkable, 1 is the default, 2..63 are these.</summary>
    [CreateAssetMenu(menuName = "AGES/Navigation/Area Table", fileName = "NavAreaTable")]
    [Ages.EditorKit.AgesDefaultAsset("Navigation")]
    public sealed class NavAreaTable : ScriptableObject
    {
        [Serializable]
        public struct Area
        {
            public string name;
            public Color color;
            [Min(1f)] public float cost;
        }

        public const int FirstUserArea = 2;

        public List<Area> areas = new List<Area>();

        public int IdOf(string areaName)
        {
            for (int i = 0; i < areas.Count; i++)
                if (areas[i].name == areaName) return i + FirstUserArea;
            return -1;
        }

        public Color ColorOf(int id)
        {
            int i = id - FirstUserArea;
            if (i >= 0 && i < areas.Count) return areas[i].color;
            return id == 0 ? new Color(0.8f, 0.2f, 0.2f) : new Color(0.2f, 0.6f, 0.9f);
        }
    }
}
