// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Props.Editor
{
    /// <summary>Menu commands and ready-made props.</summary>
    public static class PropMenus
    {
        [MenuItem("GameObject/AGES/Prop Tagger/Tag Selected Props", false, 20)]
        static void TagSelected()
        {
            var rows = PropBatch.PlanSelection();
            var options = new PropBatchOptions();
            PropBatch.AssignNames(rows, options);
            int n = PropBatch.Apply(rows, options);
            Debug.Log($"[ages:props] Tagged {n} props with guessed material, size, wind and break flags. Open Window > AGES > Prop Tagger to review.");
        }

        [MenuItem("GameObject/AGES/Prop Tagger/Tag Selected Props", true)]
        static bool TagSelectedValid() => Selection.objects.Length > 0;

        [MenuItem("Assets/AGES/Prop Tagger/Tag Selected Prefabs")]
        static void TagAssets() => TagSelected();

        [MenuItem("Assets/AGES/Prop Tagger/Tag Selected Prefabs", true)]
        static bool TagAssetsValid() => Selection.objects.Length > 0;

        static GameObject NewCube(string name, Vector3 scale, Vector3 position)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            go.name = name;
            go.transform.localScale = scale;
            go.transform.position = position;
            Undo.RegisterCreatedObjectUndo(go, "Create " + name);
            return go;
        }

        [MenuItem("GameObject/AGES/Prop Tagger/Wind-Liftable Crate", false, 40)]
        [AgesPreset(PropBatch.Package, "Prop Tagger", "Wind-Liftable Crate", Order = 0, Description = "A light wooden crate that the wind pushes, lifts and tumbles.")]
        public static void WindLiftableCrate()
        {
            var go = NewCube("Crate", new Vector3(0.6f, 0.4f, 0.4f), new Vector3(0, 0.2f, 0));
            var tag = Undo.AddComponent<PropTag>(go);
            tag.material = PropMaterialKind.Cardboard;
            tag.windLiftable = true;
            tag.breakable = true;
            tag.displayName = PropNameList.Builtin.Pick("crate", 3);
            PropBatch.ApplyPhysicsWithUndo(tag);
            Selection.activeGameObject = go;
        }

        [MenuItem("GameObject/AGES/Prop Tagger/Nailed Board", false, 41)]
        [AgesPreset(PropBatch.Package, "Prop Tagger", "Nailed Board", Order = 1, Description = "A board fixed to a frame by a joint that snaps under force.")]
        public static void NailedBoard()
        {
            var frame = NewCube("Window Frame", new Vector3(1.4f, 1.2f, 0.12f), new Vector3(0, 1.4f, 0));
            var ftag = Undo.AddComponent<PropTag>(frame);
            ftag.fixedInPlace = true;
            ftag.material = PropMaterialKind.Wood;
            Undo.AddComponent<Rigidbody>(frame).isKinematic = true;
            PropBatch.ApplyPhysicsWithUndo(ftag);
            var board = NewCube("Board", new Vector3(1.5f, 0.25f, 0.05f), new Vector3(0, 1.4f, 0.1f));
            var tag = Undo.AddComponent<PropTag>(board);
            tag.material = PropMaterialKind.Wood;
            tag.windLiftable = true;
            tag.breakable = true;
            tag.displayName = "a very optimistic plank";
            PropBatch.ApplyPhysicsWithUndo(tag);
            var joint = Undo.AddComponent<FixedJoint>(board);
            joint.connectedBody = frame.GetComponent<Rigidbody>();
            var brk = board.GetComponent<PropBreakable>();
            brk.mode = PropBreakMode.Joint;
            brk.ApplyJointLimits();
            Undo.RegisterCreatedObjectUndo(frame, "Create Nailed Board");
            board.transform.SetParent(frame.transform.parent);
            Selection.activeGameObject = board;
        }
    }
}
