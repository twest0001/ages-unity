// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Unity.Burst;
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>What Burst jobs read to call ages_envq.</summary>
    public static class EnvqShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesEnvqApi>> Slot = SharedStatic<ApiSlot<AgesEnvqApi>>.GetOrCreate<Key>();
    }

    /// <summary>
    /// The envq system: its handle and the query templates registered with the
    /// library. Templates are host assets: they are not in the state blob, so
    /// they are registered again into every new image under the same ids.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // outlives Play sessions, as the loaded libraries do
    public static unsafe class Envq
    {
        public const string Name = "envq";

        static SystemHandle<AgesEnvqApi> s_Handle;
        static readonly Dictionary<ulong, (AgesEnvQuery asset, CookedTemplate cooked)> s_Live =
            new Dictionary<ulong, (AgesEnvQuery, CookedTemplate)>();

        public static SystemHandle<AgesEnvqApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesEnvqApi>(Name, "com.twest.ages.envq", AgesEnvqH.AGES_ENVQ_API_MAJOR, EnvqShared.Slot);
                    s_Handle.Closed += s_Live.Clear;
                    HotSwap.Add(new Templates());
                }
                return s_Handle;
            }
        }

#if UNITY_EDITOR
        // After a script reload the library is still loaded: find it again before
        // anything (a queued swap included) touches it. Never opens or initialises.
        [UnityEditor.InitializeOnLoadMethod]
        static void ReattachAfterReload()
        {
            var handle = Handle;
            if (AgesHost.WasInitialized) handle.TryAttach();
        }
#endif

        /// <summary>Attach to the loaded library, or load it (from `path` if given).</summary>
        public static SystemHandle<AgesEnvqApi> Open(string path = null)
        {
            Handle.Open(path);
            return Handle;
        }

        public static AgesVec3 Vec(Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 Vec(AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static AgesQuat Quat(Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        public static Quaternion Quat(AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);

        /// <summary>
        /// Cooks the asset and registers it under its id, once per loaded image.
        /// Replacing a template aborts the queries running it, so an unchanged
        /// asset is not sent again.
        /// </summary>
        public static CookedTemplate Register(AgesEnvQuery asset)
        {
            ulong id = asset.TemplateId;
            if (s_Live.TryGetValue(id, out var live) && live.asset == asset && live.cooked != null && !asset.Dirty)
                return live.cooked;
            var cooked = asset.Cook();
            Handle.Complete();
            AgesCore.Check(cooked.Register(Handle.Context, ref Handle.Api, id), $"template_register({asset.name})");
            asset.Dirty = false;
            s_Live[id] = (asset, cooked);
            return cooked;
        }

        sealed class Templates : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                AgesEnvqApi table = *(AgesEnvqApi*)api;
                // Every loaded query asset: this also covers a script reload, which empties s_Live.
                foreach (var asset in Resources.FindObjectsOfTypeAll<AgesEnvQuery>())
                {
                    if (!asset.HasOptions) continue;
                    int r = asset.Cook().Register(ctx, ref table, asset.TemplateId);
                    if (r < 0)
                        Debug.LogWarning($"[ages] envq query {asset.name} did not register into the new image: {AgesCore.ResultName(r)}");
                }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
