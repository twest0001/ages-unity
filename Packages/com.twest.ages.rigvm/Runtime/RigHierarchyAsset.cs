// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Ages.Anim;
using UnityEngine;

namespace Ages.Rigvm
{
    public enum RigElementKind { Bone = 1, Null = 2, Control = 3, Curve = 4 }

    public enum RigControlType { None = 0, Bool = 1, Float = 2, Int = 3, Vector2 = 4, Position = 5, Scale = 6, Rotation = 7, Transform = 8 }

    [Serializable]
    public struct RigElement
    {
        [Tooltip("Element name that the rig program and bone names refer to.")]
        public string name;
        [Tooltip("Kind of element: bone, null, control or curve.")]
        public RigElementKind kind;
        [Tooltip("Index of an earlier element, or -1.")] public int parent;
        [Tooltip("Kind of value a control holds, such as float, vector, rotation or transform.")]
        public RigControlType controlType;
        [Tooltip("Local to the parent. A control's offset.")] public Vector3 position;
        [Tooltip("Rotation relative to the parent element.")]
        public Quaternion rotation;
        [Tooltip("Scale relative to the parent element; 1 keeps the size.")]
        public Vector3 scale;
        [Tooltip("Initial value of a control or curve: number in x, vector in xyz.")] public Vector4 value;
    }

    /// <summary>Bones, nulls, controls and curves of one rig. Cooked to the bytes the library reads.</summary>
    [CreateAssetMenu(menuName = "AGES/Rig Graph/Rig Hierarchy", fileName = "RigHierarchy")]
    [UnityEngine.Icon("Packages/com.twest.ages.rigvm/Editor/Icons/AgesRigvmAsset.png")]
    public sealed unsafe class RigHierarchyAsset : ScriptableObject
    {
        [Tooltip("Bones, nulls, controls and curves of the rig.")]
        public List<RigElement> elements = new List<RigElement>();
        [SerializeField, HideInInspector] byte[] cooked = Array.Empty<byte>();

        public byte[] Cooked => cooked;

        public void Cook()
        {
            // Nothing to cook: an empty hierarchy has no cooked form (the library rejects it).
            if (elements.Count == 0) { cooked = Array.Empty<byte>(); return; }
            var descs = new AgesRigvmElementDesc[elements.Count];
            var names = new List<GCHandle>();
            try
            {
                for (int i = 0; i < descs.Length; i++)
                {
                    var e = elements[i];
                    var name = GCHandle.Alloc(AgesCore.Utf8(e.name), GCHandleType.Pinned);
                    names.Add(name);
                    var local = ToAges(e.position, e.rotation, e.scale);
                    var value = ToAges(Vector3.zero, Quaternion.identity, Vector3.one);
                    var v = e.value;
                    switch (e.controlType)
                    {
                        case RigControlType.Scale: value.scale = new AgesVec3 { x = v.x, y = v.y, z = v.z }; break;
                        case RigControlType.Rotation:
                            if (v != Vector4.zero) value.rot = new AgesQuat { x = v.x, y = v.y, z = v.z, w = v.w }; // else identity
                            break;
                        case RigControlType.Transform: value = local; break;
                        default: value.pos = new AgesVec3 { x = v.x, y = v.y, z = v.z }; break;
                    }
                    descs[i] = new AgesRigvmElementDesc
                    {
                        name = (byte*)name.AddrOfPinnedObject(),
                        kind = (int)e.kind,
                        parent = e.parent,
                        control_type = e.kind == RigElementKind.Control ? (int)e.controlType : 0,
                        initial_local = local,
                        initial_value = value,
                    };
                }
                var library = RigVmLibrary.Handle;
                library.Complete();
                fixed (AgesRigvmElementDesc* first = descs)
                {
                    var desc = new AgesRigvmHierarchyDesc
                    {
                        size = (uint)sizeof(AgesRigvmHierarchyDesc),
                        version = AgesRigvmH.AGES_RIGVM_HIERARCHY_DESC_VERSION,
                        element_count = (uint)descs.Length,
                        elements = first,
                    };
                    var copy = desc;
                    cooked = AgesCook.Run("rigvm hierarchy_cook", writer =>
                    {
                        var d = copy;
                        return library.Api.hierarchy_cook(library.Context, &d, writer);
                    });
                }
            }
            finally
            {
                foreach (var h in names) h.Free();
            }
        }

        public static AgesTransform ToAges(Vector3 p, Quaternion q, Vector3 s)
        {
            // A default-constructed element has a zero quaternion: treat it as identity.
            if (q.x == 0 && q.y == 0 && q.z == 0 && q.w == 0) q = Quaternion.identity;
            return new AgesTransform
            {
                rot = new AgesQuat { x = q.x, y = q.y, z = q.z, w = q.w },
                pos = new AgesVec3 { x = p.x, y = p.y, z = p.z },
                scale = new AgesVec3 { x = s.x, y = s.y, z = s.z },
            };
        }
    }
}
