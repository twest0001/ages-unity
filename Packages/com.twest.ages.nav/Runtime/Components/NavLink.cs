// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Nav
{
    /// <summary>A jump, ladder or door between two places on the navmesh.</summary>
    [AddComponentMenu("AGES/Navigation/Nav Link")]
    [UnityEngine.Icon("Packages/com.twest.ages.nav/Editor/Icons/AgesNavComponent.png")]
    public sealed unsafe class NavLink : MonoBehaviour
    {
        [Tooltip("Nav world this link belongs to.")]
        public NavWorld world;
        [Tooltip("Start of the link in this object's local space, in meters.")]
        public Vector3 start = new Vector3(0f, 0f, -1f);
        [Tooltip("End of the link in this object's local space, in meters.")]
        public Vector3 end = new Vector3(0f, 0f, 1f);
        [Tooltip("Radius in meters within which an agent can use the link end points.")]
        [Min(0.01f)] public float radius = 0.5f;
        [Tooltip("Agents may cross in both directions; off allows only start to end.")]
        public bool bidirectional = true;
        [Tooltip("Agents pause at the entry and raise an event; call FinishLink when across.")]
        public bool smart;
        [Tooltip("Area type of the link, 1 to 63; it sets the path cost of crossing.")]
        [Range(1, 63)] public int area = 1;
        [Tooltip("Smart links: agents crossing at once. 0 is unlimited.")]
        [Min(0)] public int capacity = 1;

        ulong _link;

        void OnEnable() { if (Application.isPlaying) Add(); }
        void Start() { if (Application.isPlaying) Add(); }
        void OnDisable() => Remove();

        public void Add()
        {
            if (_link != 0) return;
            if (world == null) world = NavWorld.For(this);
            if (world == null || !world.IsCreated) return;
            NavWorld.System.Complete();
            var desc = new AgesNavLinkDesc
            {
                size = (uint)sizeof(AgesNavLinkDesc),
                version = AgesNavH.AGES_NAV_STRUCT_VERSION,
                start = transform.TransformPoint(start).ToAges(),
                end = transform.TransformPoint(end).ToAges(),
                radius_m = radius,
                flags = (bidirectional ? AgesNavH.AGES_NAV_LINK_BIDIRECTIONAL : 0u) |
                        (smart ? AgesNavH.AGES_NAV_LINK_SMART : 0u),
                area = (uint)area,
                capacity = (uint)capacity,
            };
            AgesNavLink link;
            NavWorld.Check(NavWorld.System.Api.link_add(NavWorld.System.Context, world.Handle, &desc, &link), "link_add");
            _link = link.id;
        }

        public void Remove()
        {
            if (_link != 0 && world != null && world.IsCreated && NavWorld.System.IsAttached)
            {
                NavWorld.System.Complete();
                NavWorld.System.Api.link_remove(NavWorld.System.Context, world.Handle, new AgesNavLink { id = _link });
            }
            _link = 0;
        }
    }
}
