// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Facerig
{
    /// <summary>
    /// The 52 expression weights of the common face-tracking set (the ARKit blend
    /// shape names), mapped onto the raw expression controls of an imported .dna face
    /// rig ("CTRL_expressions.*"). Left and right are the face's own.
    /// </summary>
    public static class FaceExpressionSet
    {
        public const string RawPrefix = "CTRL_expressions.";

        /// <summary>The expression names, in the order of an expression weight array.</summary>
        public static readonly string[] Names =
        {
            "eyeBlinkLeft", "eyeLookDownLeft", "eyeLookInLeft", "eyeLookOutLeft", "eyeLookUpLeft", "eyeSquintLeft", "eyeWideLeft",
            "eyeBlinkRight", "eyeLookDownRight", "eyeLookInRight", "eyeLookOutRight", "eyeLookUpRight", "eyeSquintRight", "eyeWideRight",
            "jawForward", "jawLeft", "jawRight", "jawOpen",
            "mouthClose", "mouthFunnel", "mouthPucker", "mouthLeft", "mouthRight",
            "mouthSmileLeft", "mouthSmileRight", "mouthFrownLeft", "mouthFrownRight",
            "mouthDimpleLeft", "mouthDimpleRight", "mouthStretchLeft", "mouthStretchRight",
            "mouthRollLower", "mouthRollUpper", "mouthShrugLower", "mouthShrugUpper",
            "mouthPressLeft", "mouthPressRight", "mouthLowerDownLeft", "mouthLowerDownRight",
            "mouthUpperUpLeft", "mouthUpperUpRight",
            "browDownLeft", "browDownRight", "browInnerUp", "browOuterUpLeft", "browOuterUpRight",
            "cheekPuff", "cheekSquintLeft", "cheekSquintRight", "noseSneerLeft", "noseSneerRight", "tongueOut",
        };

        /// <summary>Raw controls (without the prefix) each expression drives, at weight 1 each unless given as "name*weight".</summary>
        static readonly string[][] s_Controls =
        {
            new[] { "eyeBlinkL" }, new[] { "eyeLookDownL" }, new[] { "eyeLookRightL" }, new[] { "eyeLookLeftL" }, new[] { "eyeLookUpL" },
            new[] { "eyeSquintInnerL", "eyeCheekRaiseL*0.3" }, new[] { "eyeWidenL" },
            new[] { "eyeBlinkR" }, new[] { "eyeLookDownR" }, new[] { "eyeLookLeftR" }, new[] { "eyeLookRightR" }, new[] { "eyeLookUpR" },
            new[] { "eyeSquintInnerR", "eyeCheekRaiseR*0.3" }, new[] { "eyeWidenR" },
            new[] { "jawFwd" }, new[] { "jawLeft" }, new[] { "jawRight" }, new[] { "jawOpen" },
            new[] { "mouthLipsTogetherUL", "mouthLipsTogetherUR", "mouthLipsTogetherDL", "mouthLipsTogetherDR" },
            new[] { "mouthFunnelUL", "mouthFunnelUR", "mouthFunnelDL", "mouthFunnelDR" },
            new[] { "mouthLipsPurseUL", "mouthLipsPurseUR", "mouthLipsPurseDL", "mouthLipsPurseDR" },
            new[] { "mouthLeft" }, new[] { "mouthRight" },
            new[] { "mouthCornerPullL" }, new[] { "mouthCornerPullR" },
            new[] { "mouthCornerDepressL" }, new[] { "mouthCornerDepressR" },
            new[] { "mouthDimpleL" }, new[] { "mouthDimpleR" }, new[] { "mouthStretchL" }, new[] { "mouthStretchR" },
            new[] { "mouthLowerLipRollInL", "mouthLowerLipRollInR" }, new[] { "mouthUpperLipRollInL", "mouthUpperLipRollInR" },
            new[] { "jawChinRaiseDL", "jawChinRaiseDR" }, new[] { "jawChinRaiseUL", "jawChinRaiseUR" },
            new[] { "mouthPressUL", "mouthPressDL" }, new[] { "mouthPressUR", "mouthPressDR" },
            new[] { "mouthLowerLipDepressL" }, new[] { "mouthLowerLipDepressR" },
            new[] { "mouthUpperLipRaiseL" }, new[] { "mouthUpperLipRaiseR" },
            new[] { "browDownL" }, new[] { "browDownR" }, new[] { "browRaiseInL", "browRaiseInR" },
            new[] { "browRaiseOuterL" }, new[] { "browRaiseOuterR" },
            new[] { "mouthCheekBlowL", "mouthCheekBlowR" }, new[] { "eyeCheekRaiseL" }, new[] { "eyeCheekRaiseR" },
            new[] { "noseWrinkleL" }, new[] { "noseWrinkleR" }, new[] { "tongueOut" },
        };

        public static int Count => Names.Length;

        public static int IndexOf(string expression) => Array.IndexOf(Names, expression);

        /// <summary>One raw control an expression drives.</summary>
        public struct Term
        {
            public int expression;
            public int control;
            public float weight;
        }

        /// <summary>
        /// The expression-to-control terms for a rig's raw control names. Controls the rig
        /// lacks are left out (and listed in <paramref name="missing"/> when given).
        /// </summary>
        public static Term[] Resolve(string[] rawNames, List<string> missing = null)
        {
            var index = new Dictionary<string, int>(rawNames.Length);
            for (int i = 0; i < rawNames.Length; i++) index.TryAdd(rawNames[i], i);
            var terms = new List<Term>();
            for (int e = 0; e < s_Controls.Length; e++)
                foreach (var entry in s_Controls[e])
                {
                    int star = entry.IndexOf('*');
                    string name = RawPrefix + (star < 0 ? entry : entry.Substring(0, star));
                    float weight = star < 0 ? 1f : float.Parse(entry.Substring(star + 1), System.Globalization.CultureInfo.InvariantCulture);
                    if (index.TryGetValue(name, out int control)) terms.Add(new Term { expression = e, control = control, weight = weight });
                    else missing?.Add(name);
                }
            return terms.ToArray();
        }

        /// <summary>Ready-made expressions for characters without tracking data, as expression weights.</summary>
        public static readonly (string name, (string expression, float weight)[] weights)[] Presets =
        {
            ("Neutral", Array.Empty<(string, float)>()),
            ("Smile", new[] { ("mouthSmileLeft", 0.8f), ("mouthSmileRight", 0.8f), ("cheekSquintLeft", 0.4f), ("cheekSquintRight", 0.4f), ("eyeSquintLeft", 0.2f), ("eyeSquintRight", 0.2f) }),
            ("Frown", new[] { ("mouthFrownLeft", 0.7f), ("mouthFrownRight", 0.7f), ("browDownLeft", 0.4f), ("browDownRight", 0.4f), ("mouthShrugLower", 0.3f) }),
            ("Surprise", new[] { ("browInnerUp", 0.9f), ("browOuterUpLeft", 0.8f), ("browOuterUpRight", 0.8f), ("eyeWideLeft", 0.7f), ("eyeWideRight", 0.7f), ("jawOpen", 0.35f) }),
            ("Anger", new[] { ("browDownLeft", 0.9f), ("browDownRight", 0.9f), ("noseSneerLeft", 0.5f), ("noseSneerRight", 0.5f), ("mouthPressLeft", 0.5f), ("mouthPressRight", 0.5f), ("eyeSquintLeft", 0.4f), ("eyeSquintRight", 0.4f) }),
            ("Sad", new[] { ("browInnerUp", 0.7f), ("mouthFrownLeft", 0.5f), ("mouthFrownRight", 0.5f), ("mouthShrugLower", 0.3f), ("eyeLookDownLeft", 0.2f), ("eyeLookDownRight", 0.2f) }),
            ("Disgust", new[] { ("noseSneerLeft", 0.8f), ("noseSneerRight", 0.8f), ("mouthUpperUpLeft", 0.5f), ("mouthUpperUpRight", 0.5f), ("browDownLeft", 0.4f), ("browDownRight", 0.4f) }),
            ("Blink", new[] { ("eyeBlinkLeft", 1f), ("eyeBlinkRight", 1f) }),
            ("Talk A", new[] { ("jawOpen", 0.45f), ("mouthLowerDownLeft", 0.2f), ("mouthLowerDownRight", 0.2f) }),
            ("Talk O", new[] { ("jawOpen", 0.3f), ("mouthFunnel", 0.6f), ("mouthPucker", 0.3f) }),
        };

        /// <summary>Writes a preset into an expression weight array (others set to 0).</summary>
        public static void ApplyPreset(int preset, float[] weights, float amount = 1f)
        {
            Array.Clear(weights, 0, weights.Length);
            foreach (var (expression, weight) in Presets[preset].weights)
            {
                int e = IndexOf(expression);
                if (e >= 0 && e < weights.Length) weights[e] = weight * amount;
            }
        }
    }

    /// <summary>
    /// Drives a face rig from the 52 expression weights (face tracking, or presets for
    /// characters without it). Writes the raw controls it maps each frame before the
    /// face rig evaluates; other raw controls are left to animation or script.
    /// </summary>
    [AddComponentMenu("AGES/Face Rig/Face Expressions")]
    [HelpURL("Packages/com.twest.ages.facerig/Documentation~/index.md")]
    [Icon("Packages/com.twest.ages.facerig/Editor/Icons/AgesFaceExpressions.png")]
    [RequireComponent(typeof(AgesFaceRig))]
    [DefaultExecutionOrder(-100)]
    public sealed class AgesFaceExpressions : MonoBehaviour
    {
        [Tooltip("One weight (0 to 1) per expression, in FaceExpressionSet.Names order.")]
        public float[] weights = new float[52];
        [Tooltip("Scales every expression; 0 turns this component's effect off.")]
        [Range(0f, 2f)] public float intensity = 1f;

        AgesFaceRig _face;
        FaceRigAsset _resolvedFor;
        FaceExpressionSet.Term[] _terms = Array.Empty<FaceExpressionSet.Term>();

        public AgesFaceRig Face => _face != null ? _face : _face = GetComponent<AgesFaceRig>();

        /// <summary>Raw controls of the rig this set drives (0 when the rig is not a .dna face).</summary>
        public int MappedControlCount { get { Resolve(); return _terms.Length; } }

        public void Set(string expression, float weight)
        {
            int e = FaceExpressionSet.IndexOf(expression);
            if (e < 0) throw new ArgumentException($"no expression named {expression}");
            if (weights.Length != FaceExpressionSet.Count) Array.Resize(ref weights, FaceExpressionSet.Count);
            weights[e] = weight;
        }

        public void SetPreset(string preset, float amount = 1f)
        {
            int p = Array.FindIndex(FaceExpressionSet.Presets, x => x.name == preset);
            if (p < 0) throw new ArgumentException($"no preset named {preset}");
            if (weights.Length != FaceExpressionSet.Count) weights = new float[FaceExpressionSet.Count];
            FaceExpressionSet.ApplyPreset(p, weights, amount);
        }

        void Resolve()
        {
            var face = Face;
            if (face == null || face.rig == null) { _terms = Array.Empty<FaceExpressionSet.Term>(); _resolvedFor = null; return; }
            if (_resolvedFor == face.rig) return;
            _resolvedFor = face.rig;
            _terms = FaceExpressionSet.Resolve(face.rig.rawNames);
        }

        void Update() => Apply();

        /// <summary>Writes the mapped raw controls from the weights (called each frame).</summary>
        public void Apply()
        {
            Resolve();
            var face = Face;
            if (_terms.Length == 0 || face == null) return;
            face.Resize(AgesFaceRig.ControlKind.Raw);
            var controls = face.controls;
            foreach (var t in _terms) controls[t.control] = 0f;
            foreach (var t in _terms)
            {
                float w = t.expression < weights.Length ? weights[t.expression] : 0f;
                if (float.IsFinite(w)) controls[t.control] += w * t.weight * intensity;
            }
            foreach (var t in _terms) controls[t.control] = Mathf.Clamp01(controls[t.control]);
        }
    }
}
