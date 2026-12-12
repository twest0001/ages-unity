// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Custom
{
    [Serializable]
    public struct CustomOption
    {
        public string name;
        public int value;
    }

    [Serializable]
    public struct CustomParameter
    {
        public string name;
        /// <summary>AGES_CUSTOM_PARAM_*.</summary>
        public int type;
        public float min, max;
        public int defaultInt;
        public Vector4 defaultVector;
        public CustomOption[] options;
    }

    [Serializable]
    public struct CustomMaterialRef
    {
        public long id;
        public Material material;
    }

    /// <summary>A compiled character: what the importer of an .agchar graph produces.</summary>
    public sealed class CustomCharacterModel : ScriptableObject
    {
        [SerializeField] byte[] m_Data = Array.Empty<byte>();
        [SerializeField] CustomParameter[] m_Parameters = Array.Empty<CustomParameter>();
        [SerializeField] string[] m_States = Array.Empty<string>();
        [SerializeField] CustomMaterialRef[] m_Materials = Array.Empty<CustomMaterialRef>();
        [SerializeField] string[] m_Names = Array.Empty<string>();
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
