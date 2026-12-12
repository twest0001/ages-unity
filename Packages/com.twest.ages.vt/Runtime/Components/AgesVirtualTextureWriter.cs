// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Vt
{
    /// <summary>
    /// A renderer that paints into virtual textures: its materials' "AgesVtWrite"
    /// pass is drawn into every page it overlaps. Moving it re-renders the pages it
    /// left and the pages it entered.
    /// </summary>
    [ExecuteAlways]
    [RequireComponent(typeof(Renderer))]
    [AddComponentMenu("AGES/Virtual Texturing/Virtual Texture Writer")]
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    [UnityEngine.Icon("Packages/com.twest.ages.vt/Editor/Icons/AgesVtComponent.png")]
    public sealed class AgesVirtualTextureWriter : MonoBehaviour
    {
        [Tooltip("Draw order inside a page: higher values paint over lower ones.")]
        public int order;

        internal static readonly List<AgesVirtualTextureWriter> All = new List<AgesVirtualTextureWriter>();
        static bool s_Unsorted;

        Renderer _renderer;
        Bounds _lastBounds;

        public Renderer Renderer => _renderer != null ? _renderer : _renderer = GetComponent<Renderer>();

        internal static void SortByOrder()
        {
            if (!s_Unsorted) return;
            All.Sort((a, b) => a.order.CompareTo(b.order));
            s_Unsorted = false;
        }

        void OnEnable()
        {
            _lastBounds = Renderer.bounds;
            All.Add(this);
            s_Unsorted = true;
            AgesVtWorld.Invalidate(_lastBounds);
        }

        void OnDisable()
        {
            All.Remove(this);
            AgesVtWorld.Invalidate(_lastBounds);
        }

        void OnValidate()
        {
            s_Unsorted = true;
            if (isActiveAndEnabled) Repaint();
        }

        void LateUpdate()
        {
            if (!transform.hasChanged) return;
            transform.hasChanged = false;
            Repaint();
        }

        /// <summary>Call after changing the material or mesh.</summary>
        public void Repaint()
        {
            var now = Renderer.bounds;
            AgesVtWorld.Invalidate(_lastBounds);
            AgesVtWorld.Invalidate(now);
            _lastBounds = now;
        }
    }
}
