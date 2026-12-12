// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>Values equal AGES_AB_CALC_*.</summary>
    public enum CalcPurpose
    {
        [InspectorName("Magnitude (a number)")] Magnitude = 0,
        [InspectorName("Execution (changes attributes)")] Execution = 1,
        [InspectorName("Can apply (yes or no)")] CanApply = 2,
        [InspectorName("Meta rule (consume a meta attribute)")] MetaRule = 3,
    }

    /// <summary>A formula (or a host method) the library runs for magnitudes, executions and rules.</summary>
    [CreateAssetMenu(menuName = "AGES/Abilities/Calc Formula")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/CalcFormula.png")]
    public sealed class CalcFormula : AbilityAsset
    {
        public CalcPurpose purpose;
        [TextArea(3, 12)]
        [Tooltip("e.g.  Source.Power * 2 - Target.Armor    or    Mod(Health, Add) = -Meta")]
        public string formula = "";
        [Tooltip("Name of a [NativeCalc] method. When set, the formula only lists what to capture.")]
        public string nativeName = "";
        [Tooltip("Curve tables the formula's Curve(\"Row\", x) reads.")]
        public List<CurveTable> curves = new List<CurveTable>();

        public override int Kind => AgesAbilityH.AGES_AB_ASSET_CALC;
        public bool IsNative => !string.IsNullOrEmpty(nativeName);

        /// <summary>The parsed formula, or null for a native calculation with no captures.</summary>
        public Formula Parse()
        {
            if (!IsNative) return Formula.Parse(formula, (int)purpose);
            return string.IsNullOrWhiteSpace(formula) ? null : Formula.Parse(formula, AgesAbilityCalcH.AGES_AB_CALC_MAGNITUDE);
        }

        public override void Dependencies(ICollection<AbilityAsset> into)
        {
            foreach (var c in curves)
                if (c != null) into.Add(c);
        }

        protected override unsafe byte[] CookBlob()
        {
            var parsed = Parse();
            var writer = new BlobWriter(sizeof(AgesAbCalcProgram));
            var program = new AgesAbCalcProgram { purpose = (int)purpose };
            if (parsed != null)
            {
                var compiled = parsed.Compile();
                program.captures = writer.Add(compiled.Captures);
                if (!IsNative)
                {
                    program.code = writer.Add(compiled.Code);
                    program.max_stack = compiled.MaxStack;
                }
            }
            if (IsNative) program.flags = AgesAbilityCalcH.AGES_AB_CALC_NATIVE;
            return writer.Finish(ref program, Kind, AgesAbilityCalcH.AGES_AB_CALC_VERSION, Id);
        }
    }
}
