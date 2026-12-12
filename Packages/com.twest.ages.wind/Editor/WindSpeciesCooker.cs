// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;

namespace Ages.Wind.Editor
{
    /// <summary>Bakes a species' skeleton blob and the mesh its shader skins.</summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class WindSpeciesCooker
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        delegate int WriteFn(void* user, void* data, ulong size);
        static readonly WriteFn s_Write = Write;

        [AOT.MonoPInvokeCallback(typeof(WriteFn))]
        static int Write(void* user, void* data, ulong size)
        {
            try
            {
                var stream = (MemoryStream)GCHandle.FromIntPtr((IntPtr)user).Target;
                var chunk = new byte[checked((int)size)];
                if (chunk.Length > 0) Marshal.Copy((IntPtr)data, chunk, 0, chunk.Length);
                stream.Write(chunk, 0, chunk.Length);
                return AgesAbiH.AGES_OK;
            }
            catch (Exception e)
            {
                Debug.LogException(e);
                return AgesAbiH.AGES_ERR_IO;
            }
        }

        /// <summary>Hash of everything a cook reads: the settings and the source mesh asset.</summary>
        public static string SourceHash(WindSpecies species)
        {
            var settings = JsonUtility.ToJson(new HashInput
            {
                groups = species.groups, bones = species.grassBones, wood = species.woodDensity,
                leaf = species.leafArealDensity, tracks = species.maxActiveTracks,
            });
            string source = "";
            foreach (var asset in new UnityEngine.Object[] { species.skinnedPrefab, species.grassMesh })
            {
                string path = asset != null ? AssetDatabase.GetAssetPath(asset) : null;
                source += string.IsNullOrEmpty(path) ? "|" + (asset != null ? asset.name + ((asset as Mesh)?.vertexCount ?? 0) : "")
                    : "|" + path + AssetDatabase.GetAssetDependencyHash(path);
            }
            return Hash128.Compute(settings + source).ToString();
        }

        [Serializable]
        struct HashInput { public WindGroup[] groups; public int bones, tracks; public float wood, leaf; }

        /// <summary>True when the species has a source and its cook is missing or made from other inputs.</summary>
        public static bool IsStale(WindSpecies species) =>
            (species.skinnedPrefab != null || species.grassMesh != null) && (!species.IsCooked || species.sourceHash != SourceHash(species));

        public static bool Cook(WindSpecies species)
        {
            try
            {
                var rig = species.skinnedPrefab
                    ? WindRig.FromSkinnedPrefab(species.skinnedPrefab)
                    : WindRig.FromGrass(species.grassMesh, species.grassBones);
                var blob = Bake(species, rig);

                string path = AssetDatabase.GetAssetPath(species);
                ulong id = AssetId(species, path);
                Measure(blob, id, out int bones, out float radius);
                var mesh = RenderMesh(rig);

                WindWorld.Main?.Shutdown(); // species in a running world use the old blob
                if (!string.IsNullOrEmpty(path))
                {
                    if (species.renderMesh && AssetDatabase.GetAssetPath(species.renderMesh) == path)
                        UnityEngine.Object.DestroyImmediate(species.renderMesh, true);
                    AssetDatabase.AddObjectToAsset(mesh, species);
                }
                species.skeletonBlob = blob;
                species.renderMesh = mesh;
                species.assetId = id;
                species.sourceHash = SourceHash(species);
                species.boneCount = bones;
                species.boundsRadius = radius;
                species.cookStatus = $"Cooked: {bones} bones, {blob.Length} bytes";
                EditorUtility.SetDirty(species);
                AssetDatabase.SaveAssets();
                return true;
            }
            catch (Exception e)
            {
                species.cookStatus = "Failed: " + e.Message;
                EditorUtility.SetDirty(species);
                Debug.LogError($"[ages:wind] cook {species.name}: {e.Message}", species);
                return false;
            }
        }

        static ulong AssetId(WindSpecies species, string path)
        {
            string guid = string.IsNullOrEmpty(path) ? null : AssetDatabase.AssetPathToGUID(path);
            if (guid != null && guid.Length >= 16 &&
                ulong.TryParse(guid.Substring(0, 16), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out ulong id) && id != 0)
                return id;
            return species.assetId != 0 ? species.assetId : (ulong)Guid.NewGuid().GetHashCode() | 1ul;
        }

