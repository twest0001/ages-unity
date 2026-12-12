// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Materials
{
    /// <summary>The textures behind the library's texture ids.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class MaterialTextures
    {
        static readonly Dictionary<uint, Texture> s_ById = new Dictionary<uint, Texture>();
        static readonly Dictionary<Texture, uint> s_Ids = new Dictionary<Texture, uint>();
        static uint s_Next = 1;

        /// <summary>The id of a texture for this session; 0 for null.</summary>
        public static uint Add(Texture texture)
        {
            if (texture == null) return 0;
            if (s_Ids.TryGetValue(texture, out var id)) return id;
            id = s_Next++;
            s_Ids[texture] = id;
            s_ById[id] = texture;
            return id;
        }

        public static Texture Get(uint id) => s_ById.TryGetValue(id, out var t) ? t : null;
    }
}
