// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Two characters built from code, so the samples ship no models or motion capture.
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Samples.Animation
{
    /// <summary>The parts of a procedural character the gait generator and tests address by role.</summary>
    public sealed class RigRoles
    {
        public string root, hips, chest, head;
        public string[] spine, neck;
        public Side left, right;
        public float scale;

        public sealed class Side
        {
            public string clavicle, upperArm, lowerArm, hand, upperLeg, lowerLeg, foot, toes;
        }
    }

    public sealed class ProceduralRig
    {
        /// <summary>The model: an Animator GameObject with the bones and one skinned body.</summary>
        public GameObject gameObject;
        public Mesh mesh;
        public Avatar avatar;
        public RigRoles roles;
        readonly Dictionary<string, Transform> _bones = new Dictionary<string, Transform>();

        public Transform this[string bone] => _bones[bone];
        public IReadOnlyDictionary<string, Transform> Bones => _bones;

        /// <summary>Bone path under the model root, as animation curves name it.</summary>
        public string Path(string bone)
        {
            var t = _bones[bone];
            string path = t.name;
            for (t = t.parent; t != gameObject.transform; t = t.parent) path = t.name + "/" + path;
            return path;
        }

        Transform Add(string name, string parent, Vector3 position, Quaternion? rotation = null)
        {
            var t = new GameObject(name).transform;
            t.SetParent(parent == null ? gameObject.transform : _bones[parent], false);
            t.localPosition = position;
            t.localRotation = rotation ?? Quaternion.identity;
            _bones.Add(name, t);
            return t;
        }

        /// <summary>34 bones, T-pose, 1.7 m.</summary>
        public static ProceduralRig RigA()
        {
            var rig = new ProceduralRig { gameObject = new GameObject("RigA") };
            rig.Add("root", null, Vector3.zero);
            rig.Add("hips", "root", new Vector3(0, 0.95f, 0));
            rig.Add("spine", "hips", new Vector3(0, 0.12f, 0));
            rig.Add("chest", "spine", new Vector3(0, 0.17f, 0));
            rig.Add("neck", "chest", new Vector3(0, 0.22f, 0));
            rig.Add("head", "neck", new Vector3(0, 0.11f, 0));
            var roles = rig.roles = new RigRoles { root = "root", hips = "hips", chest = "chest", head = "head", spine = new[] { "spine", "chest" }, neck = new[] { "neck" }, scale = 1f };
            foreach (var (s, x) in new[] { ("l", -1f), ("r", 1f) })
            {
                string N(string part) => s + "_" + part;
                rig.Add(N("clavicle"), "chest", new Vector3(0.05f * x, 0.15f, 0));
                rig.Add(N("upperarm"), N("clavicle"), new Vector3(0.13f * x, 0, 0));
                rig.Add(N("lowerarm"), N("upperarm"), new Vector3(0.28f * x, 0, 0));
                rig.Add(N("hand"), N("lowerarm"), new Vector3(0.25f * x, 0, 0));
                rig.Add(N("thumb_01"), N("hand"), new Vector3(0.03f * x, -0.01f, 0.03f));
                rig.Add(N("thumb_02"), N("thumb_01"), new Vector3(0.03f * x, 0, 0.01f));
                rig.Add(N("index_01"), N("hand"), new Vector3(0.09f * x, 0, 0.022f));
                rig.Add(N("index_02"), N("index_01"), new Vector3(0.035f * x, 0, 0));
                rig.Add(N("middle_01"), N("hand"), new Vector3(0.092f * x, 0, -0.008f));
                rig.Add(N("middle_02"), N("middle_01"), new Vector3(0.037f * x, 0, 0));
                rig.Add(N("upperleg"), "hips", new Vector3(0.1f * x, -0.05f, 0));
                rig.Add(N("lowerleg"), N("upperleg"), new Vector3(0, -0.43f, 0));
                rig.Add(N("foot"), N("lowerleg"), new Vector3(0, -0.42f, 0));
                rig.Add(N("toes"), N("foot"), new Vector3(0, -0.035f, 0.13f));
                var side = new RigRoles.Side
                {
                    clavicle = N("clavicle"), upperArm = N("upperarm"), lowerArm = N("lowerarm"), hand = N("hand"),
                    upperLeg = N("upperleg"), lowerLeg = N("lowerleg"), foot = N("foot"), toes = N("toes"),
                };
                if (s == "l") roles.left = side;
                else roles.right = side;
            }
            rig.Finish(0.045f, new Color(0.35f, 0.55f, 0.85f));
            return rig;
        }

        /// <summary>52 bones, A-pose, twist bones, other names, 1.3 times as tall.</summary>
        public static ProceduralRig RigB()
        {
            const float k = 1.3f;
            var rig = new ProceduralRig { gameObject = new GameObject("RigB") };
            Vector3 V(float x, float y, float z) => new Vector3(x, y, z) * k;
            rig.Add("root", null, Vector3.zero);
            rig.Add("pelvis", "root", V(0, 0.93f, 0));
            rig.Add("spine_01", "pelvis", V(0, 0.09f, 0));
            rig.Add("spine_02", "spine_01", V(0, 0.11f, 0));
            rig.Add("spine_03", "spine_02", V(0, 0.12f, 0));
            rig.Add("neck_01", "spine_03", V(0, 0.19f, 0));
            rig.Add("neck_02", "neck_01", V(0, 0.05f, 0));
            rig.Add("head", "neck_02", V(0, 0.06f, 0));
            var roles = rig.roles = new RigRoles
            {
                root = "root", hips = "pelvis", chest = "spine_03", head = "head",
                spine = new[] { "spine_01", "spine_02", "spine_03" }, neck = new[] { "neck_01", "neck_02" }, scale = k,
            };
            foreach (var (s, x) in new[] { ("Left", -1f), ("Right", 1f) })
            {
                string N(string part) => part + s;
                rig.Add(N("shoulder"), "spine_03", V(0.045f * x, 0.13f, 0));
                // A-pose: the arm joint is turned 45 degrees down; its children run along local x.
                rig.Add(N("arm"), N("shoulder"), V(0.14f * x, 0, 0), Quaternion.Euler(0, 0, -45f * x));
                rig.Add(N("armTwist"), N("arm"), V(0.14f * x, 0, 0));
                rig.Add(N("forearm"), N("arm"), V(0.28f * x, 0, 0));
                rig.Add(N("forearmTwist"), N("forearm"), V(0.125f * x, 0, 0));
                rig.Add(N("wrist"), N("forearm"), V(0.25f * x, 0, 0));
                int i = 0;
                foreach (string finger in new[] { "thumb", "point", "middle", "ring", "little" })
                {
                    float z = 0.032f - 0.016f * i;
                    var at = i == 0 ? V(0.03f * x, -0.01f, z) : V(0.09f * x, 0, z);
                    rig.Add(N(finger + "A"), N("wrist"), at);
                    rig.Add(N(finger + "B"), N(finger + "A"), V(0.033f * x, 0, 0));
                    i++;
                }
                rig.Add(N("thigh"), "pelvis", V(0.095f * x, -0.04f, 0));
                rig.Add(N("thighTwist"), N("thigh"), V(0, -0.215f, 0));
                rig.Add(N("shin"), N("thigh"), V(0, -0.43f, 0));
                rig.Add(N("shinTwist"), N("shin"), V(0, -0.21f, 0));
                rig.Add(N("ankle"), N("shin"), V(0, -0.42f, 0));
                rig.Add(N("ball"), N("ankle"), V(0, -0.035f, 0.13f));
                var side = new RigRoles.Side
                {
                    clavicle = N("shoulder"), upperArm = N("arm"), lowerArm = N("forearm"), hand = N("wrist"),
                    upperLeg = N("thigh"), lowerLeg = N("shin"), foot = N("ankle"), toes = N("ball"),
                };
                if (s == "Left") roles.left = side;
                else roles.right = side;
            }
            rig.Finish(0.05f * k, new Color(0.9f, 0.55f, 0.3f));
            return rig;
        }

        void Finish(float thickness, Color colour)
        {
            avatar = AvatarBuilder.BuildGenericAvatar(gameObject, roles.root);
            avatar.name = gameObject.name + "Avatar";
            gameObject.AddComponent<Animator>().avatar = avatar;

            // One rigid box per bone segment, weighted to the segment's parent.
            var bones = new List<Transform>(_bones.Values);
            var vertices = new List<Vector3>();
            var triangles = new List<int>();
            var weights = new List<BoneWeight>();
            var toModel = gameObject.transform.worldToLocalMatrix;
            foreach (var bone in bones)
            {
                var parent = bone.parent;
                if (parent == gameObject.transform || parent.name == roles.root) continue;
                Vector3 a = toModel.MultiplyPoint3x4(parent.position), b = toModel.MultiplyPoint3x4(bone.position);
                float length = Vector3.Distance(a, b);
                if (length < 0.01f) continue;
                Box(a, b, Mathf.Min(thickness, length * 0.45f), bones.IndexOf(parent), vertices, triangles, weights);
            }
            var head = toModel.MultiplyPoint3x4(_bones[roles.head].position);
            Box(head, head + Vector3.up * 0.16f * roles.scale, 0.12f * roles.scale, bones.IndexOf(_bones[roles.head]), vertices, triangles, weights);

            mesh = new Mesh { name = gameObject.name + "Body" };
            mesh.SetVertices(vertices);
            mesh.SetTriangles(triangles, 0);
            mesh.boneWeights = weights.ToArray();
            var bind = new Matrix4x4[bones.Count];
            for (int i = 0; i < bones.Count; i++) bind[i] = bones[i].worldToLocalMatrix * gameObject.transform.localToWorldMatrix;
            mesh.bindposes = bind;
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();

            var body = new GameObject("Body");
            body.transform.SetParent(gameObject.transform, false);
            var renderer = body.AddComponent<SkinnedMeshRenderer>();
            renderer.sharedMesh = mesh;
            renderer.bones = bones.ToArray();
            renderer.rootBone = _bones[roles.root];
            renderer.updateWhenOffscreen = true;
            var shader = UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline != null
                ? UnityEngine.Rendering.GraphicsSettings.currentRenderPipeline.defaultShader
                : Shader.Find("Standard");
            renderer.sharedMaterial = new Material(shader) { name = gameObject.name + "Material", color = colour };
        }

        static void Box(Vector3 from, Vector3 to, float width, int bone, List<Vector3> vertices, List<int> triangles, List<BoneWeight> weights)
        {
            var along = (to - from).normalized;
            var side = Vector3.Cross(along, Mathf.Abs(along.y) > 0.9f ? Vector3.forward : Vector3.up).normalized;
            var up = Vector3.Cross(side, along);
            var corners = new Vector3[8];
            for (int i = 0; i < 8; i++)
                corners[i] = ((i & 4) != 0 ? to : from) + side * (((i & 1) != 0 ? 0.5f : -0.5f) * width)
                    + up * (((i & 2) != 0 ? 0.5f : -0.5f) * width);
            int[][] faces =
            {
                new[] { 0, 2, 3, 1 }, new[] { 4, 5, 7, 6 }, new[] { 0, 1, 5, 4 },
                new[] { 2, 6, 7, 3 }, new[] { 0, 4, 6, 2 }, new[] { 1, 3, 7, 5 },
            };
            foreach (var face in faces)
            {
                int first = vertices.Count;
                foreach (int c in face)
                {
                    vertices.Add(corners[c]);
                    weights.Add(new BoneWeight { boneIndex0 = bone, weight0 = 1f });
                }
                // Wound so the normal points out of the box, whatever the handedness of side/up/along.
                var centre = (from + to) * 0.5f;
                var middle = (vertices[first] + vertices[first + 2]) * 0.5f;
                var normal = Vector3.Cross(vertices[first + 1] - vertices[first], vertices[first + 2] - vertices[first]);
                bool outward = Vector3.Dot(normal, middle - centre) > 0;
                triangles.AddRange(outward
                    ? new[] { first, first + 1, first + 2, first, first + 2, first + 3 }
                    : new[] { first, first + 2, first + 1, first, first + 3, first + 2 });
            }
        }
    }
}
