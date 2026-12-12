// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Vehicles
{
    /// <summary>
    /// The test track from primitives: a long flat pad (runway along +z), a 10 degree
    /// ramp at x = -16, a bump strip at x = +12, a low-friction patch at x = -8 and a
    /// banked curve of 40 m radius to the right.
    /// </summary>
    public static class VehicleTrack
    {
        public const float RampX = -16, BumpX = 12, IceX = -8, BumpStart = 20, BumpEnd = 60, IceStart = 35, IceEnd = 75;
        public static readonly Vector3 CurveCentre = new Vector3(75, 0, 90);
        public const float CurveRadius = 40;

        public static GameObject Build(Transform parent = null)
        {
            var root = new GameObject("Vehicle Test Track");
            if (parent != null) root.transform.SetParent(parent, false);
            var asphalt = VehicleBuild.Paint(new Color(0.23f, 0.24f, 0.26f), 0.1f);
            var line = VehicleBuild.Paint(new Color(0.85f, 0.85f, 0.82f), 0.1f);
            var yellow = VehicleBuild.Paint(new Color(0.9f, 0.7f, 0.1f), 0.2f);
            var ice = VehicleBuild.Paint(new Color(0.65f, 0.82f, 0.92f), 0.95f);
            var concrete = VehicleBuild.Paint(new Color(0.45f, 0.45f, 0.44f), 0.1f);

            VehicleBuild.Box("Pad", root.transform, new Vector3(0, -0.5f, 300), Quaternion.identity, new Vector3(300, 1, 800), asphalt);
            // Distance marks every 10 m, so motion reads in videos.
            for (int z = -50; z <= 500; z += 10)
                VehicleBuild.Box("Mark", root.transform, new Vector3(0, 0.002f, z), Quaternion.identity,
                    new Vector3(z % 50 == 0 ? 8f : 3f, 0.004f, 0.18f), line, false);

            // 10 degree ramp: 16 m up, a 4 m crest, then a drop.
            float rise = Mathf.Sin(10 * Mathf.Deg2Rad) * 16;
            VehicleBuild.Box("Ramp", root.transform, new Vector3(RampX, rise * 0.5f - 0.1f, 28), Quaternion.Euler(-10, 0, 0), new Vector3(6, 0.2f, 16), concrete);
            VehicleBuild.Box("Crest", root.transform, new Vector3(RampX, rise - 0.1f, 28 + 8 * Mathf.Cos(10 * Mathf.Deg2Rad) + 2), Quaternion.identity, new Vector3(6, 0.2f, 4), concrete);

            for (float z = BumpStart; z <= BumpEnd; z += 3.1f)
            {
                // Alternate sides so the suspension rolls as well as heaves.
                float side = Mathf.RoundToInt((z - BumpStart) / 3.1f) % 2 == 0 ? -1.1f : 1.1f;
                VehicleBuild.Shape(PrimitiveType.Cylinder, "Bump", root.transform, new Vector3(BumpX + side, -0.1f, z),
                    Quaternion.Euler(0, 0, 90), new Vector3(0.36f, 1.3f, 0.36f), yellow);
            }

            var patch = VehicleBuild.Box("Ice", root.transform, new Vector3(IceX, 0.006f, (IceStart + IceEnd) * 0.5f), Quaternion.identity,
                new Vector3(5, 0.012f, IceEnd - IceStart), ice);
            var surface = patch.AddComponent<AgesVehicleSurface>();
            surface.friction = 0.15f;
            surface.surfaceId = 2;

            const int Segments = 24;
            for (int i = 0; i < Segments; i++)
            {
                float angle = Mathf.PI - i * Mathf.PI / (Segments - 1); // from the straight, turning right
                var radial = new Vector3(Mathf.Cos(angle), 0, Mathf.Sin(angle));
                var tangent = new Vector3(Mathf.Sin(angle), 0, -Mathf.Cos(angle));
                var rotation = Quaternion.LookRotation(tangent, Vector3.up) * Quaternion.Euler(0, 0, -12); // outer (left) edge up
                float lift = 4 * Mathf.Sin(12 * Mathf.Deg2Rad);
                VehicleBuild.Box("Bank", root.transform, CurveCentre + radial * CurveRadius + Vector3.up * (lift - 0.1f), rotation,
                    new Vector3(8, 0.2f, CurveRadius * Mathf.PI / (Segments - 1) + 0.6f), concrete);
            }
            return root;
        }
    }
}
