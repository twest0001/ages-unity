// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;

namespace Ages.CharacterSetup.EditorTools
{
    /// <summary>The Hub's Set up button for this package: the ready-made hi-vis outfit asset.</summary>
    public sealed class CharacterSetupProvider : IAgesSystemSetup
    {
        public string Package => CharacterEditorUtil.Package;

        public IEnumerable<AgesSetupStep> Steps()
        {
            yield return new AgesSetupStep
            {
                Name = "Hi-vis crew outfit",
                Detail = "A hi-vis vest and hard hat outfit asset under the AGES generated-files folder, ready for an Outfit Swapper.",
                IsDone = () => AssetDatabase.FindAssets("t:CharacterOutfit", new[] { "Assets" }).Length > 0,
                Apply = () => CharacterEditorUtil.HiVisOutfit(),
            };
        }
    }
}
