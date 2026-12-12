// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Sockets;
using UnityEngine;

namespace Ages.Neighborhood
{
    /// <summary>
    /// A house built from a <see cref="HouseSpec"/> and a <see cref="HouseKit"/>. Press Rebuild to regenerate it; the
    /// builder places the attach sockets (window boards, roof tarps, door sandbags, tie-downs, pump drain) as it goes.
    /// </summary>
    [AddComponentMenu("AGES/Neighborhood/House")]
    [DisallowMultipleComponent]
    [HelpURL("Packages/com.twest.ages.neighborhood/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.neighborhood/Editor/Icons/HouseAuthoring.png")]
    public sealed class HouseAuthoring : MonoBehaviour
    {
        [Tooltip("What to build.")] public HouseSpec spec = new HouseSpec();
        [Tooltip("Parts and colors. Empty: simple boxes with default colors.")] public HouseKit kit;
        [Tooltip("Build when the object is created in play mode. In the editor, press Rebuild.")] public bool buildOnStart;

        [SerializeField, HideInInspector] float _frontDoorX;
        [SerializeField, HideInInspector] Vector3 _size;
        [SerializeField, HideInInspector] int _windows, _doors;

        /// <summary>House-local X of the front door's centre, for paths.</summary>
        public float FrontDoorX => _frontDoorX;
        /// <summary>Width, height and depth of the walls and roof in meters.</summary>
        public Vector3 Size => _size;
        public int WindowCount => _windows;
        public int DoorCount => _doors;

        void Start() { if (buildOnStart && Application.isPlaying && transform.childCount == 0) Rebuild(); }

        /// <summary>Removes the old parts and builds the house again from the spec.</summary>
        public void Rebuild()
        {
            Clear();
            var built = HouseBuilder.BuildInto(this, new BuildContext(kit));
            _frontDoorX = built.frontDoorX; _size = built.size; _windows = built.windows; _doors = built.doors;
        }

        /// <summary>Destroys every child (the parts and the sockets).</summary>
        public void Clear()
        {
            for (int i = transform.childCount - 1; i >= 0; i--)
            {
                var c = transform.GetChild(i).gameObject;
                if (Application.isPlaying) Destroy(c); else DestroyImmediate(c);
            }
        }

        internal void Record(float frontDoorX, Vector3 size, int windows, int doors) { _frontDoorX = frontDoorX; _size = size; _windows = windows; _doors = doors; }

        /// <summary>The house's sockets of a type (any type when null).</summary>
        public List<InteractionSocket> Sockets(string type = null)
        {
            var list = new List<InteractionSocket>();
            foreach (var s in GetComponentsInChildren<InteractionSocket>(true)) if (type == null || s.socketType == type) list.Add(s);
            return list;
        }
    }
}
