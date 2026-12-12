// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Ability
{
    /// <summary>
    /// The assets a world registers. Referenced assets are collected from these, so
    /// listing abilities and schemas is usually enough.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Ability/Ability Database")]
    [Icon("Packages/com.twest.ages.ability/Editor/Icons/AbilityDatabase.png")]
    [Ages.EditorKit.AgesDefaultAsset("Ability")]
    public sealed class AbilityDatabase : ScriptableObject
    {
        [Tooltip("Tag registry that lists every gameplay tag the abilities use.")]
        public TagRegistry tags;
        [Tooltip("Cue library that maps cue tags to the handlers that play them.")]
        public CueLibrary cues;
        [Tooltip("All ability assets cooked into this database.")]
        public List<AbilityAsset> assets = new List<AbilityAsset>();
    }
}
