// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using Object = UnityEngine.Object;

namespace Ages.Vehicles
{
    /// <summary>Primitives and materials for the code-built vehicles and test track.</summary>
    public static class VehicleBuild
    {
        /// <summary>A lit material of one colour in whichever pipeline is active.</summary>
        public static Material Paint(Color color, float smoothness = 0.35f)
        {
            var shader = Shader.Find("Universal Render Pipeline/Lit");
            if (shader == null) shader = Shader.Find("HDRP/Lit");
            if (shader == null) shader = Shader.Find("Standard");
            var m = new Material(shader) { name = "AGES paint #" + ColorUtility.ToHtmlStringRGB(color) };
            m.SetColor("_BaseColor", color);
            m.SetColor("_Color", color);
            m.SetFloat("_Smoothness", smoothness);
            m.SetFloat("_Glossiness", smoothness);
            return m;
        }

        /// <summary>A primitive mesh; with collider false its collider is removed.</summary>
        public static GameObject Shape(PrimitiveType type, string name, Transform parent, Vector3 localPosition,
            Quaternion localRotation, Vector3 localScale, Material material, bool collider = true)
        {
            var go = GameObject.CreatePrimitive(type);
            go.name = name;
            go.transform.SetParent(parent, false);
            go.transform.SetLocalPositionAndRotation(localPosition, localRotation);
            go.transform.localScale = localScale;
            if (material != null) go.GetComponent<MeshRenderer>().sharedMaterial = material;
            if (!collider) Object.DestroyImmediate(go.GetComponent<Collider>());
            return go;
        }

        public static GameObject Box(string name, Transform parent, Vector3 position, Quaternion rotation, Vector3 size,
            Material material, bool collider = true) =>
            Shape(PrimitiveType.Cube, name, parent, position, rotation, size, material, collider);
    }
}
