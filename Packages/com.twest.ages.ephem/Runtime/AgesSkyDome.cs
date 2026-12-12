// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Ephem
{
    /// <summary>
    /// Draws the catalogue's stars and the planets as points around the viewer and
    /// places a moon object. The material must render point topology with vertex
    /// colours.
    /// </summary>
    [ExecuteAlways]
    [AddComponentMenu("AGES/Ephem/Sky Dome")]
    [UnityEngine.Icon("Packages/com.twest.ages.ephem/Editor/Icons/AgesEphemComponent.png")]
    public sealed unsafe class AgesSkyDome : MonoBehaviour
    {
        [Tooltip("Day cycle world the sky follows; empty uses the main one.")]
        public AgesEphemWorld world;
        [Tooltip("Star catalog drawn as points on the dome.")]
        public AgesStarCatalog catalog;
        [Tooltip("Material that draws the stars and planets; it must render points with vertex colors.")]
        public Material pointMaterial;
        [Tooltip("Distance in meters from the viewer at which stars and the moon are placed; keep it inside the far clip plane.")]
        [Min(1)] public float radius = 900;
        [Tooltip("Draw the planets as points among the stars.")]
        public bool planets = true;
        [Tooltip("Object that is moved to the moon's position in the sky.")]
        public Transform moon;

        Mesh _stars, _planets;
        AgesStarCatalog _built;
        double _starDate, _planetDate;

        // Wire only: a 0.08 fill of a sphere this large would tint the whole view.
        void OnDrawGizmosSelected()
        {
            Gizmos.color = new Color(1f, 0.85f, 0.3f, 0.9f);
            Gizmos.DrawWireSphere(transform.position, radius);
        }

        void OnDisable()
        {
            Destroy(ref _stars);
            Destroy(ref _planets);
            _built = null;
        }

        static void Destroy(ref Mesh mesh)
        {
            if (mesh != null)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(mesh);
                else DestroyImmediate(mesh);
            }
            mesh = null;
        }

        void LateUpdate()
        {
            var source = world != null ? world : AgesEphemWorld.Main;
            if (source == null || !source.IsReady) return;
            var frame = source.Frame;
            var eye = Camera.main != null ? Camera.main.transform.position : transform.position;

            if (moon != null)
            {
                Vector3 towards = source.MoonDirection;
                moon.position = eye + towards * radius;
                moon.rotation = Quaternion.LookRotation(towards);
                moon.localScale = Vector3.one * (2 * radius * Mathf.Tan(frame.moon.angular_radius_rad));
            }
            if (pointMaterial == null) return;

            // Precession moves the stars very slowly: once a day is plenty.
            if (catalog != null && (_built != catalog || Math.Abs(frame.julian_date_utc - _starDate) > 1))
                BuildStars(frame.julian_date_utc);
            if (_stars != null)
            {
                var m = Matrix4x4.identity;
                m.SetColumn(0, AgesEphemWorld.ToVector3(frame.star_x) * radius);
                m.SetColumn(1, AgesEphemWorld.ToVector3(frame.star_y) * radius);
                m.SetColumn(2, AgesEphemWorld.ToVector3(frame.star_z) * radius);
                m.SetColumn(3, new Vector4(eye.x, eye.y, eye.z, 1));
                Draw(_stars, m);
            }
            if (!planets || source.profile == null) return;
            // About ten seconds of game time.
            if (_planets == null || Math.Abs(frame.julian_date_utc - _planetDate) > 1e-4)
                BuildPlanets(source.profile, frame.julian_date_utc);
            if (_planets != null) Draw(_planets, Matrix4x4.TRS(eye, Quaternion.identity, Vector3.one * radius));
        }

        void Draw(Mesh mesh, Matrix4x4 matrix)
        {
            var parameters = new RenderParams(pointMaterial)
            {
                layer = gameObject.layer,
                worldBounds = new Bounds(matrix.GetColumn(3), Vector3.one * radius * 2),
                shadowCastingMode = ShadowCastingMode.Off,
            };
            Graphics.RenderMesh(parameters, mesh, 0, matrix);
        }

        void BuildStars(double julianDate)
        {
            _built = catalog;
            _starDate = julianDate;
            Destroy(ref _stars);
            AgesEphemStarIn[] input = catalog.Parse(out string error);
            if (error != null) Debug.LogWarning($"[ages:ephem] star catalog: {error}", catalog);
            if (input.Length == 0) return;
            var output = new AgesEphemStarOut[input.Length];
            var h = EphemSystem.Handle;
            fixed (AgesEphemStarIn* i = input)
            fixed (AgesEphemStarOut* o = output)
                AgesCore.Check(h.Api.stars_transform(h.Context, julianDate, i, o, 0, (uint)input.Length),
                               "ephem stars_transform");
            var positions = new Vector3[output.Length];
            var colours = new Color[output.Length];
            for (int k = 0; k < output.Length; k++)
            {
                var s = output[k];
                positions[k] = AgesEphemWorld.ToVector3(s.dir);
                colours[k] = new Color(s.r, s.g, s.b) * s.brightness;
            }
            _stars = Points(positions, colours);
        }

        void BuildPlanets(AgesDayProfile profile, double julianDate)
        {
            _planetDate = julianDate;
            const int first = AgesEphemH.AGES_EPHEM_BODY_MERCURY;
            const int count = AgesEphemH.AGES_EPHEM_BODY_COUNT - first;
            var bodies = stackalloc int[count];
            var states = stackalloc AgesEphemBodyState[count];
            for (int k = 0; k < count; k++) bodies[k] = first + k;
            var observer = profile.ToObserver();
            var h = EphemSystem.Handle;
            if (h.Api.bodies_at(h.Context, julianDate, &observer, bodies, (uint)count, states) < 0) return;
            var positions = new Vector3[count];
            var colours = new Color[count];
            for (int k = 0; k < count; k++)
            {
                bool up = (states[k].flags & AgesEphemH.AGES_EPHEM_BODY_ABOVE_HORIZON) != 0;
                positions[k] = AgesEphemWorld.ToVector3(states[k].direction);
                colours[k] = up ? Color.white * Mathf.Pow(10, -0.4f * (float)states[k].magnitude) : Color.clear;
            }
            Destroy(ref _planets);
            _planets = Points(positions, colours);
        }

        static Mesh Points(Vector3[] positions, Color[] colours)
        {
            var mesh = new Mesh { hideFlags = HideFlags.HideAndDontSave, indexFormat = IndexFormat.UInt32 };
            mesh.vertices = positions;
            mesh.colors = colours;
            var indices = new int[positions.Length];
            for (int i = 0; i < indices.Length; i++) indices[i] = i;
            mesh.SetIndices(indices, MeshTopology.Points, 0);
            return mesh;
        }
    }
}