        internal static byte[] Bake(WindSpecies species, WindRig rig)
        {
            if (!WindSystem.TryGetBackend(out var b)) throw new InvalidOperationException(WindSystem.Error);
            if (species.groups == null || species.groups.Length == 0 || species.groups.Length > AgesWindH.AGES_WIND_MAX_GROUPS)
                throw new InvalidOperationException($"Between 1 and {AgesWindH.AGES_WIND_MAX_GROUPS} groups are needed.");

            var vertices = rig.source.vertices;
            var triangles = rig.Triangles();
            int boneCount = rig.parents.Length;

            var positions = new AgesVec3[vertices.Length];
            var dominant = new ushort[vertices.Length];
            for (int v = 0; v < vertices.Length; v++)
            {
                positions[v] = WindMath.ToNative(vertices[v]);
                int best = 0;
                for (int k = 1; k < 4; k++)
                    if (rig.vertexWeights[v][k] > rig.vertexWeights[v][best]) best = k;
                dominant[v] = (ushort)rig.vertexBones[v][best];
            }
            var binds = new AgesTransform[boneCount];
            var groups = new uint[boneCount];
            for (int i = 0; i < boneCount; i++)
            {
                binds[i] = WindMath.ToNative(rig.bonePositions[i], rig.boneRotations[i], Vector3.one);
                groups[i] = (uint)(species.skinnedPrefab ? GroupOf(species, rig.boneNames[i]) : species.groups.Length - 1);
            }
            var indices = Array.ConvertAll(triangles, t => (uint)t);

            AgesWindBakeInput input = default;
            input.size = (uint)sizeof(AgesWindBakeInput);
            input.version = AgesWindH.AGES_WIND_STRUCT_VERSION;
            AgesCore.Check(b.api.default_bake_input(b.ctx, &input), "default_bake_input");

            var stream = new MemoryStream();
            var pin = GCHandle.Alloc(stream);
            try
            {
                fixed (AgesVec3* p = positions)
                fixed (uint* ix = indices)
                fixed (ushort* vb = dominant)
                fixed (byte* tm = rig.triangleMaterials)
                fixed (int* parent = rig.parents)
                fixed (AgesTransform* bind = binds)
                fixed (uint* group = groups)
                {
                    input.positions = p;
                    input.indices = ix;
                    input.vertex_bone = vb;
                    input.triangle_material = tm;
                    input.bone_parent = parent;
                    input.bone_bind = bind;
                    input.bone_group = group;
                    input.vertex_count = (uint)positions.Length;
                    input.index_count = (uint)indices.Length;
                    input.bone_count = (uint)boneCount;
                    input.group_count = (uint)species.groups.Length;
                    input.density_kg_m3 = species.woodDensity;
                    input.leaf_areal_density_kg_m2 = species.leafArealDensity;
                    var writer = new AgesWriter
                    {
                        user = (void*)GCHandle.ToIntPtr(pin),
                        write = (delegate* unmanaged[Cdecl]<void*, void*, ulong, int>)Marshal.GetFunctionPointerForDelegate(s_Write),
                    };
                    AgesCore.Check(b.api.bake_skeleton(b.ctx, &input, &writer), "bake_skeleton");
                }
            }
            finally { pin.Free(); }
            return stream.ToArray();
        }

        static int GroupOf(WindSpecies species, string boneName)
        {
            for (int g = 0; g < species.groups.Length; g++)
            {
                string pattern = species.groups[g].boneNamePattern;
                if (string.IsNullOrEmpty(pattern) || boneName.IndexOf(pattern, StringComparison.OrdinalIgnoreCase) >= 0)
                    return g;
            }
            return species.groups.Length - 1;
        }

        // Bone count and bounds, read back through the library under a temporary id.
        static void Measure(byte[] blob, ulong assetId, out int bones, out float radius)
        {
            if (!WindSystem.TryGetBackend(out var b)) throw new InvalidOperationException(WindSystem.Error);
            ulong temporary = ~assetId;
            fixed (byte* p = blob) AgesCore.Check(b.api.asset_register(b.ctx, temporary, p, (ulong)blob.Length), "asset_register");
            var info = new AgesWindAssetInfo { size = (uint)sizeof(AgesWindAssetInfo), version = AgesWindH.AGES_WIND_STRUCT_VERSION };
            int r = b.api.asset_info(b.ctx, temporary, &info);
            b.api.asset_unregister(b.ctx, temporary);
            AgesCore.Check(r, "asset_info");
            bones = (int)info.bone_count;
            radius = info.bounds_radius_m;
        }

        internal static Mesh RenderMesh(WindRig rig)
        {
            var mesh = UnityEngine.Object.Instantiate(rig.source);
            mesh.name = rig.source.name + " (wind)";
            mesh.boneWeights = null;
            mesh.bindposes = null;
            mesh.SetUVs(3, rig.vertexBones);
            mesh.SetUVs(4, rig.vertexWeights);
            return mesh;
        }
    }

    [CustomEditor(typeof(WindSpecies))]
    sealed class WindSpeciesEditor : UnityEditor.Editor
    {
        public override void OnInspectorGUI()
        {
            DrawDefaultInspector();
            var species = (WindSpecies)target;
            EditorGUILayout.HelpBox(species.cookStatus, species.IsCooked ? MessageType.Info : MessageType.Warning);
            if (GUILayout.Button("Cook")) WindSpeciesCooker.Cook(species);
        }
    }
}
