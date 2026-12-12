// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Geometry
{
    /// <summary>
    /// Cuts this object in two with a plane. Both halves are capped, get a convex hull
    /// collider and, if this object has a Rigidbody, share its mass by volume.
    /// </summary>
    [AddComponentMenu("AGES/Geometry Processing/Slicer")]
    [Icon("Packages/com.twest.ages.geom/Editor/Icons/AgesSlicer.png")]
    [HelpURL(GeometryDocs.Url)]
    [RequireComponent(typeof(AgesMeshSource), typeof(MeshRenderer))]
    [DisallowMultipleComponent]
    public sealed class AgesSlicer : MonoBehaviour
    {
        [SerializeField, Tooltip("Material of the cut faces. Empty: they use the neighbouring material.")]
        Material capMaterial;
        [SerializeField, Tooltip("Vertices of each half's convex collider (PhysX allows at most 255 faces).")]
        [Range(8, 128)] int colliderVertices = 128;
        [SerializeField, Tooltip("A piece smaller than this volume (m³) gets no collider or body and is removed.")]
        [Min(0)] float minimumVolume = 1e-5f;
        [SerializeField, Tooltip("How fast (m/s) the halves move apart.")]
        float separationSpeed = 0.3f;

        public Material CapMaterial { get => capMaterial; set => capMaterial = value; }

        /// <summary>
        /// Slices along a world-space plane. The half the normal points to stays on this
        /// object; returns the other half, or null when the plane misses.
        /// </summary>
        public GameObject Slice(Plane worldPlane)
        {
            var source = GetComponent<AgesMeshSource>();
            var renderer = GetComponent<MeshRenderer>();
            var mesh = source.Mesh;
            Plane local = GeomMath.ToLocal(transform, worldPlane);

            var bounds = mesh.Bounds;
            // Quick reject: the plane has to pass through the bounds.
            float reach = Vector3.Dot(bounds.extents, new Vector3(Mathf.Abs(local.normal.x), Mathf.Abs(local.normal.y),
                                                                  Mathf.Abs(local.normal.z)));
            if (Mathf.Abs(local.GetDistanceToPoint(bounds.center)) >= reach) return null;

            var materials = renderer.sharedMaterials;
            int capSlot = -1;
            if (capMaterial != null)
            {
                capSlot = System.Array.IndexOf(materials, capMaterial);
                if (capSlot < 0)
                {
                    capSlot = materials.Length;
                    System.Array.Resize(ref materials, capSlot + 1);
                    materials[capSlot] = capMaterial;
                }
            }

            var other = new AgesMesh();
            var options = GeometryDefaults.PlaneCut();
            options.cap_material_id = capSlot;
            using (var cut = AgesGeometry.PlaneCut(mesh, local, other, options))
            {
                if (!cut.Execute().Log(this).Succeeded)
                {
                    other.Dispose();
                    return null;
                }
            }
            if (other.TriangleCount == 0 || mesh.TriangleCount == 0)
            {
                if (mesh.TriangleCount == 0) mesh.CopyFrom(other);
                other.Dispose();
                return null;
            }

            renderer.sharedMaterials = materials;
            Vector3 normal = worldPlane.normal;

            var piece = new GameObject(name + " (half)");
            piece.SetActive(false); // wire everything up before the components start
            piece.layer = gameObject.layer;
            piece.transform.SetParent(transform.parent, false);
            piece.transform.localPosition = transform.localPosition;
            piece.transform.localRotation = transform.localRotation;
            piece.transform.localScale = transform.localScale;
            piece.AddComponent<MeshFilter>();
            piece.AddComponent<MeshRenderer>().sharedMaterials = materials;
            var pieceSource = piece.AddComponent<AgesMeshSource>();
            pieceSource.UpdateCollider = false;
            var pieceSlicer = piece.AddComponent<AgesSlicer>();
            pieceSlicer.capMaterial = capMaterial;
            pieceSlicer.colliderVertices = colliderVertices;
            pieceSlicer.minimumVolume = minimumVolume;
            pieceSlicer.separationSpeed = separationSpeed;

            double kept = mesh.CheckMesh().volume, cutOff = other.CheckMesh().volume;
            pieceSource.Adopt(other);
            source.UpdateCollider = false;
            source.Apply();
            piece.SetActive(true);
            pieceSource.Apply();

            bool keepThis = SetConvexCollider(gameObject, mesh);
            bool keepPiece = SetConvexCollider(piece, other);

            if (TryGetComponent<Rigidbody>(out var body))
            {
                var pieceBody = piece.AddComponent<Rigidbody>();
                float total = Mathf.Max(1e-9f, (float)(System.Math.Abs(kept) + System.Math.Abs(cutOff)));
                float mass = body.mass;
                body.mass = Mathf.Max(1e-4f, mass * (float)System.Math.Abs(kept) / total);
                pieceBody.mass = Mathf.Max(1e-4f, mass * (float)System.Math.Abs(cutOff) / total);
                pieceBody.interpolation = body.interpolation;
                pieceBody.linearVelocity = body.linearVelocity - normal * separationSpeed;
                pieceBody.angularVelocity = body.angularVelocity;
                body.linearVelocity += normal * separationSpeed;
                body.ResetCenterOfMass();
                body.ResetInertiaTensor();
                body.WakeUp();
            }

            if (!keepPiece)
            {
                DestroyPiece(piece);
                piece = null;
            }
            if (!keepThis) DestroyPiece(gameObject);
            return piece;
        }

        bool SetConvexCollider(GameObject target, AgesMesh mesh)
        {
            if (System.Math.Abs(mesh.CheckMesh().volume) < minimumVolume) return false;
            using (var hull = new AgesMesh())
            using (var op = AgesGeometry.ConvexHull(mesh, hull, GeometryDefaults.ConvexHull(colliderVertices)))
            {
                var result = op.Execute();
                if (!result.Succeeded) return false; // flat piece: no collider
                var shape = new Mesh { name = "Convex hull" };
                hull.ToMesh(shape, new ExportOptions { noNormals = true, noUvs = true, noColors = true, singleSubmesh = true });
                foreach (var old in target.GetComponents<Collider>())
                {
                    old.enabled = false;
                    Discard(old);
                }
                var collider = target.AddComponent<MeshCollider>();
                collider.convex = true;
                collider.sharedMesh = shape;
                return true;
            }
        }

        static void DestroyPiece(GameObject go)
        {
            go.SetActive(false);
            Discard(go);
        }

        static void Discard(Object o)
        {
            if (Application.isPlaying) Destroy(o);
            else DestroyImmediate(o);
        }
    }
}
