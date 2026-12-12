// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Linq;
using Ages.Anim;
using Ages.Anim.EditorTools;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Retarget.EditorTools
{
    [CustomEditor(typeof(AgesRig))]
    [CanEditMultipleObjects]
    public sealed class AgesRigEditor : CookedAssetEditor
    {
        readonly AgesRigGizmos _gizmos = new AgesRigGizmos();

        void OnEnable() => SceneView.duringSceneGui += DrawGizmos;
        void OnDisable() => SceneView.duringSceneGui -= DrawGizmos;

        void DrawGizmos(SceneView view)
        {
            if (Event.current.type == EventType.Repaint) _gizmos.Draw(target as AgesRig);
        }

        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("skeleton"));

            var model = new ObjectField("Show On")
            {
                objectType = typeof(Transform), allowSceneObjects = true, value = _gizmos.model,
                tooltip = "A character in the scene to draw the chains, goals and retarget root over in the Scene view.",
            };
            model.RegisterValueChangedCallback(e =>
            {
                _gizmos.model = e.newValue as Transform;
                SceneView.RepaintAll();
            });
            body.Add(model);

            var actions = new VisualElement();
            actions.AddToClassList("ages-row");
            actions.Add(new Button(FromHumanoid)
            {
                text = "Create From Humanoid Avatar",
                tooltip = "Replace chains, goals and solvers with the standard set for the skeleton's Humanoid avatar.",
            });
            body.Add(actions);

            body.Add(Field("retargetRoot"));
            body.Add(Field("chains"));
            body.Add(Field("goals"));
            body.Add(new ManagedReferenceList(serializedObject.FindProperty("solvers"), typeof(AgesIkSolver), "Solvers"));
            body.Add(Field("excludedBones"));
        }

        void FromHumanoid()
        {
            var rig = (AgesRig)target;
            AgesUndo.Record(rig, "Create Rig From Humanoid");
            try { AgesRigBuilder.FromHumanoid(rig); }
            catch (InvalidOperationException e)
            {
                Debug.LogWarning($"[ages] {rig.name}: {e.Message}", rig);
                return;
            }
            AgesUndo.Changed(rig);
            serializedObject.Update();
            Revalidate();
        }

        protected override IEnumerable<AgesIssue> Problems(AgesCookedAsset asset)
        {
            var rig = (AgesRig)asset;
            if (rig.skeleton == null)
            {
                yield return AgesIssue.Error("Set Skeleton: the rig's bones come from it.", rig);
                yield break;
            }
            if (rig.chains.Count == 0 && rig.goals.Count == 0)
                yield return AgesIssue.Warning("No chains or goals yet. Create them from a Humanoid avatar or add them by hand.", rig);
            foreach (var duplicate in rig.chains.GroupBy(c => c.name).Where(g => g.Count() > 1))
                yield return AgesIssue.Error($"Two chains are called '{duplicate.Key}': rename one of them.", rig);
            foreach (var duplicate in rig.goals.GroupBy(g => g.name).Where(g => g.Count() > 1))
                yield return AgesIssue.Error($"Two goals are called '{duplicate.Key}': rename one of them.", rig);
            if (string.IsNullOrEmpty(rig.retargetRoot))
                yield return AgesIssue.Info("No Retarget Root: set the pelvis before using this rig in a retargeter.", rig);
        }
    }

    [CustomEditor(typeof(AgesRetargeter))]
    [CanEditMultipleObjects]
    public sealed class AgesRetargeterEditor : CookedAssetEditor
    {
        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("sourceRig"));
            body.Add(Field("targetRig"));

            var actions = new VisualElement();
            actions.AddToClassList("ages-row");
            actions.Add(new Button(MapByName) { text = "Map Chains By Name", tooltip = "Fill the chain map from chains with the same names." });
            actions.Add(new Button(AddDefaults) { text = "Add Default Ops", tooltip = "Pelvis motion, FK chains, IK goals, run IK." });
            body.Add(actions);

            body.Add(Field("chainMap"));
            body.Add(new ManagedReferenceList(serializedObject.FindProperty("ops"), typeof(AgesRetargetOp), "Ops"));
            var poses = new AgesSection("Retarget Poses", "retargeter-poses", false);
            poses.Add(Field("sourcePoses"));
            poses.Add(Field("sourcePose"));
            poses.Add(Field("targetPoses"));
            poses.Add(Field("targetPose"));
            body.Add(poses);
        }

        void Change(string action, Action<AgesRetargeter> change)
        {
            var retargeter = (AgesRetargeter)target;
            AgesUndo.Record(retargeter, action);
            change(retargeter);
            AgesUndo.Changed(retargeter);
            serializedObject.Update();
            Revalidate();
        }

        void MapByName() => Change("Map Chains By Name", AgesRigCooker.MapChainsByName);

        void AddDefaults() => Change("Add Default Ops", r =>
        {
            if (r.ops.Count == 0) r.AddDefaultOps();
        });

        protected override IEnumerable<AgesIssue> Problems(AgesCookedAsset asset)
        {
            var r = (AgesRetargeter)asset;
            if (r.sourceRig == null || r.targetRig == null)
            {
                yield return AgesIssue.Error("Set Source Rig and Target Rig.", r);
                yield break;
            }
            foreach (var rig in new[] { r.sourceRig, r.targetRig }.Distinct())
                if (!rig.IsCooked)
                    yield return AgesIssue.Error($"{rig.name} is not cooked.", rig)
                        .WithFix("Cook", () => { AgesUndo.Record(rig, "Cook Rig"); AgesCooker.Cook(rig); Revalidate(); });
            if (r.chainMap.Count == 0)
                yield return AgesIssue.Warning("The chain map is empty: only the pelvis would move.", r).WithFix("Map by name", MapByName);
            if (r.ops.Count == 0)
                yield return AgesIssue.Warning("No ops: the target would keep its reference pose.", r).WithFix("Add default ops", AddDefaults);
        }
    }
}
