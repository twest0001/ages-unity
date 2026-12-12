// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// The demo's head and rig, generated in code: no third-party content.
using System;
using System.Collections.Generic;
using Ages.Facerig;
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Samples.FaceRigDemos
{
    internal static class FaceRigRig
    {
        public const int Jaw = 0, Brow = 1, Smile = 2, Pucker = 3, Blink = 4, LookX = 5, LookY = 6;
        public static readonly string[] Gui = { "ctl_jaw", "ctl_brow", "ctl_smile", "ctl_pucker", "ctl_blink", "ctl_look_x", "ctl_look_y" };
        public static readonly string[] Raw = { "jaw_open", "brow_up", "brow_down", "smile", "frown", "pucker", "blink",
            "look_right", "look_left", "look_up", "look_down" };
        public static readonly string[] Shapes = { "smile", "frown", "pucker", "smirk_right", "smirk_left", "jaw_smile_corrective" };
        public static readonly string[] PoseNames = { "neutral", "right", "left", "up", "down" };
        public const int Corrective = 11, FirstPose = 12; // input-buffer indices

        const float HalfMouth = 0.038f, MouthY = -0.042f;
        static readonly Vector3 JawAt = new Vector3(0f, -0.025f, 0.03f);

        // Screen right is the head's -x: the camera looks back along the head's +z.
        static readonly (string name, Vector3 at)[] Bones =
        {
            ("Head", Vector3.zero), ("Jaw", JawAt),
            ("BrowR", new Vector3(-0.033f, 0.043f, 0.095f)), ("BrowL", new Vector3(0.033f, 0.043f, 0.095f)),
            ("EyeR", new Vector3(-0.032f, 0.015f, 0.082f)), ("EyeL", new Vector3(0.032f, 0.015f, 0.082f)),
            ("LidR", new Vector3(-0.032f, 0.015f, 0.082f)), ("LidL", new Vector3(0.032f, 0.015f, 0.082f)),
        };

        public static FaceRigDescription Description()
        {
            var joints = new FaceRigDescription.Joint[Bones.Length];
            for (int i = 0; i < joints.Length; i++)
                joints[i] = new FaceRigDescription.Joint
                {
                    name = Bones[i].name, parent = i == 0 ? -1 : 0, position = Bones[i].at,
                    rotation = Quaternion.identity, scale = Vector3.one,
                };
            var rows = new List<AgesFacerigMapRow>();
            void Row(int gui, int raw, float from, float to, float slope) =>
                rows.Add(new AgesFacerigMapRow { input = (ushort)gui, output = (ushort)raw, from = from, to = to, slope = slope });
            Row(Jaw, 0, 0, 1, 1);
            Row(Brow, 1, 0, 1, 1);
            Row(Brow, 2, -1, 0, -1);
            Row(Smile, 3, 0, 1, 1);
            Row(Smile, 4, -1, 0, -1);
            Row(Pucker, 5, 0, 1, 1);
            Row(Blink, 6, 0, 1, 1);
            Row(LookX, 7, 0, 1, 1);
            Row(LookX, 8, -1, 0, -1);
            Row(LookY, 9, 0, 1, 1);
            Row(LookY, 10, -1, 0, -1);

            var d = new FaceRigDescription
            {
                lodCount = 2,
                joints = joints,
                guiNames = Gui,
                rawNames = Raw,
                blendShapeNames = Shapes,
                animMapNames = new[] { "_Blush" },
                guiRows = rows.ToArray(),
                correctiveCount = 1,
                correctiveTerms = new[]
                {
                    new AgesFacerigCorrectiveTerm { corrective = 0, input = 0, weight = 1f },
                    new AgesFacerigCorrectiveTerm { corrective = 0, input = 3, weight = 1f },
                },
                mapRows = new[] { new AgesFacerigMapRow { input = 3, output = 0, from = 0, to = 1, slope = 1 } },
                lodMapRowCounts = new uint[] { 1, 1 },
                poseControlCount = 5,
                lodPoseSolverCounts = new uint[] { 1, 1 },
            };

            // Blend bindings: the corrective is last, so LOD 1 drops exactly it.
            var binds = new List<AgesFacerigBlendBinding>();
            void Bind(int input, int shape) => binds.Add(new AgesFacerigBlendBinding { input = (ushort)input, channel = (ushort)shape });
            Bind(3, 0);
            Bind(4, 1);
            Bind(5, 2);
            Bind(FirstPose + 1, 3);
            Bind(FirstPose + 2, 4);
            Bind(Corrective, 5);
            d.blendBindings = binds.ToArray();
            d.lodBlendBindingCounts = new[] { (uint)binds.Count, (uint)binds.Count - 1 };

            // Joint matrix: (input, joint, attribute, value). Attributes 0..2 move, 3..5 turn.
            var cells = new List<(int input, int output, float value)>();
            void Cell(int input, int joint, int attribute, float value) => cells.Add((input, joint * 9 + attribute, value));
            Cell(0, 1, 3, 0.34f);                       // jaw
            foreach (int brow in new[] { 2, 3 })
            {
                float side = brow == 2 ? 1f : -1f;
                Cell(1, brow, 1, 0.012f);
                Cell(2, brow, 1, -0.007f);
                Cell(2, brow, 5, side * 0.35f);         // inner ends down
                Cell(FirstPose + 3, brow, 1, 0.008f);   // the "up" pose raises the brows
            }
            foreach (int eye in new[] { 4, 5 })
            {
                Cell(7, eye, 4, -0.42f);
                Cell(8, eye, 4, 0.42f);
                Cell(9, eye, 3, -0.34f);
                Cell(10, eye, 3, 0.34f);
            }
            foreach (int lid in new[] { 6, 7 })
            {
                Cell(6, lid, 3, 1.65f);
                Cell(FirstPose + 4, lid, 3, 0.42f);     // the "down" pose half closes the lids
                Cell(FirstPose + 3, lid, 3, -0.18f);
            }
            var inputs = new List<ushort>();
            var outputs = new List<ushort>();
            foreach (var c in cells)
            {
                if (!inputs.Contains((ushort)c.input)) inputs.Add((ushort)c.input);
                if (!outputs.Contains((ushort)c.output)) outputs.Add((ushort)c.output);
            }
            var values = new float[inputs.Count * outputs.Count];
            foreach (var c in cells)
                values[outputs.IndexOf((ushort)c.output) * inputs.Count + inputs.IndexOf((ushort)c.input)] += c.value;
            d.jointGroups.Add(new FaceRigDescription.JointGroup
            {
                inputs = inputs.ToArray(), outputs = outputs.ToArray(), values = values,
                lodRowCounts = new[] { (ushort)outputs.Count, (ushort)outputs.Count },
            });

            // Pose drivers: five gaze poses over the four look controls.
            for (int p = 0; p < 5; p++)
                d.poses.Add(new FaceRigDescription.DriverPose { outputs = new[] { (ushort)(FirstPose + p) }, weights = new[] { 1f } });
            d.poseSolvers.Add(new FaceRigDescription.PoseSolver
            {
                inputs = new ushort[] { 7, 8, 9, 10 },
                poses = new ushort[] { 0, 1, 2, 3, 4 },
                targets = new float[] { 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 },
                interpolative = true,
                kernel = FaceRigDescription.PoseKernel.Gaussian,
                radius = 0.8f,
            });
            return d;
        }

        // ---- meshes -----------------------------------------------------------

        static float Smooth(float t)
        {
            t = Mathf.Clamp01(t);
            return t * t * (3f - 2f * t);
        }

        static float Depth(float x, float y) => 0.1f * Mathf.Sqrt(Mathf.Max(0f, 1f - x * x / 0.0081f - y * y / 0.0144f));

        /// <summary>How much a point follows the jaw; below = on the lower side of the mouth slit.</summary>
        static float JawWeight(Vector3 p, bool below)
        {
            if (!below) return 0f;
            float a = Mathf.Max(0f, 1f - p.x * p.x / (HalfMouth * HalfMouth));
            float s = Smooth((MouthY - p.y) / 0.03f);
            return (a + (1f - a) * s) * Smooth((p.z - 0.01f) / 0.05f);
        }

        static Vector3 Delta(int shape, Vector3 p, bool below)
        {
            if (p.z <= 0f) return Vector3.zero;
            float ax = Mathf.Abs(p.x), sign = Mathf.Sign(p.x), t = Mathf.Clamp01(ax / HalfMouth);
            float band = Mathf.Exp(-Mathf.Pow((p.y - MouthY) / 0.022f, 2f));
            float side = Smooth(1f - (ax - HalfMouth) / 0.025f);
            var corner = band * side * t * t;
            switch (shape)
            {
                case 0: return new Vector3(sign * 0.006f, 0.013f, -0.002f) * corner;
                case 1: return new Vector3(0f, -0.012f, 0f) * corner;
                case 2: return new Vector3(-p.x * 0.45f, 0f, 0.013f * (1f - t * t)) * (band * side);
                case 3: return p.x < 0f ? new Vector3(-0.006f, 0.012f, 0f) * corner : Vector3.zero;
                case 4: return p.x > 0f ? new Vector3(0.006f, 0.012f, 0f) * corner : Vector3.zero;
                default:
                    // Open and smiling: corners pull wide and up, the upper lip lifts off the teeth.
                    var wide = new Vector3(sign * 0.012f, 0.01f, 0f) * corner;
                    if (!below) wide.y += 0.01f * (1f - t * t) * band;
                    return wide;
            }
        }

        sealed class Builder
        {
            public readonly List<Vector3> vertices = new List<Vector3>();
            public readonly List<bool> below = new List<bool>();
            public readonly List<BoneWeight> weights = new List<BoneWeight>();
            public readonly List<Color> colors = new List<Color>();
            public readonly List<int> triangles = new List<int>();

            public int Add(Vector3 p, int bone, float weight = 1f, bool low = false, float cheek = 0f)
            {
                vertices.Add(p);
                below.Add(low);
                weights.Add(new BoneWeight { boneIndex0 = bone, weight0 = weight, boneIndex1 = 0, weight1 = 1f - weight });
                colors.Add(new Color(cheek, 0f, 0f, 1f));
                return vertices.Count - 1;
            }

            public void Quad(int a, int b, int c, int d)
            {
                triangles.AddRange(new[] { a, b, c, c, b, d });
            }

            public Mesh Mesh(string name, Matrix4x4[] bind, bool shapes)
            {
                var mesh = new Mesh { name = name, indexFormat = UnityEngine.Rendering.IndexFormat.UInt32 };
                mesh.SetVertices(vertices);
                mesh.SetColors(colors);
                mesh.SetTriangles(triangles, 0);
                mesh.boneWeights = weights.ToArray();
                mesh.bindposes = bind;
                mesh.RecalculateNormals();
                // The slit and the longitude seam duplicate vertices: share their normals.
                var normals = mesh.normals;
                var sum = new Dictionary<Vector3Int, Vector3>();
                Vector3Int Key(Vector3 p) => Vector3Int.RoundToInt(p * 100000f);
                for (int i = 0; i < vertices.Count; i++)
                {
                    sum.TryGetValue(Key(vertices[i]), out var n);
                    sum[Key(vertices[i])] = n + normals[i];
                }
                for (int i = 0; i < vertices.Count; i++) normals[i] = sum[Key(vertices[i])].normalized;
                mesh.normals = normals;
                if (shapes)
                {
                    var delta = new Vector3[vertices.Count];
                    for (int s = 0; s < Shapes.Length; s++)
                    {
                        for (int i = 0; i < vertices.Count; i++) delta[i] = Delta(s, vertices[i], below[i]);
                        mesh.AddBlendShapeFrame(Shapes[s], 100f, delta, null, null);
                    }
                }
                mesh.RecalculateBounds();
                return mesh;
            }
        }

        static void Head(Builder b)
        {
            const int Segments = 160;
            var ys = new List<float>();
            float mouthAngle = Mathf.Acos(MouthY / 0.12f);
            const int Above = 76, Under = 40;
            for (int r = 0; r <= Above; r++) ys.Add(mouthAngle * r / Above);
            for (int r = 1; r <= Under; r++) ys.Add(Mathf.Lerp(mouthAngle, Mathf.PI, r / (float)Under));
            var upper = new int[ys.Count, Segments + 1];
            var lower = new int[ys.Count, Segments + 1];
            for (int r = 0; r < ys.Count; r++)
                for (int s = 0; s <= Segments; s++)
                {
                    float u = 2f * Mathf.PI * s / Segments, v = ys[r];
                    var p = new Vector3(0.09f * Mathf.Sin(v) * Mathf.Sin(u), 0.12f * Mathf.Cos(v), 0.1f * Mathf.Sin(v) * Mathf.Cos(u));
                    float cheek = p.z > 0f
                        ? Smooth(1f - new Vector2((Mathf.Abs(p.x) - 0.052f) / 0.026f, (p.y + 0.017f) / 0.02f).magnitude) : 0f;
                    bool slit = r == Above && p.z > 0f && Mathf.Abs(p.x) < HalfMouth;
                    bool low = r > Above;
                    upper[r, s] = b.Add(p, 1, JawWeight(p, low), low, cheek);
                    lower[r, s] = slit ? b.Add(p, 1, JawWeight(p, true), true, cheek) : upper[r, s];
                }
            for (int r = 0; r + 1 < ys.Count; r++)
                for (int s = 0; s < Segments; s++)
                {
                    var top = r == Above ? lower : upper;
                    b.Quad(top[r, s], upper[r + 1, s], top[r, s + 1], upper[r + 1, s + 1]);
                }
        }

        static void Tube(Builder b, Func<float, Vector3> curve, float radius, Func<Vector3, float> weight, int bone, bool low)
        {
            const int Along = 48, Around = 12;
            int first = b.vertices.Count;
            for (int i = 0; i <= Along; i++)
            {
                float t = i / (float)Along;
                Vector3 c = curve(t), forward = (curve(Mathf.Min(1f, t + 0.01f)) - curve(Mathf.Max(0f, t - 0.01f))).normalized;
                Vector3 side = Vector3.Cross(forward, Vector3.forward).normalized, up = Vector3.Cross(side, forward);
                float r = radius * Mathf.Lerp(0.25f, 1f, Mathf.Sqrt(Mathf.Sin(Mathf.PI * Mathf.Clamp(t, 0.02f, 0.98f))));
                float w = weight(c);
                for (int a = 0; a < Around; a++)
                {
                    float angle = 2f * Mathf.PI * a / Around;
                    b.Add(c + (side * Mathf.Cos(angle) + up * Mathf.Sin(angle)) * r, bone, w, low);
                }
            }
            for (int i = 0; i < Along; i++)
                for (int a = 0; a < Around; a++)
                {
                    int p = first + i * Around + a, q = first + i * Around + (a + 1) % Around;
                    b.Quad(p, p + Around, q, q + Around);
                }
        }

        // Part of a sphere about `at`, between two elevations in radians.
        static void Cap(Builder b, Vector3 at, Vector3 radii, float from, float to, int bone, float halfTurn = Mathf.PI)
        {
            const int Rings = 20, Segments = 40;
            int first = b.vertices.Count;
            for (int r = 0; r <= Rings; r++)
            {
                float e = Mathf.Lerp(to, from, r / (float)Rings);
                for (int s = 0; s <= Segments; s++)
                {
                    float u = Mathf.Lerp(-halfTurn, halfTurn, s / (float)Segments);
                    b.Add(at + Vector3.Scale(radii, new Vector3(Mathf.Cos(e) * Mathf.Sin(u), Mathf.Sin(e), Mathf.Cos(e) * Mathf.Cos(u))), bone);
                }
            }
            int stride = Segments + 1;
            for (int r = 0; r < Rings; r++)
                for (int s = 0; s < Segments; s++)
                {
                    int a = first + r * stride + s;
                    b.Quad(a, a + stride, a + 1, a + stride + 1);
                }
        }

        // An eyelid: a slice of a sphere between two planes through the x axis, the
        // axis the lid bone turns on, so closing only slides it over the eye. a runs
        // from corner to corner, phi from straight ahead up and over to the back.
        static void Lid(Builder b, Vector3 at, float radius, int bone)
        {
            const int Rows = 32, Columns = 40;
            const float Edge = 0.55f, Back = 3.1f;
            int first = b.vertices.Count;
            for (int r = 0; r <= Rows; r++)
            {
                float phi = Mathf.Lerp(Edge, Back, r / (float)Rows);
                for (int c = 0; c <= Columns; c++)
                {
                    float a = Mathf.Lerp(-Mathf.PI / 2f, Mathf.PI / 2f, c / (float)Columns);
                    b.Add(at + radius * new Vector3(Mathf.Sin(a), Mathf.Cos(a) * Mathf.Sin(phi), Mathf.Cos(a) * Mathf.Cos(phi)), bone);
                }
            }
            int stride = Columns + 1;
            for (int r = 0; r < Rows; r++)
                for (int c = 0; c < Columns; c++)
                {
                    int i = first + r * stride + c;
                    b.Quad(i, i + 1, i + stride, i + stride + 1);
                }
        }

        public sealed class Parts
        {
            public readonly List<(Mesh mesh, Material material)> list = new List<(Mesh, Material)>();
        }

        static Material Lit(Color colour, float smoothness)
        {
            var m = new Material(Shader.Find("Universal Render Pipeline/Lit"));
            m.SetColor("_BaseColor", colour);
            m.SetFloat("_Smoothness", smoothness);
            return m;
        }

        public static Parts Meshes()
        {
            var bind = new Matrix4x4[Bones.Length];
            for (int i = 0; i < bind.Length; i++) bind[i] = Matrix4x4.Translate(-Bones[i].at);
            var skinShader = Shader.Find("AGES/Demo/FaceSkin");
            if (skinShader == null) throw new InvalidOperationException("AGES/Demo/FaceSkin is missing");
            var parts = new Parts();
            const float Half = Mathf.PI / 2f;

            var skin = new Builder();
            Head(skin);
            Cap(skin, new Vector3(0f, -0.008f, 0.099f), new Vector3(0.011f, 0.019f, 0.016f), -Half, Half, 0);
            Cap(skin, new Vector3(-0.09f, 0.002f, 0f), new Vector3(0.012f, 0.025f, 0.016f), -Half, Half, 0);
            Cap(skin, new Vector3(0.09f, 0.002f, 0f), new Vector3(0.012f, 0.025f, 0.016f), -Half, Half, 0);
            parts.list.Add((skin.Mesh("DemoSkin", bind, true), new Material(skinShader)));

            var lids = new Builder();
            Lid(lids, Bones[6].at, 0.0186f, 6);
            Lid(lids, Bones[7].at, 0.0186f, 7);
            var lidSkin = Lit(new Color(0.70f, 0.45f, 0.36f), 0.25f);
            lidSkin.SetFloat("_Cull", 0f);
            parts.list.Add((lids.Mesh("DemoLids", bind, false), lidSkin));

            var white = new Builder();
            Cap(white, Bones[4].at, Vector3.one * 0.017f, -Half, Half, 4);
            Cap(white, Bones[5].at, Vector3.one * 0.017f, -Half, Half, 5);
            parts.list.Add((white.Mesh("DemoEyes", bind, false), Lit(new Color(0.9f, 0.9f, 0.88f), 0.7f)));

            var iris = new Builder();
            var pupil = new Builder();
            foreach (int eye in new[] { 4, 5 })
            {
                Cap(iris, Bones[eye].at + new Vector3(0, 0, 0.014f), new Vector3(0.0078f, 0.0078f, 0.0034f), -Half, Half, eye);
                Cap(pupil, Bones[eye].at + new Vector3(0, 0, 0.0164f), new Vector3(0.0036f, 0.0036f, 0.0016f), -Half, Half, eye);
            }
            parts.list.Add((iris.Mesh("DemoIris", bind, false), Lit(new Color(0.08f, 0.32f, 0.5f), 0.8f)));
            parts.list.Add((pupil.Mesh("DemoPupil", bind, false), Lit(new Color(0.01f, 0.01f, 0.01f), 0.8f)));

            var lips = new Builder();
            Vector3 Lip(float t, float drop)
            {
                float x = Mathf.Lerp(-HalfMouth, HalfMouth, t), y = MouthY + drop * Mathf.Sin(Mathf.PI * t);
                return new Vector3(x, y, Depth(x, y) + 0.001f);
            }
            Tube(lips, t => Lip(t, 0.0022f), 0.0042f, p => 0f, 1, false);
            Tube(lips, t => Lip(t, -0.0022f), 0.0045f, p => JawWeight(new Vector3(p.x, MouthY, p.z), true), 1, true);
            parts.list.Add((lips.Mesh("DemoLips", bind, true), Lit(new Color(0.55f, 0.13f, 0.14f), 0.55f)));

            var brows = new Builder();
            foreach (int brow in new[] { 2, 3 })
            {
                float side = brow == 2 ? -1f : 1f;
                Tube(brows, t =>
                {
                    float x = side * Mathf.Lerp(0.015f, 0.054f, t), y = 0.04f + 0.007f * Mathf.Sin(Mathf.PI * t);
                    return new Vector3(x, y, Depth(x, y) + 0.004f);
                }, 0.0045f, p => 1f, brow, false);
            }
            parts.list.Add((brows.Mesh("DemoBrows", bind, false), Lit(new Color(0.12f, 0.06f, 0.03f), 0.2f)));

            // Inside of the mouth: a dark cavity and two rows of teeth.
            var cavity = new Builder();
            Cap(cavity, new Vector3(0f, -0.052f, 0.043f), new Vector3(0.047f, 0.032f, 0.036f), -Half, Half, 0);
            parts.list.Add((cavity.Mesh("DemoCavity", bind, false), Lit(new Color(0.07f, 0.01f, 0.012f), 0.05f)));
            var teeth = new Builder();
            Vector3 Arc(float t, float y) => new Vector3(Mathf.Lerp(-0.024f, 0.024f, t), y, 0.074f + 0.01f * Mathf.Sin(Mathf.PI * t));
            Tube(teeth, t => Arc(t, -0.047f), 0.004f, p => 0f, 0, false);
            Tube(teeth, t => Arc(t, -0.0555f), 0.0035f, p => 1f, 1, false);
            parts.list.Add((teeth.Mesh("DemoTeeth", bind, false), Lit(new Color(0.82f, 0.8f, 0.72f), 0.5f)));
            return parts;
        }

        /// <summary>One face with its bones, renderers and component. scale is the root's.</summary>
        public static AgesFaceRig Build(string name, FaceRigAsset rig, Parts parts, Vector3 at, float scale)
        {
            var root = new GameObject(name);
            root.transform.position = at;
            root.transform.localScale = Vector3.one * scale;
            var bones = new Transform[Bones.Length];
            for (int i = 0; i < bones.Length; i++)
            {
                bones[i] = new GameObject(Bones[i].name).transform;
                bones[i].SetParent(i == 0 ? root.transform : bones[0], false);
                bones[i].localPosition = Bones[i].at;
            }
            var renderers = new List<SkinnedMeshRenderer>();
            foreach (var (mesh, material) in parts.list)
            {
                var body = new GameObject(mesh.name).AddComponent<SkinnedMeshRenderer>();
                body.transform.SetParent(root.transform, false);
                body.bones = bones;
                body.rootBone = bones[0];
                body.sharedMesh = mesh;
                body.sharedMaterial = material;
                body.updateWhenOffscreen = true;
                // Eyes and lids are nested spheres: their shadow maps only band.
                if (mesh.name == "DemoLids" || mesh.name == "DemoEyes") body.receiveShadows = false;
                renderers.Add(body);
            }
            var face = root.AddComponent<AgesFaceRig>();
            face.rig = rig;
            face.skeletonRoot = bones[0];
            face.renderers = renderers.ToArray();
            face.controlKind = AgesFaceRig.ControlKind.Gui;
            face.AutoBind();
            return face;
        }
    }
}
