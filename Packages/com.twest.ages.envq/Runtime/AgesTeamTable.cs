// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Envq
{
    public enum AgesAttitude { Friendly = 0, Neutral = 1, Hostile = 2 }

    /// <summary>
    /// Team names and attitude overrides. Without an override the same team is
    /// friendly and any other is hostile; team 255 (no team) is hostile to all.
    /// </summary>
    [CreateAssetMenu(menuName = "AGES/Environment Queries/Team Table", fileName = "Teams")]
    [Icon("Packages/com.twest.ages.envq/Editor/Icons/Perception.png")]
    [Ages.EditorKit.AgesDefaultAsset("Environment Query")]
    public sealed class AgesTeamTable : ScriptableObject
    {
        [Serializable]
        public struct Override
        {
            [Tooltip("Team whose view of another team is being set.")]
            [Range(0, 254)] public int team;
            [Tooltip("Team being judged by the first team.")]
            [Range(0, 254)] public int regards;
            [Tooltip("How the first team regards the second: friendly, neutral or hostile.")]
            public AgesAttitude attitude;
        }

        [Tooltip("Names by team number, for the editor tools.")] public List<string> teamNames = new List<string>();
        [Tooltip("One way: how Team regards Regards.")] public List<Override> overrides = new List<Override>();

        public string NameOf(int team) =>
            team >= 0 && team < teamNames.Count && !string.IsNullOrEmpty(teamNames[team]) ? teamNames[team]
            : team == 255 ? "none" : team.ToString();
    }
}
