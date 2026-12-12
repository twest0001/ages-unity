// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;

namespace Ages.Texgraph
{
    /// <summary>One pin of a node type, as the library reports it.</summary>
    public sealed class TextureGraphPin
    {
        public string Key, Display;
        public int Type, PinClass;
        public uint EnumId, Flags;
        public UnityEngine.Vector4 Default;
        public float Min, Max;
    }

    /// <summary>One node type. Pins are inputs, then parameters, in binding order.</summary>
    public sealed class TextureGraphOp
    {
        public string Name, Display, Category, Kernel;
        public uint KindId, Version, Flags;
        public int InputCount, ChannelsRule;
        public TextureGraphPin[] Pins;

        public int IndexOf(string key)
        {
            for (int i = 0; i < Pins.Length; i++)
                if (Pins[i].Key == key) return i;
            return -1;
        }
    }

    /// <summary>The node catalogue of the loaded library. Strings are copied, so it survives a hot swap.</summary>
    public static unsafe class TextureGraphCatalogue
    {
        public static Dictionary<string, TextureGraphOp> Load()
        {
            var handle = TextureGraphSystem.Open();
            ref var api = ref handle.Api;
            uint count = 0;
            TextureGraphSystem.Check(api.op_count(handle.Context, &count), "texgraph op_count");
            var ops = new Dictionary<string, TextureGraphOp>();
            for (uint i = 0; i < count; i++)
            {
                var info = new AgesTgOpInfo { size = (uint)sizeof(AgesTgOpInfo), version = AgesTexgraphH.AGES_TG_OP_INFO_VERSION };
                TextureGraphSystem.Check(api.op_info(handle.Context, i, &info), "texgraph op_info");
                var op = new TextureGraphOp
                {
                    Name = Str(info.name), Display = Str(info.display_name), Category = Str(info.category),
                    Kernel = Str(info.kernel_name), KindId = info.kind_id, Version = info.op_version, Flags = info.flags,
                    InputCount = (int)info.input_count, ChannelsRule = info.channels_rule,
                    Pins = new TextureGraphPin[info.input_count + info.param_count],
                };
                for (uint p = 0; p < op.Pins.Length; p++)
                {
                    var pin = new AgesTgPinInfo { size = (uint)sizeof(AgesTgPinInfo), version = AgesTexgraphH.AGES_TG_PIN_INFO_VERSION };
                    TextureGraphSystem.Check(api.op_pin(handle.Context, i, p, &pin), "texgraph op_pin");
                    op.Pins[p] = new TextureGraphPin
                    {
                        Key = Str(pin.name), Display = Str(pin.display_name), Type = pin.type, PinClass = pin.pin_class,
                        EnumId = pin.enum_id, Flags = pin.flags, Min = pin.min_value, Max = pin.max_value,
                        Default = new UnityEngine.Vector4(pin.def_value[0], pin.def_value[1], pin.def_value[2], pin.def_value[3]),
                    };
                }
                ops[op.Name] = op;
            }
            return ops;
        }

        /// <summary>The entries of a library enum (value, key, display name), in the library's order.</summary>
        public static List<(int value, string key, string display)> EnumEntries(uint enumId)
        {
            var handle = TextureGraphSystem.Open();
            ref var api = ref handle.Api;
            uint total = 0;
            TextureGraphSystem.Check(api.enum_entries(handle.Context, enumId, 0, 0, null, &total), "texgraph enum_entries");
            var result = new List<(int, string, string)>();
            if (total == 0) return result;
            var entries = new AgesTgEnumEntry[total];
            fixed (AgesTgEnumEntry* e = entries)
                TextureGraphSystem.Check(api.enum_entries(handle.Context, enumId, 0, total, e, &total), "texgraph enum_entries");
            for (int i = 0; i < total && i < entries.Length; i++)
                result.Add((entries[i].value, Str(entries[i].name), Str(entries[i].display_name)));
            return result;
        }

        static string Str(byte* p) => p == null ? "" : AgesCore.FromUtf8(p);
    }
}
