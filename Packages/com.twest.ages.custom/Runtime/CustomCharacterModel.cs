// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Custom
{
    [Serializable]
    public struct CustomOption
    {
        [Tooltip("Name of the option shown for the parameter.")]
        public string name;
        [Tooltip("Integer value the parameter takes when this option is chosen.")]
        public int value;
    }

    [Serializable]
    public struct CustomParameter
    {
        [Tooltip("Name of the parameter, used to set it from code.")]
        public string name;
        /// <summary>AGES_CUSTOM_PARAM_*.</summary>
        [Tooltip("Numeric code for the parameter type, as compiled by the importer.")]
        public int type;
        [Tooltip("Lowest and highest value the parameter can take.")]
        public float min, max;
        [Tooltip("Default value for integer, option, and bool parameters.")]
        public int defaultInt;
        [Tooltip("Default value for vector and color parameters.")]
        public Vector4 defaultVector;
        [Tooltip("Choices offered for an option parameter.")]
        public CustomOption[] options;
    }

    [Serializable]
    public struct CustomMaterialRef
    {
        [Tooltip("Identifier of the material slot in the compiled character.")]
        public long id;
        [Tooltip("Unity material used for this slot.")]
        public Material material;
    }

    /// <summary>A compiled character: what the importer of an .agchar graph produces.</summary>
    [UnityEngine.Icon("Packages/com.twest.ages.custom/Editor/Icons/AgesCustomAsset.png")]
    public sealed class CustomCharacterModel : ScriptableObject
    {
        [Tooltip("Compiled character data produced by the importer.")]
        [SerializeField] byte[] m_Data = Array.Empty<byte>();
        [Tooltip("Parameters of the character; filled in by the importer.")]
        [SerializeField] CustomParameter[] m_Parameters = Array.Empty<CustomParameter>();
        [Tooltip("Names of the character's states; filled in by the importer.")]
        [SerializeField] string[] m_States = Array.Empty<string>();
        [Tooltip("Materials the compiled character refers to.")]
        [SerializeField] CustomMaterialRef[] m_Materials = Array.Empty<CustomMaterialRef>();
        [Tooltip("Names the compiled character uses internally; filled in by the importer.")]
        [SerializeField] string[] m_Names = Array.Empty<string>();
        [Tooltip("Compiler messages from the last import.")]
        [SerializeField] string[] m_Messages = Array.Empty<string>();

        public byte[] Data => m_Data;
        public IReadOnlyList<CustomParameter> Parameters => m_Parameters;
        public IReadOnlyList<string> States => m_States;
        /// <summary>Compiler diagnostics from the last cook.</summary>
        public IReadOnlyList<string> Messages => m_Messages;
        public bool IsCooked => m_Data != null && m_Data.Length > 0;

        Dictionary<uint, string> m_NameById;

        /// <summary>The string a name id was made from (component, surface and material property names).</summary>
        public string NameOf(uint nameId)
        {
            if (m_NameById == null)
            {
                m_NameById = new Dictionary<uint, string>();
                foreach (string n in m_Names) m_NameById[AgesCore.NameId(n)] = n;
            }
            return m_NameById.TryGetValue(nameId, out string name) ? name : $"#{nameId:x8}";
        }

        public Material MaterialFor(ulong id)
        {
            foreach (var m in m_Materials)
                if ((ulong)m.id == id) return m.material;
            return null;
        }

        public int IndexOfParameter(string name)
        {
            for (int i = 0; i < m_Parameters.Length; i++)
                if (m_Parameters[i].name == name) return i;
            return -1;
        }

        /// <summary>Stores a cook's output. Call <see cref="ReadInfo"/> after it when the data is not empty.</summary>
        public void SetCooked(byte[] data, CustomMaterialRef[] materials, string[] names, string[] messages)
        {
            m_Data = data ?? Array.Empty<byte>();
            m_Materials = materials ?? Array.Empty<CustomMaterialRef>();
            m_Names = names ?? Array.Empty<string>();
            m_Messages = messages ?? Array.Empty<string>();
            m_Parameters = Array.Empty<CustomParameter>();
            m_States = Array.Empty<string>();
            m_NameById = null;
        }

        /// <summary>Reads the parameter and state lists back from the library.</summary>
        public unsafe void ReadInfo()
        {
            ulong id = CustomLibrary.Register(m_Data);
            var h = CustomLibrary.Handle;
            var info = new AgesCustomModelInfo
            {
                size = (uint)sizeof(AgesCustomModelInfo), version = AgesCustomH.AGES_CUSTOM_MODEL_INFO_VERSION,
            };
            AgesCore.Check(h.Api.model_info(h.Context, id, &info), "ages_custom model_info");

            m_Parameters = new CustomParameter[info.param_count];
            for (uint p = 0; p < info.param_count; p++)
            {
                var pi = new AgesCustomParamInfo
                {
                    size = (uint)sizeof(AgesCustomParamInfo), version = AgesCustomH.AGES_CUSTOM_PARAM_INFO_VERSION,
                };
                AgesCore.Check(h.Api.param_info(h.Context, id, p, &pi), "ages_custom param_info");
                var options = new CustomOption[pi.option_count];
                for (uint o = 0; o < pi.option_count; o++)
                {
                    AgesCustomOption option;
                    AgesCore.Check(h.Api.param_option(h.Context, id, p, o, &option), "ages_custom param_option");
                    options[o] = new CustomOption { name = AgesCore.FromUtf8(option.name, 64), value = option.value };
                }
                var d = pi.default_value;
                m_Parameters[p] = new CustomParameter
                {
                    name = AgesCore.FromUtf8(pi.name, 64), type = pi.type, min = pi.min_value, max = pi.max_value,
                    defaultInt = d.i, defaultVector = new Vector4(d.f[0], d.f[1], d.f[2], d.f[3]), options = options,
                };
            }

            m_States = new string[info.state_count];
            for (uint s = 0; s < info.state_count; s++)
            {
                var si = new AgesCustomStateInfo
                {
                    size = (uint)sizeof(AgesCustomStateInfo), version = AgesCustomH.AGES_CUSTOM_STATE_INFO_VERSION,
                };
                AgesCore.Check(h.Api.state_info(h.Context, id, s, &si), "ages_custom state_info");
                m_States[s] = AgesCore.FromUtf8(si.name, 64);
            }
        }
    }
}
