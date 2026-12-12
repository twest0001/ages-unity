// CONTRACT FILE (lead-owned). C# twins of the HLSL helpers in VGCommon.hlsl. Keep both in sync.
using UnityEngine;

namespace VirtualGeometry
{
    public static class VGPacking
    {
        public static uint PackTriangle(int i0, int i1, int i2) => (uint)(i0 & 0xFF) | ((uint)(i1 & 0xFF) << 8) | ((uint)(i2 & 0xFF) << 16);

        public static void UnpackTriangle(uint t, out int i0, out int i1, out int i2)
        {
            i0 = (int)(t & 0xFF); i1 = (int)((t >> 8) & 0xFF); i2 = (int)((t >> 16) & 0xFF);
        }

        /// <summary>Octahedral normal encoding (Cigolle et al. 2014), 2x snorm16.</summary>
        public static uint EncodeOctNormal(Vector3 n)
        {
            n /= Mathf.Abs(n.x) + Mathf.Abs(n.y) + Mathf.Abs(n.z) + 1e-20f;
            Vector2 e = new Vector2(n.x, n.y);
            if (n.z < 0f)
                e = new Vector2((1f - Mathf.Abs(n.y)) * (n.x >= 0f ? 1f : -1f), (1f - Mathf.Abs(n.x)) * (n.y >= 0f ? 1f : -1f));
            uint x = (uint)(short)Mathf.RoundToInt(Mathf.Clamp(e.x, -1f, 1f) * 32767f) & 0xFFFF;
            uint y = (uint)(short)Mathf.RoundToInt(Mathf.Clamp(e.y, -1f, 1f) * 32767f) & 0xFFFF;
            return x | (y << 16);
        }

        public static Vector3 DecodeOctNormal(uint p)
        {
            float ex = Mathf.Max((short)(p & 0xFFFF) / 32767f, -1f);
            float ey = Mathf.Max((short)(p >> 16) / 32767f, -1f);
            Vector3 n = new Vector3(ex, ey, 1f - Mathf.Abs(ex) - Mathf.Abs(ey));
            float t = Mathf.Clamp01(-n.z);
            n.x += n.x >= 0f ? -t : t;
            n.y += n.y >= 0f ? -t : t;
            return n.normalized;
        }

        public static uint PackVisId(uint slot, int triangle, bool hardware) =>
            ((uint)triangle & 0x7Fu) | ((slot & 0xFFFFFFu) << VGConstants.VisIdTriangleBits) | (hardware ? VGConstants.VisIdHardwareBit : 0u);
    }

    /// <summary>
    /// LOD cut rule shared by every track (builder validation, stub culler, GPU culler).
    /// A cluster is drawn iff ProjectedErrorPx(lod) &lt;= threshold AND ProjectedErrorPx(parent) &gt; threshold.
    /// Because the builder guarantees parentLodError &gt;= lodError and parentLodSphere encloses lodSphere,
    /// the projected error is monotonic up the DAG and every surface point is covered by exactly one cluster.
    /// All clusters of one group share the same parent values, so a group switches LOD as a whole (no cracks).
    /// </summary>
    public static class VGLodMath
    {
        /// <summary>Pixels per world unit at distance 1 for a perspective camera: 0.5 * viewportHeight * proj[1,1].</summary>
        public static float LodScale(Matrix4x4 projection, float viewportHeight) => 0.5f * viewportHeight * Mathf.Abs(projection.m11);

        public static float ProjectedErrorPx(Vector3 sphereCenterWS, float sphereRadiusWS, float errorWS, Vector3 cameraPosWS, float nearPlane, float lodScale)
        {
            float d = Mathf.Max(Vector3.Distance(sphereCenterWS, cameraPosWS) - sphereRadiusWS, nearPlane);
            return errorWS * lodScale / d;
        }

        public static Vector3 TransformPoint(in VGInstance inst, Vector3 p) => new Vector3(
            inst.localToWorld0.x * p.x + inst.localToWorld0.y * p.y + inst.localToWorld0.z * p.z + inst.localToWorld0.w,
            inst.localToWorld1.x * p.x + inst.localToWorld1.y * p.y + inst.localToWorld1.z * p.z + inst.localToWorld1.w,
            inst.localToWorld2.x * p.x + inst.localToWorld2.y * p.y + inst.localToWorld2.z * p.z + inst.localToWorld2.w);

        public static bool IsClusterSelected(in VGCluster c, in VGInstance inst, Vector3 cameraPosWS, float nearPlane, float lodScale, float thresholdPx)
        {
            float s = inst.maxScale;
            Vector4 a = c.lodSphere, b = c.parentLodSphere;
            float self = ProjectedErrorPx(TransformPoint(inst, a), a.w * s, c.lodError * s, cameraPosWS, nearPlane, lodScale);
            float parent = ProjectedErrorPx(TransformPoint(inst, b), b.w * s, c.parentLodError * s, cameraPosWS, nearPlane, lodScale);
            return self <= thresholdPx && parent > thresholdPx;
        }

        public static VGInstance MakeInstance(Matrix4x4 localToWorld, Bounds localBounds, uint firstCluster, uint clusterCount, uint materialBase, uint meshIndex)
        {
            Matrix4x4 inv = localToWorld.inverse;
            Vector3 sx = localToWorld.GetColumn(0), sy = localToWorld.GetColumn(1), sz = localToWorld.GetColumn(2);
            return new VGInstance
            {
                localToWorld0 = localToWorld.GetRow(0), localToWorld1 = localToWorld.GetRow(1), localToWorld2 = localToWorld.GetRow(2),
                worldToLocal0 = inv.GetRow(0), worldToLocal1 = inv.GetRow(1), worldToLocal2 = inv.GetRow(2),
                localBoundsCenter = localBounds.center, localBoundsExtents = localBounds.extents,
                firstCluster = firstCluster, clusterCount = clusterCount,
                maxScale = Mathf.Max(sx.magnitude, Mathf.Max(sy.magnitude, sz.magnitude)),
                materialBase = materialBase, meshIndex = meshIndex, flags = 0,
            };
        }
    }

    /// <summary>Twin of VGDispatchArgs2D / VGLinearGroupId: a 1D group count as a 2D dispatch that never passes the
    /// API limit of 65535 groups per dimension (enough for 65535^2 groups).</summary>
    public static class VGDispatch
    {
        public static void Groups2D(long groups, out int x, out int y)
        {
            const long max = VGConstants.MaxDispatchX;
            if (groups <= 0) { x = 0; y = 0; return; }
            x = (int)System.Math.Min(groups, max);
            y = (int)System.Math.Min((groups + max - 1) / max, max);
        }
    }
}
