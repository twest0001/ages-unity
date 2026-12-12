// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Anim;
using UnityEditor;
using UnityEngine;

namespace Ages.Retarget.EditorTools
{
    /// <summary>Draws a rig over a character in the Scene view: bones, chains, goals and the retarget root.</summary>
    internal sealed class AgesRigGizmos
    {
        public Transform model;
        Transform _boundModel;
        AgesSkeleton _boundSkeleton;
        Transform[] _bones;

        Transform[] Bones(AgesSkeleton skeleton)
        {
            if (_bones == null || _boundModel != model || _boundSkeleton != skeleton || _bones.Length != skeleton.BoneCount)
            {
                _bones = skeleton.Bind(model);
                _boundModel = model;
                _boundSkeleton = skeleton;
            }
            return _bones;
        }

        public void Draw(AgesRig rig)
        {
            if (rig == null || model == null || rig.skeleton == null) return;
            var skeleton = rig.skeleton;
            var bones = Bones(skeleton);
            Transform Bone(string name)
            {
                int i = skeleton.FindBone(name);
                return i >= 0 && i < bones.Length ? bones[i] : null;
            }

            using (new Handles.DrawingScope())
            {
                Handles.color = new Color(1f, 1f, 1f, 0.35f);
                for (int i = 0; i < bones.Length; i++)
                {
                    int parent = skeleton.parents[i];
                    if (parent >= 0 && bones[i] != null && bones[parent] != null)
                        Handles.DrawLine(bones[parent].position, bones[i].position);
                }

                var points = new List<Vector3>();
                for (int c = 0; c < rig.chains.Count; c++)
                {
                    var chain = rig.chains[c];
                    Transform start = Bone(chain.startBone), end = Bone(chain.endBone);
                    if (start == null || end == null) continue;
                    points.Clear();
                    // From the end bone up to the start bone.
                    for (int i = skeleton.FindBone(chain.endBone); i >= 0 && bones[i] != null; i = skeleton.parents[i])
                    {
                        points.Add(bones[i].position);
                        if (bones[i] == start) break;
                    }
                    // Golden-ratio hues keep neighbouring chains apart.
                    Handles.color = Color.HSVToRGB(c * 0.618f % 1f, 0.75f, 1f);
                    if (points.Count > 1) Handles.DrawAAPolyLine(5f, points.ToArray());
                    else Handles.SphereHandleCap(0, end.position, Quaternion.identity, Size(end.position, 0.05f), EventType.Repaint);
                    Handles.Label(points[points.Count / 2], chain.name);
                }

                Handles.color = new Color(1f, 0.8f, 0.1f);
                foreach (var goal in rig.goals)
                {
                    var t = Bone(goal.bone);
                    if (t == null) continue;
                    float size = Size(t.position, 0.12f);
                    Handles.DrawWireDisc(t.position, Vector3.up, size);
                    Handles.DrawWireDisc(t.position, Vector3.right, size);
                    Handles.DrawWireDisc(t.position, Vector3.forward, size);
                    Handles.Label(t.position + Vector3.up * size, goal.name);
                }

                var root = Bone(rig.retargetRoot);
                if (root != null)
                {
                    Handles.color = new Color(0.2f, 1f, 0.4f);
                    Handles.CubeHandleCap(0, root.position, root.rotation, Size(root.position, 0.1f), EventType.Repaint);
                    Handles.Label(root.position, "Retarget Root");
                }
            }
        }

        static float Size(Vector3 at, float screen) => HandleUtility.GetHandleSize(at) * screen;
    }
}
