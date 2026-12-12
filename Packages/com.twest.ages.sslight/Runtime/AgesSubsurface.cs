// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.ScreenSpace
{
    /// <summary>
    /// Gives a renderer that uses AGES/Subsurface Lit a subsurface profile. The
    /// profile is registered with the library, which assigns the index the shader writes.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // the library outlives Play sessions
    [AddComponentMenu("AGES/Screen Space Lighting/Subsurface")]
    [ExecuteAlways, RequireComponent(typeof(Renderer)), DisallowMultipleComponent]
    [UnityEngine.Icon("Packages/com.twest.ages.sslight/Editor/Icons/AgesSslightComponent.png")]
    public sealed unsafe class AgesSubsurface : MonoBehaviour
    {
        [Tooltip("Subsurface profile that defines how light scatters in this renderer.")]
        public AgesSubsurfaceProfile profile;
        [Range(0f, 1f)] public float strength = 1f;

        // One library profile per asset, shared by every renderer that uses it.
        sealed class Registered { public AgesSslightProfile handle; public int users; }
        static readonly Dictionary<AgesSubsurfaceProfile, Registered> s_Profiles =
            new Dictionary<AgesSubsurfaceProfile, Registered>();

        AgesSubsurfaceProfile _used;

        void OnEnable() => Apply();
        void OnValidate() { if (isActiveAndEnabled) Apply(); }
        void OnDisable() => Release();

        void Release()
        {
            if (ReferenceEquals(_used, null)) return;
            var handle = AgesScreenSpaceSystem.Handle;
            if (s_Profiles.TryGetValue(_used, out var entry) && --entry.users == 0)
            {
                if (handle.IsAttached) handle.Api.profile_destroy(handle.Context, entry.handle);
                s_Profiles.Remove(_used);
            }
            _used = null;
        }

        public void Apply()
        {
            if (!ReferenceEquals(_used, null) && !ReferenceEquals(_used, profile)) Release();
            if (profile == null || !AgesScreenSpaceSystem.TryOpen()) return;
            var handle = AgesScreenSpaceSystem.Handle;
            var desc = profile.ToDesc();
            if (!s_Profiles.TryGetValue(profile, out var entry))
            {
                AgesSslightProfile created;
                AgesCore.Check(handle.Api.profile_create(handle.Context, &desc, &created), "profile_create");
                s_Profiles[profile] = entry = new Registered { handle = created };
            }
            else AgesCore.Check(handle.Api.profile_update(handle.Context, entry.handle, &desc), "profile_update");
            if (ReferenceEquals(_used, null))
            {
                _used = profile;
                entry.users++;
            }
            uint index;
            AgesCore.Check(handle.Api.profile_index(handle.Context, entry.handle, &index), "profile_index");
            var block = new MaterialPropertyBlock();
            var renderer = GetComponent<Renderer>();
            renderer.GetPropertyBlock(block);
            block.SetFloat("_AgesSssProfile", index / 255f);
            block.SetFloat("_AgesSssStrength", strength);
            renderer.SetPropertyBlock(block);
        }
    }
}
