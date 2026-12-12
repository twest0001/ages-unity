// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Rigvm
{
    /// <summary>
    /// Runs a rig program on this character after animation. Bones are matched by
    /// name below this object; the skeleton root must be a direct child of it.
    /// </summary>
    [AddComponentMenu("AGES/Animation Core/Rig Graph")]
    [DisallowMultipleComponent]
    [UnityEngine.Icon("Packages/com.twest.ages.rigvm/Editor/Icons/AgesRigvmComponent.png")]
    public sealed unsafe class RigGraph : MonoBehaviour
    {
        [Tooltip("Rig program this component runs on the bones below this object.")]
        public RigGraphAsset graph;
        [Tooltip("Random seed for the rig program; the same seed gives the same random results.")]
        public uint seed = 1;

        internal AgesRigvmInstance Instance;
        internal Transform[] Bones;

        public bool IsRunning => Instance.id != 0;
        public AgesRigvmInstance Handle => Instance;

        void OnEnable()
        {
            if (graph == null || graph.hierarchy == null)
            {
                Debug.LogError($"{name}: assign a rig program with a hierarchy", this);
                return;
            }
            Bones = FindBones();
            CreateInstance();
            RigGraphSystem.Add(this);
        }

        void OnDisable()
        {
            if (Instance.id == 0) return;
            RigGraphSystem.Remove(this);
            var library = RigVmLibrary.Handle;
            library.Complete();
            library.Api.instance_destroy(library.Context, Instance);
            Instance = default;
        }

        Transform[] FindBones()
        {
            var all = GetComponentsInChildren<Transform>(true);
            var bones = new System.Collections.Generic.List<Transform>();
            foreach (var element in graph.hierarchy.elements)
            {
                if (element.kind != RigElementKind.Bone) continue;
                var bone = System.Array.Find(all, t => t.name == element.name);
                if (bone == null) throw new System.InvalidOperationException($"{name}: no child transform named {element.name}");
                bones.Add(bone);
            }
            return bones.ToArray();
        }

        void CreateInstance()
        {
            var desc = new AgesRigvmInstanceDesc
            {
                size = (uint)sizeof(AgesRigvmInstanceDesc),
                version = AgesRigvmH.AGES_RIGVM_INSTANCE_DESC_VERSION,
                program = RigVmLibrary.Register(graph.Program),
                hierarchy = RigVmLibrary.Register(graph.hierarchy.Cooked),
                seed = seed,
            };
            var library = RigVmLibrary.Handle;
            library.Complete();
            AgesRigvmInstance instance;
            AgesCore.Check(library.Api.instance_create(library.Context, &desc, &instance), "rigvm instance_create");
            Instance = instance;
        }

        public bool SetFloat(string variable, float value) =>
            SetVariable(variable, AgesRigvmH.AGES_RIGVM_TYPE_FLOAT, new Vector4(value, 0, 0, 0));

        public bool SetVector(string variable, Vector3 value) =>
            SetVariable(variable, AgesRigvmH.AGES_RIGVM_TYPE_VEC3, value);

        bool SetVariable(string variable, int type, Vector4 value)
        {
            if (Instance.id == 0) return false;
            var data = new AgesRigvmValue { inst = Instance, name_id = AgesCore.NameId(variable), type = type };
            var words = (float*)data.value;
            words[0] = value.x; words[1] = value.y; words[2] = value.z; words[3] = value.w;
            var library = RigVmLibrary.Handle;
            library.Complete();
            return library.Api.set_variables(library.Context, &data, 1) >= 0;
        }

        /// <summary>Sets a position control's value, in the control's own space (relative to its offset).</summary>
        public bool SetControlPosition(string control, Vector3 position)
        {
            if (Instance.id == 0) return false;
            var data = new AgesRigvmValue { inst = Instance, name_id = AgesCore.NameId(control), type = AgesRigvmH.AGES_RIGVM_TYPE_VEC3 };
            var words = (float*)data.value;
            words[0] = position.x; words[1] = position.y; words[2] = position.z;
            var library = RigVmLibrary.Handle;
            library.Complete();
            return library.Api.set_controls(library.Context, &data, 1) >= 0;
        }
    }
}
