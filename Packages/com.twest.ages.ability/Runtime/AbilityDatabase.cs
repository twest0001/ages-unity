// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>
    /// The assets a world registers. Referenced assets are collected from these, so
    /// listing abilities and schemas is usually enough.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Abilities/Ability Database")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/AbilityDatabase.png")]
    [Ages.EditorKit.AgesDefaultAsset("Ability")]
    public sealed class AbilityDatabase : ScriptableObject
    {
        public TagRegistry tags;
        public CueLibrary cues;
        public List<AbilityAsset> assets = new List<AbilityAsset>();
    }
}
