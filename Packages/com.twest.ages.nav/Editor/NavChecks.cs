// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Nav.Editor
{
    /// <summary>Validation shared by the inspectors and the Navigation window.</summary>
    static class NavChecks
    {
        public static IEnumerable<AgesIssue> World(NavWorld w)
        {
            if (w.agentType == null)
                yield return AgesIssue.Error("No agent type.", w).At("agentType")
                    .WithFix("Create one", () => AssignNewAgentType(w));
            if (w.data != null && !w.data.IsCooked)
                {
                var issue = AgesIssue.Warning("The NavData is empty; bake the surface.", w).At("data");
                var surface = Object.FindAnyObjectByType<NavSurface>();
                if (surface != null) issue.WithFix("Bake", () => NavBaking.Bake(surface));
                yield return issue;
            }
            if (w.data != null && w.data.agentType != null && w.data.agentType != w.agentType)
                yield return AgesIssue.Warning("The NavData was baked for another agent type: bake it again for this one, or use the data's agent type.", w).At("data")
                    .WithFix("Use the data's agent type", () => AgesUndo.Modify(w, "Set agent type", () => w.agentType = w.data.agentType));
        }

        public static IEnumerable<AgesIssue> Surface(NavSurface s)
        {
            if (s.world == null && s.GetComponentInParent<NavWorld>() == null && Object.FindAnyObjectByType<NavWorld>() == null)
                yield return AgesIssue.Error("No NavWorld in the scene.", s)
                    .WithFix("Add one here", () => Undo.AddComponent<NavWorld>(s.gameObject));
            if (s.collectFrom == NavCollectFrom.Children && s.source == NavGeometrySource.RenderMeshes &&
                s.GetComponentInChildren<MeshFilter>() == null)
                yield return AgesIssue.Warning("No meshes under this surface: add mesh objects below it, or change Collect From.", s).At("collectFrom");
        }

        public static IEnumerable<AgesIssue> Agent(NavAgent a)
        {
            if (a.applyMode == NavApplyMode.CharacterController && a.GetComponent<CharacterController>() == null)
                yield return AgesIssue.Error("Apply mode needs a CharacterController.", a)
                    .WithFix("Add it", () => Undo.AddComponent<CharacterController>(a.gameObject));
            if (a.applyMode == NavApplyMode.Rigidbody && a.GetComponent<Rigidbody>() == null)
                yield return AgesIssue.Error("Apply mode needs a Rigidbody.", a)
                    .WithFix("Add it", () => Undo.AddComponent<Rigidbody>(a.gameObject));
        }

        static void AssignNewAgentType(NavWorld w)
        {
            var type = ScriptableObject.CreateInstance<NavAgentType>();
            AssetDatabase.CreateAsset(type, Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Navigation"), "NavAgentType"));
            AgesUndo.Modify(w, "Assign agent type", () => w.agentType = type);
        }
    }
}
