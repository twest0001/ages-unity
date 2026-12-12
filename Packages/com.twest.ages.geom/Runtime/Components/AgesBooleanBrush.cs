// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Unity.Jobs;
using UnityEngine;

namespace Ages.Geometry
{
    public enum BrushShape { Sphere, Box }
    public enum BrushMode { Subtract, Add, Intersect }

    /// <summary>
    /// A sphere or box that is cut out of (or added to) a target mesh when applied. The
    /// boolean runs as a job; the target shows the result when it finishes.
    /// </summary>
    [AddComponentMenu("AGES/Geometry Processing/Boolean Brush")]
    [Icon("Packages/com.twest.ages.geom/Editor/Icons/AgesBooleanBrush.png")]
    [HelpURL(GeometryDocs.Url)]
    public sealed class AgesBooleanBrush : MonoBehaviour
    {
        [Tooltip("The mesh the brush edits.")]
        public AgesMeshSource target;
        [Tooltip("Shape of the brush: sphere or box.")]
        public BrushShape shape = BrushShape.Sphere;
        [Tooltip("What the brush does to the target: subtract from it, add to it, or keep only the overlap.")]
        public BrushMode mode = BrushMode.Subtract;
        [Tooltip("Size (m) along the brush's axes; a sphere uses x as its diameter.")]
        public Vector3 size = Vector3.one;
        [Tooltip("Subdivisions of the brush shape.")]
        [Range(8, 96)] public int detail = 32;
        [Tooltip("Material slot of the faces the brush makes.")]
        [Min(0)] public int materialId = 1;
        [Tooltip("Apply when a collider enters this object's trigger.")]
        public bool applyOnTrigger;

        AgesMesh _brush;
        GeometryRequest _request;
        GeometryOp _op;
        int _builtKey;
        AgesMesh _builtMesh;
        BrushMode _builtMode;

        /// <summary>The boolean in flight, or null.</summary>
        public GeometryOp Pending => _op != null && !_op.IsFinished ? _op : null;
        public GeometryReport LastReport { get; private set; }

        /// <summary>Brush space (unit shape) to the target's mesh space.</summary>
        public Matrix4x4 Placement =>
            target.transform.worldToLocalMatrix * transform.localToWorldMatrix *
            Matrix4x4.Scale(shape == BrushShape.Sphere ? new Vector3(size.x, size.x, size.x) : size);

        /// <summary>
        /// Applies the brush to the target. Returns the running operation, or null when
        /// there is no target or the previous application has not finished.
        /// </summary>
        public GeometryOp Apply()
        {
            if (target == null || Pending != null) return null;
            Prepare();
            AgesGeometry.SetBooleanPlacement(_request, null, Placement);
            _op = _request.Run();
            return _op;
        }

        /// <summary>
        /// Applies the brush now, on this thread, to a mesh in the target's space (edit-mode
        /// baking and code that wants the result immediately). Needs a target.
        /// </summary>
        public GeometryReport ApplyTo(AgesMesh mesh)
        {
            using (var brush = CreateShape())
            using (var request = AgesGeometry.Boolean(mesh, brush, mesh, GeometryDefaults.Boolean(Kind), null, Placement))
                return request.Execute();
        }

        BooleanKind Kind => mode == BrushMode.Subtract ? BooleanKind.Difference
            : mode == BrushMode.Add ? BooleanKind.Union : BooleanKind.Intersect;

        /// <summary>The unit shape; <see cref="Placement"/> sizes it.</summary>
        AgesMesh CreateShape()
        {
            var primitive = shape == BrushShape.Sphere ? PrimitiveKind.BoxSphere : PrimitiveKind.Box;
            var extents = shape == BrushShape.Sphere ? new Vector3(0.5f, 0, 0) : Vector3.one;
            int steps = shape == BrushShape.Sphere ? Mathf.Max(4, detail / 2) : 1;
            return AgesMesh.Primitive(primitive, extents, new Vector3Int(steps, steps, steps), materialId: materialId);
        }

        void Prepare()
        {
            int key = ((int)shape * 1000 + detail) * 100 + materialId;
            if (_brush == null || !_brush.IsValid || key != _builtKey)
            {
                Release();
                _brush = CreateShape();
                _builtKey = key;
            }
            var mesh = target.Mesh;
            if (_request != null && _builtMesh == mesh && _builtMode == mode) return;
            _request?.Dispose();
            _request = AgesGeometry.Boolean(mesh, _brush, mesh, GeometryDefaults.Boolean(Kind), null, Matrix4x4.identity);
            _builtMesh = mesh;
            _builtMode = mode;
        }

        void Update()
        {
            if (_op == null || !_op.IsDone) return;
            LastReport = _op.Complete().Log(this);
            _op = null;
            if (LastReport.Succeeded && target != null) target.Apply();
        }

        void OnTriggerEnter(Collider other)
        {
            if (applyOnTrigger && isActiveAndEnabled) Apply();
        }

        void Release()
        {
            _request?.Dispose(); // waits for a running boolean
            _request = null;
            _brush?.Dispose();
            _brush = null;
            _op = null;
        }

        void OnDisable() => Release();

        void OnDrawGizmos()
        {
            Gizmos.matrix = transform.localToWorldMatrix;
            Gizmos.color = mode == BrushMode.Add ? new Color(0.3f, 0.8f, 0.4f, 0.9f)
                : mode == BrushMode.Subtract ? new Color(0.95f, 0.45f, 0.3f, 0.9f) : new Color(0.35f, 0.6f, 0.95f, 0.9f);
            if (shape == BrushShape.Sphere) Gizmos.DrawWireSphere(Vector3.zero, size.x * 0.5f);
            else Gizmos.DrawWireCube(Vector3.zero, size);
        }
    }
}
