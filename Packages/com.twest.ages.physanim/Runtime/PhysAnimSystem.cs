// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Physics;
using Unity.Burst;
using Unity.Collections;
using Unity.Collections.LowLevel.Unsafe;
using UnityEngine;

namespace Ages.PhysAnim
{
    /// <summary>What Burst jobs read to call ages_physanim.</summary>
    public static class PhysAnimShared
    {
        class Key { }
        public static readonly SharedStatic<ApiSlot<AgesPhysanimApi>> Slot =
            SharedStatic<ApiSlot<AgesPhysanimApi>>.GetOrCreate<Key>();
    }

    internal static class PhysAnimConvert
    {
        public static AgesVec3 ToNative(this Vector3 v) => new AgesVec3 { x = v.x, y = v.y, z = v.z };
        public static Vector3 FromNative(this AgesVec3 v) => new Vector3(v.x, v.y, v.z);
        public static AgesQuat ToNative(this Quaternion q) => new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w };
        public static Quaternion FromNative(this AgesQuat q) => new Quaternion(q.x, q.y, q.z, q.w);

        public static AgesTransform Native(Vector3 position, Quaternion rotation)
        {
            var t = default(AgesTransform);
            t.pos = position.ToNative();
            t.rot = rotation.ToNative();
            t.scale = Vector3.one.ToNative();
            return t;
        }
    }

    /// <summary>
    /// The physanim system: its handle and the ragdoll assets registered with the
    /// library. Assets are not in the state blob, so they are registered again under
    /// the same ids into every new image (hot-swap).
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class PhysAnimSystem
    {
        public const string Name = "physanim";
        public const string Package = "com.twest.ages.physanim";

        static SystemHandle<AgesPhysanimApi> s_Handle;
        static readonly Dictionary<ulong, byte[]> s_Assets = new Dictionary<ulong, byte[]>();

        public static SystemHandle<AgesPhysanimApi> Handle
        {
            get
            {
                if (s_Handle == null)
                {
                    s_Handle = new SystemHandle<AgesPhysanimApi>(Name, Package, AgesPhysanimH.AGES_PHYSANIM_API_MAJOR,
                                                                 PhysAnimShared.Slot);
                    s_Handle.Closed += s_Assets.Clear;
                    HotSwap.Add(new Participant());
                }
                return s_Handle;
            }
        }

        public static void* Context => Handle.Context;
        public static ref AgesPhysanimApi Api => ref Handle.Api;

        public static void Open() => Handle.Open();

        /// <summary>Registers a cooked ragdoll under its id, once.</summary>
        public static void Ensure(AgesRagdollAsset asset)
        {
            if (!asset.IsCooked) throw new System.InvalidOperationException($"{asset.name} is not cooked: {asset.CookError}");
            Open();
            if (s_Assets.TryGetValue(asset.Id, out var have) && ReferenceEquals(have, asset.Blob)) return;
            if (have != null && Api.asset_unregister(Context, asset.Id) < 0)
                return; // in use: the recooked blob takes effect once its instances are gone
            var blob = asset.Blob;
            fixed (byte* p = blob)
            {
                int r = Api.asset_register(Context, asset.Id, p, (ulong)blob.Length, 0);
                // Already there after a script reload (the library outlives managed
                // statics), maybe from an older cook: replace it unless it is in use.
                if (r == AgesAbiH.AGES_ERR_STATE && Api.asset_unregister(Context, asset.Id) >= 0)
                    r = Api.asset_register(Context, asset.Id, p, (ulong)blob.Length, 0);
                if (r != AgesAbiH.AGES_ERR_STATE) AgesCore.Check(r, $"asset_register({asset.name})");
            }
            s_Assets[asset.Id] = blob;
        }

        sealed class Participant : IHotSwapParticipant
        {
            public string SystemName => Name;

            public bool ReRegisterAssets(void* ctx, void* api)
            {
                var table = (AgesPhysanimApi*)api;
                foreach (var kv in s_Assets)
                    fixed (byte* p = kv.Value)
                    {
                        int r = table->asset_register(ctx, kv.Key, p, (ulong)kv.Value.Length, 0);
                        if (r < 0)
                        {
                            Debug.LogError($"[ages:physanim] the new library rejected ragdoll {kv.Key:x16}: {AgesCore.ResultName(r)}");
                            return false;
                        }
                    }
                return true;
            }

            public void OnSwapped(in AgesSwapReport report) { }
        }
    }
}
