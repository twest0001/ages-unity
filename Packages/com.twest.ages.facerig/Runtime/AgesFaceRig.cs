// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Facerig
{
    /// <summary>
    /// One face: a rig asset bound by name to bones, blend shapes and material
    /// properties of this object. Controls come from script or from the serialized
    /// `controls` array, which animation clips can drive.
    /// </summary>
    [AddComponentMenu("AGES/Face Rig/Face Rig")]
    [HelpURL("Packages/com.twest.ages.facerig/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.facerig/Editor/Icons/AgesFaceRig.png")]
    public sealed unsafe class AgesFaceRig : MonoBehaviour
    {
        public enum ApplyMode
        {
            /// <summary>The bind pose captured from the scene, plus the rig's deltas.</summary>
            OnBindPose,
            /// <summary>The rig's own neutral pose, plus the deltas.</summary>
            Absolute,
        }

        public enum ControlKind { Raw, Gui }

        [Serializable]
        public struct JointBinding
        {
            [Tooltip("null: not bound")]
            public Transform target; // null: not bound
            [Tooltip("Local position the rig drives the bone to, in meters.")]
            public Vector3 position;
            [Tooltip("Local rotation the rig drives the bone to.")]
            public Quaternion rotation;
            [Tooltip("Local scale the rig drives the bone to.")]
            public Vector3 scale;
        }

        [Serializable]
        public struct ShapeBinding
        {
            [Tooltip("Index of the rig's blend shape channel that drives this shape.")]
            public int channel;
            [Tooltip("Skinned mesh renderer whose blend shape is driven.")]
            public SkinnedMeshRenderer renderer;
            [Tooltip("Index of the blend shape on the renderer.")]
            public int shape;
        }

        [Serializable]
        public struct MapBinding
        {
            [Tooltip("Index of the rig's animation map that drives this property.")]
            public int map;
            [Tooltip("Renderer whose material property is driven.")]
            public Renderer renderer;
            [Tooltip("Name of the material property that receives the map value.")]
            public string property;
        }

        [Tooltip("Face rig asset that defines the controls, bones, and blend shapes.")]
        public FaceRigAsset rig;
        [Tooltip("Root of the skeleton that the rig's bone names are looked up under.")]
        public Transform skeletonRoot;
        [Tooltip("Skinned mesh renderers whose blend shapes the rig can drive.")]
        public SkinnedMeshRenderer[] renderers = Array.Empty<SkinnedMeshRenderer>();
        [Min(0)] public int lod;
        [Tooltip("Whether bone offsets are added to the bind pose captured from the scene or to the rig's own neutral pose.")]
        public ApplyMode applyMode = ApplyMode.OnBindPose;
        [Tooltip("Whether the controls array holds raw controls or the higher-level GUI controls.")]
        public ControlKind controlKind = ControlKind.Raw;
        [Tooltip("Control values the rig reads each frame; animation clips can drive them.")]
        public float[] controls = Array.Empty<float>();
        [Tooltip("Bones the rig drives, in the order of the asset's joint names.")]
        public JointBinding[] joints = Array.Empty<JointBinding>();
        [Tooltip("Blend shapes the rig drives, one entry per blend shape channel.")]
        public ShapeBinding[] shapes = Array.Empty<ShapeBinding>();
        [Tooltip("Material properties the rig drives, one entry per animation map.")]
        public MapBinding[] maps = Array.Empty<MapBinding>();

        AgesFacerigInstance _instance;
        int _epoch;
        ulong _rigId;
        AgesFacerigRigInfo _info;
        JointBinding[] _base;
        ApplyMode _mode;
        MaterialPropertyBlock _block;
        uint[] _curveIds;
        FaceRigAsset _curveRig;
        bool _posed; // the bones may be away from the bind pose

        public AgesFacerigInstance Instance => _instance;
        public AgesFacerigRigInfo Info => _info;
        /// <summary>What the joint deltas are added to, per the apply mode. Valid while an instance exists.</summary>
        public JointBinding[] BasePose => _base;

        public string[] ControlNames => rig == null ? Array.Empty<string>() : controlKind == ControlKind.Gui ? rig.guiNames : rig.rawNames;

        void OnEnable()
        {
            if (Application.isPlaying) FaceRigSystem.Add(this);
        }

        void OnDisable()
        {
            FaceRigSystem.Remove(this);
            Release();
        }

        public void SetControl(ControlKind kind, int index, float value)
        {
            Resize(kind);
            if (index < 0 || index >= controls.Length) throw new ArgumentOutOfRangeException(nameof(index));
            controls[index] = float.IsFinite(value) ? value : 0f;
        }

        public void SetRaw(string control, float value) => SetControl(ControlKind.Raw, IndexOf(rig.rawNames, control), value);
        public void SetGui(string control, float value) => SetControl(ControlKind.Gui, IndexOf(rig.guiNames, control), value);

        static int IndexOf(string[] names, string name)
        {
            int i = Array.IndexOf(names, name);
            if (i < 0) throw new ArgumentException($"the rig has no control named {name}");
            return i;
        }

        public void Resize(ControlKind kind)
        {
            if (rig == null) return;
            int n = kind == ControlKind.Gui ? rig.guiNames.Length : rig.rawNames.Length;
            if (kind == controlKind && controls.Length == n) return;
            controlKind = kind;
            controls = new float[n];
        }

        /// <summary>
        /// Writes curve values into the raw controls whose AgesCore.NameId matches
        /// (an animation curve output); other curves are ignored. Call it before LateUpdate.
        /// </summary>
        public void ApplyCurves(uint[] nameIds, float[] values)
        {
            if (rig == null || nameIds == null || values == null) return;
            Resize(ControlKind.Raw);
            if (_curveIds == null || _curveIds.Length != rig.rawNames.Length || _curveRig != rig)
            {
                _curveRig = rig;
                _curveIds = new uint[rig.rawNames.Length];
                for (int c = 0; c < _curveIds.Length; c++) _curveIds[c] = AgesCore.NameId(rig.rawNames[c]);
            }
            int n = Math.Min(nameIds.Length, values.Length);
            for (int i = 0; i < n; i++)
            {
                int control = Array.IndexOf(_curveIds, nameIds[i]);
                if (control >= 0) SetControl(ControlKind.Raw, control, values[i]);
            }
        }

        /// <summary>Binds bones, blend shapes and map properties by name and captures the bind pose.</summary>
        public void AutoBind()
        {
            if (rig == null) return;
            if (_posed) RestoreBindPose(); // never capture a posed face as its bind pose
            Release();
            var root = skeletonRoot != null ? skeletonRoot : transform;
            var bones = new Dictionary<string, Transform>();
            foreach (var t in root.GetComponentsInChildren<Transform>(true))
                if (!bones.ContainsKey(t.name)) bones.Add(t.name, t);
            if (renderers == null || renderers.Length == 0) renderers = GetComponentsInChildren<SkinnedMeshRenderer>(true);

            joints = new JointBinding[rig.jointNames.Length];
            for (int j = 0; j < joints.Length; j++)
            {
                if (!bones.TryGetValue(rig.jointNames[j], out var t)) continue;
                joints[j] = new JointBinding { target = t, position = t.localPosition, rotation = t.localRotation, scale = t.localScale };
            }
            var boundShapes = new List<ShapeBinding>();
            var boundMaps = new List<MapBinding>();
            foreach (var r in renderers)
            {
                if (r == null) continue;
                var mesh = r.sharedMesh;
                if (mesh != null && mesh.blendShapeCount > 0)
                {
                    var byName = ShapeNames(mesh);
                    for (int c = 0; c < rig.blendShapeNames.Length; c++)
                        if (byName.TryGetValue(rig.blendShapeNames[c], out int index))
                            boundShapes.Add(new ShapeBinding { channel = c, renderer = r, shape = index });
                }
                var material = r.sharedMaterial;
                if (material != null)
                    for (int m = 0; m < rig.animMapNames.Length; m++)
                    {
                        string property = MapProperty(material, rig.animMapNames[m]);
                        if (property != null) boundMaps.Add(new MapBinding { map = m, renderer = r, property = property });
                    }
            }
            shapes = boundShapes.ToArray();
            maps = boundMaps.ToArray();
            if (controls.Length != ControlNames.Length) controls = new float[ControlNames.Length];
        }

        /// <summary>
        /// A mesh's blend shapes by channel name. A shape matches by its full name, or
        /// by what follows a "__" (the "mesh__channel" names of exported faces) or a "."
        /// (names some exporters prefix with the shape group).
        /// </summary>
        public static Dictionary<string, int> ShapeNames(Mesh mesh)
        {
            var byName = new Dictionary<string, int>();
            for (int i = 0; i < mesh.blendShapeCount; i++)
            {
                string name = mesh.GetBlendShapeName(i);
                byName[name] = i; // a full name wins over a suffix
            }
            // Channel names may hold "__" or "." themselves, so every split point is a
            // candidate, the longest suffix first.
            for (int i = 0; i < mesh.blendShapeCount; i++)
            {
                string name = mesh.GetBlendShapeName(i);
                for (int at = 0; at < name.Length - 1; at++)
                {
                    int cut = name[at] == '.' ? at + 1 : name[at] == '_' && name[at + 1] == '_' ? at + 2 : -1;
                    if (cut > 0 && cut < name.Length) byName.TryAdd(name.Substring(cut), i);
                }
            }
            return byName;
        }

        /// <summary>
        /// The material property that takes an animated map's weight, or null. Tries the
        /// map name, the part after its last "." (map names are "texture.mask"), and both
        /// with a leading underscore.
        /// </summary>
        public static string MapProperty(Material material, string map)
        {
            if (string.IsNullOrEmpty(map)) return null;
            string tail = map.Substring(map.LastIndexOf('.') + 1);
            foreach (var candidate in new[] { map, tail, "_" + map, "_" + tail })
                if (candidate.Length > 0 && candidate.IndexOf('.') < 0 && material.HasProperty(candidate)) return candidate;
            return material.HasProperty(map) ? map : null;
        }

        /// <summary>Creates the native instance if needed. False without a cooked rig.</summary>
        public bool Prepare()
        {
            if (rig == null || !rig.IsCooked) return false;
            var handle = AgesFacerigLibrary.Handle;
            ulong id = rig.Register();
            if (_instance.id != 0 && _epoch == AgesFacerigLibrary.Epoch && _rigId == id && _mode == applyMode) return true;
            Release();
            _info = AgesFacerigLibrary.Info(id);
            var desc = new AgesFacerigInstanceDesc
            {
                size = (uint)sizeof(AgesFacerigInstanceDesc),
                version = AgesFacerigH.AGES_FACERIG_INSTANCE_DESC_VERSION,
                rig = id,
                lod = (uint)Mathf.Clamp(lod, 0, (int)_info.lod_count - 1),
            };
            AgesFacerigInstance created;
            handle.Complete();
            AgesCore.Check(handle.Api.instance_create(handle.Context, &desc, &created), "face rig instance_create");
            _instance = created;
            _epoch = AgesFacerigLibrary.Epoch;
            _rigId = id;
            _mode = applyMode;
            _base = new JointBinding[_info.joint_count];
            var neutral = applyMode == ApplyMode.Absolute ? AgesFacerigLibrary.Neutral(id, _info.joint_count) : null;
            for (int j = 0; j < _base.Length && j < joints.Length; j++)
            {
                _base[j] = joints[j];
                if (neutral == null) continue;
                var n = neutral[j];
                _base[j].position = new Vector3(n.pos.x, n.pos.y, n.pos.z);
                _base[j].rotation = new Quaternion(n.rot.x, n.rot.y, n.rot.z, n.rot.w);
                _base[j].scale = new Vector3(n.scale.x, n.scale.y, n.scale.z);
            }
            return true;
        }

        public void Release()
        {
            if (_instance.id != 0 && _epoch == AgesFacerigLibrary.Epoch)
            {
                var handle = AgesFacerigLibrary.Handle;
                handle.Complete();
                handle.Api.instance_destroy(handle.Context, _instance);
            }
            _instance = default;
        }

        /// <summary>Sends LOD and controls to the library. Main thread, no allocation.</summary>
        internal void PushControls()
        {
            ref var api = ref AgesFacerigLibrary.Handle.Api;
            var ctx = AgesFacerigLibrary.Handle.Context;
            api.instance_set_lod(ctx, _instance, (uint)Mathf.Clamp(lod, 0, (int)_info.lod_count - 1));
            uint count = controlKind == ControlKind.Gui ? _info.gui_count : _info.raw_count;
            if (controls.Length != count) return;
            for (int i = 0; i < controls.Length; i++)
                if (!float.IsFinite(controls[i])) return; // an animated NaN keeps the last values
            int kind = controlKind == ControlKind.Gui ? AgesFacerigH.AGES_FACERIG_KIND_GUI_CONTROL : AgesFacerigH.AGES_FACERIG_KIND_RAW_CONTROL;
            fixed (float* values = controls)
                api.instance_set_controls(ctx, _instance, kind, null, values, count);
        }

        internal void ApplyWeights(float* blend, float* map)
        {
            _posed = true;
            foreach (var s in shapes)
                if (s.renderer != null && s.channel < _info.blend_shape_count)
                    s.renderer.SetBlendShapeWeight(s.shape, blend[s.channel] * 100f);
            if (maps.Length == 0) return;
            _block ??= new MaterialPropertyBlock();
            foreach (var m in maps)
            {
                if (m.renderer == null || m.map >= _info.anim_map_count) continue;
                m.renderer.GetPropertyBlock(_block);
                _block.SetFloat(m.property, map[m.map]);
                m.renderer.SetPropertyBlock(_block);
            }
        }

        /// <summary>Puts the captured bind pose back and zeroes bound weights (ends a preview).</summary>
        public void RestoreBindPose()
        {
            _posed = false;
            foreach (var j in joints)
            {
                if (j.target == null) continue;
                j.target.localPosition = j.position;
                j.target.localRotation = j.rotation;
                j.target.localScale = j.scale;
            }
            foreach (var s in shapes)
                if (s.renderer != null) s.renderer.SetBlendShapeWeight(s.shape, 0f);
            foreach (var m in maps)
                if (m.renderer != null) m.renderer.SetPropertyBlock(null);
        }
    }
}
