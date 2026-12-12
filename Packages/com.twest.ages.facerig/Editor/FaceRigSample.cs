// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace Ages.Facerig.EditorTools
{
    /// <summary>
    /// A generated head: an ellipsoid skinned to three bones with two blend shapes,
    /// and a small rig built through rig_cook. No third-party content.
    /// </summary>
    public static class FaceRigSample
    {
        const string Folder = "Assets/AgesSamples/FaceRig";
        static readonly Vector3 JawAt = new Vector3(0f, -0.03f, 0.02f), BrowAt = new Vector3(0f, 0.05f, 0.08f);

        public static FaceRigDescription Description()
        {
            var d = new FaceRigDescription
            {
                lodCount = 2,
                joints = new[]
                {
                    Joint("Head", -1, Vector3.zero), Joint("Jaw", 0, JawAt), Joint("Brow", 0, BrowAt),
                },
                guiNames = new[] { "ctl_jaw", "ctl_brow", "ctl_smile" },
                rawNames = new[] { "jaw_open", "brow_up", "brow_down", "smile" },
                blendShapeNames = new[] { "smile", "jaw_open_corrective" },
                guiRows = new[] { Row(0, 0, 0, 1, 1), Row(1, 1, 0, 1, 1), Row(1, 2, -1, 0, -1), Row(2, 3, 0, 1, 1) },
                correctiveCount = 1,
                correctiveTerms = new[] { Term(0, 0), Term(0, 3) },
                blendBindings = new[] { Bind(3, 0), Bind(4, 1) },
                lodBlendBindingCounts = new uint[] { 2, 1 },
            };
            d.jointGroups.Add(new FaceRigDescription.JointGroup
            {
                inputs = new ushort[] { 0, 1, 2 },
                // jaw rx, brow ty
                outputs = new ushort[] { 9 + 3, 18 + 1 },
                lodRowCounts = new ushort[] { 2, 1 },
                values = new[] { 0.45f, 0f, 0f, 0f, 0.012f, -0.008f },
            });
            return d;
        }

        static FaceRigDescription.Joint Joint(string name, int parent, Vector3 at) => new FaceRigDescription.Joint
        {
            name = name, parent = parent, position = at, rotation = Quaternion.identity, scale = Vector3.one,
        };

        static AgesFacerigMapRow Row(int input, int output, float from, float to, float slope) =>
            new AgesFacerigMapRow { input = (ushort)input, output = (ushort)output, from = from, to = to, slope = slope };

        static AgesFacerigCorrectiveTerm Term(int corrective, int input) =>
            new AgesFacerigCorrectiveTerm { corrective = (ushort)corrective, input = (ushort)input, weight = 1f };

        static AgesFacerigBlendBinding Bind(int input, int channel) =>
            new AgesFacerigBlendBinding { input = (ushort)input, channel = (ushort)channel };

        static Mesh HeadMesh()
        {
            const int Rings = 24, Segments = 32;
            var vertices = new List<Vector3>();
            var weights = new List<BoneWeight>();
            var triangles = new List<int>();
            for (int r = 0; r <= Rings; r++)
            {
                float v = Mathf.PI * r / Rings;
                for (int s = 0; s <= Segments; s++)
                {
                    float u = 2f * Mathf.PI * s / Segments;
                    var p = new Vector3(0.09f * Mathf.Sin(v) * Mathf.Sin(u), 0.12f * Mathf.Cos(v), 0.1f * Mathf.Sin(v) * Mathf.Cos(u));
                    vertices.Add(p);
                    bool front = p.z > 0f;
                    int bone = front && p.y < -0.04f ? 1 : front && p.y > 0.035f && p.y < 0.075f ? 2 : 0;
                    weights.Add(new BoneWeight { boneIndex0 = bone, weight0 = 1f });
                }
            }
            int stride = Segments + 1;
            for (int r = 0; r < Rings; r++)
                for (int s = 0; s < Segments; s++)
                {
                    int a = r * stride + s, b = a + stride;
                    triangles.AddRange(new[] { a, b, a + 1, a + 1, b, b + 1 });
                }
            var mesh = new Mesh { name = "AgesSampleHead" };
            mesh.SetVertices(vertices);
            mesh.SetTriangles(triangles, 0);
            mesh.boneWeights = weights.ToArray();
            mesh.bindposes = new[] { Matrix4x4.identity, Matrix4x4.Translate(-JawAt), Matrix4x4.Translate(-BrowAt) };
            var smile = new Vector3[vertices.Count];
            var drop = new Vector3[vertices.Count];
            for (int i = 0; i < vertices.Count; i++)
            {
                var p = vertices[i];
                if (p.z <= 0f) continue;
                float mouth = Mathf.Max(0f, 1f - Mathf.Abs(p.y + 0.04f) / 0.025f);
                smile[i] = new Vector3(Mathf.Sign(p.x) * 0.008f, 0.01f, 0f) * (mouth * Mathf.Min(1f, Mathf.Abs(p.x) / 0.04f));
                drop[i] = new Vector3(0f, -0.006f, 0.004f) * mouth;
            }
            mesh.AddBlendShapeFrame("smile", 100f, smile, null, null);
            mesh.AddBlendShapeFrame("jaw_open_corrective", 100f, drop, null, null);
            mesh.RecalculateNormals();
            mesh.RecalculateBounds();
            return mesh;
        }

        /// <summary>Builds the head into the open scene and returns its face component, unsaved.</summary>
        public static AgesFaceRig Build(FaceRigAsset rig, Mesh mesh, Material material)
        {
            var root = new GameObject("AGES Sample Face");
            var head = new GameObject("Head").transform;
            head.SetParent(root.transform, false);
            var jaw = new GameObject("Jaw").transform;
            jaw.SetParent(head, false);
            jaw.localPosition = JawAt;
            var brow = new GameObject("Brow").transform;
            brow.SetParent(head, false);
            brow.localPosition = BrowAt;
            var body = new GameObject("Mesh").AddComponent<SkinnedMeshRenderer>();
            body.transform.SetParent(root.transform, false);
            body.bones = new[] { head, jaw, brow };
            body.rootBone = head;
            body.sharedMesh = mesh;
            body.sharedMaterial = material;
            var face = root.AddComponent<AgesFaceRig>();
            face.rig = rig;
            face.skeletonRoot = head;
            face.renderers = new[] { body };
            face.controlKind = AgesFaceRig.ControlKind.Gui;
            face.AutoBind();
            return face;
        }

        public static (FaceRigAsset rig, Mesh mesh) CreateData()
        {
            var rig = ScriptableObject.CreateInstance<FaceRigAsset>();
            rig.SetBlob(Description().Cook());
            return (rig, HeadMesh());
        }

        [MenuItem("Tools/AGES/Face Rig/Create Sample Scene")]
        static void CreateSample()
        {
            if (!AssetDatabase.IsValidFolder("Assets/AgesSamples")) AssetDatabase.CreateFolder("Assets", "AgesSamples");
            if (!AssetDatabase.IsValidFolder(Folder)) AssetDatabase.CreateFolder("Assets/AgesSamples", "FaceRig");
            var (rig, mesh) = CreateData();
            var shader = Shader.Find("Universal Render Pipeline/Lit");
            if (shader == null) shader = Shader.Find("Standard");
            var material = new Material(shader);
            AssetDatabase.CreateAsset(rig, Folder + "/SampleRig.asset");
            AssetDatabase.CreateAsset(mesh, Folder + "/SampleHead.asset");
            AssetDatabase.CreateAsset(material, Folder + "/SampleHead.mat");
            AssetDatabase.SaveAssets();
            var face = Build(rig, mesh, material);
            Undo.RegisterCreatedObjectUndo(face.gameObject, "Create face rig sample");
            Selection.activeGameObject = face.gameObject;
        }
    }
}
