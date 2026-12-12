// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Vfx
{
    /// <summary>An effect cooked to the library's blob, with the arrays the GPU path uploads.</summary>
    public sealed class CookedVfxEffect
    {
        public byte[] blob;
        public AgesVfxEmitterDesc[] emitters;
        public AgesVfxCurve[] curves;
        /// <summary>Authoring emitter of each cooked emitter (disabled ones are left out).</summary>
        public VfxEmitter[] sources;
    }

    /// <summary>VfxEffect to blob (ages_vfx.h). material_key is the emitter's row, so the
    /// renderer finds material and mesh from (effect id, emitter index).</summary>
    public static unsafe class VfxCooker
    {
        static uint Align16(uint v) => (v + 15u) & ~15u;

        public static CookedVfxEffect Cook(VfxEffect effect, out string error)
        {
            error = null;
            var emitters = new List<AgesVfxEmitterDesc>();
            var bursts = new List<AgesVfxBurst>();
            var curves = new List<AgesVfxCurve>();
            var sources = new List<VfxEmitter>();
            foreach (var e in effect.emitters)
            {
                if (e == null || !e.enabled) continue;
                emitters.Add(Emitter(e, (uint)emitters.Count, bursts, curves));
                sources.Add(e);
            }
            if (emitters.Count == 0) { error = "The effect has no enabled emitter."; return null; }
            if (emitters.Count > AgesVfxH.AGES_VFX_MAX_EMITTERS) { error = "Too many emitters."; return null; }
            if (curves.Count > AgesVfxH.AGES_VFX_MAX_CURVES) { error = "Too many curves."; return null; }

            uint emittersAt = Align16((uint)sizeof(AgesVfxEffectBlobHeader));
            uint burstsAt = Align16(emittersAt + (uint)(emitters.Count * sizeof(AgesVfxEmitterDesc)));
            uint curvesAt = Align16(burstsAt + (uint)(bursts.Count * sizeof(AgesVfxBurst)));
            uint total = curvesAt + (uint)(curves.Count * sizeof(AgesVfxCurve));
            var blob = new byte[total];
            fixed (byte* p = blob)
            {
                for (int i = 0; i < emitters.Count; i++) ((AgesVfxEmitterDesc*)(p + emittersAt))[i] = emitters[i];
                for (int i = 0; i < bursts.Count; i++) ((AgesVfxBurst*)(p + burstsAt))[i] = bursts[i];
                for (int i = 0; i < curves.Count; i++) ((AgesVfxCurve*)(p + curvesAt))[i] = curves[i];
                uint hash = 2166136261u;
                for (uint i = emittersAt; i < total; i++) hash = (hash ^ p[i]) * 16777619u;
                *(AgesVfxEffectBlobHeader*)p = new AgesVfxEffectBlobHeader
                {
                    magic = AgesVfxH.AGES_VFX_BLOB_MAGIC,
                    version = AgesVfxH.AGES_VFX_BLOB_VERSION,
                    total_size = total,
                    emitter_count = (uint)emitters.Count,
                    emitter_stride = (uint)sizeof(AgesVfxEmitterDesc),
                    burst_count = (uint)bursts.Count,
                    curve_count = (uint)curves.Count,
                    content_hash = hash,
                    emitters_offset = emittersAt,
                    bursts_offset = burstsAt,
                    curves_offset = curvesAt,
                };
            }
            return new CookedVfxEffect
            {
                blob = blob, emitters = emitters.ToArray(), curves = curves.ToArray(), sources = sources.ToArray(),
            };
        }

        static void Set(float* d, Vector2 v) { d[0] = v.x; d[1] = v.y; }
        static void Set(float* d, Vector3 v) { d[0] = v.x; d[1] = v.y; d[2] = v.z; }
        static void Set(float* d, Color c) { var l = c.linear; d[0] = l.r; d[1] = l.g; d[2] = l.b; d[3] = l.a; }

        // The library requires min <= max per component.
        static void Range(float* lo, float* hi, Vector3 a, Vector3 b) { Set(lo, Vector3.Min(a, b)); Set(hi, Vector3.Max(a, b)); }
        static void Range(ref float lo, ref float hi, float a, float b) { lo = Mathf.Min(a, b); hi = Mathf.Max(a, b); }

        static uint AddCurve(List<AgesVfxCurve> curves, System.Func<float, Color> sample)
        {
            var c = new AgesVfxCurve();
            for (int i = 0; i < AgesVfxH.AGES_VFX_CURVE_SAMPLES; i++)
            {
                Color v = sample(i / (float)(AgesVfxH.AGES_VFX_CURVE_SAMPLES - 1));
                c.rgba[i * 4] = v.r;
                c.rgba[i * 4 + 1] = v.g;
                c.rgba[i * 4 + 2] = v.b;
                c.rgba[i * 4 + 3] = v.a;
            }
            curves.Add(c);
            return (uint)(curves.Count - 1);
        }

        static AgesVfxEmitterDesc Emitter(VfxEmitter e, uint row, List<AgesVfxBurst> bursts, List<AgesVfxCurve> curves)
        {
            var d = new AgesVfxEmitterDesc
            {
                name_id = AgesCore.NameId(e.name ?? ""),
                sim_target = (uint)e.simulation,
                max_particles = (uint)Mathf.Clamp(e.maxParticles, 1, (int)AgesVfxH.AGES_VFX_MAX_PARTICLES_PER_EMITTER),
                renderer = (uint)e.renderer,
                material_key = row,
                mesh_key = e.renderer == VfxRenderer.Mesh ? row : 0u,
                facing = (uint)e.facing,
                spawn_probability = Mathf.Clamp01(e.spawnProbability),
                loop_duration = Mathf.Max(e.loopDuration, 0.001f), // AGES_VFX_MIN_LOOP_DURATION
                loop_delay = Mathf.Max(e.loopDelay, 0f),
                loop_count = (uint)Mathf.Max(e.loopCount, 0),
                first_burst = (uint)bursts.Count,
                cone_angle = e.coneAngle * 0.5f * Mathf.Deg2Rad, // the library takes half angles
                cone_inner_angle = Mathf.Clamp(e.coneInnerAngle, 0f, e.coneAngle) * 0.5f * Mathf.Deg2Rad,
                cone_falloff = Mathf.Clamp01(e.coneFalloff),
                wind_scale = e.windScale,
                color_curve = AgesVfxH.AGES_VFX_NO_CURVE,
                size_curve = AgesVfxH.AGES_VFX_NO_CURVE,
                size_speed_curve = AgesVfxH.AGES_VFX_NO_CURVE,
                mesh_scale_curve = AgesVfxH.AGES_VFX_NO_CURVE,
                sub_images_x = (uint)Mathf.Clamp(e.columns, 1, 64),
                sub_images_y = (uint)Mathf.Clamp(e.rows, 1, 64),
                sub_image_rate = Mathf.Max(e.frameRate, 0f),
                velocity_stretch = e.velocityStretch,
            };
            d.flags = (e.uniformSize ? AgesVfxH.AGES_VFX_EMITTER_UNIFORM_SIZE : 0u) |
                      (e.uniformMeshScale ? AgesVfxH.AGES_VFX_EMITTER_UNIFORM_MESH_SCALE : 0u) |
                      (e.coneVelocity ? AgesVfxH.AGES_VFX_EMITTER_CONE_VELOCITY : 0u) |
                      (e.pointVelocity ? AgesVfxH.AGES_VFX_EMITTER_POINT_VELOCITY : 0u) |
                      (e.randomStartFrame ? AgesVfxH.AGES_VFX_EMITTER_RANDOM_START_FRAME : 0u) |
                      (e.uniformColor ? AgesVfxH.AGES_VFX_EMITTER_UNIFORM_COLOR : 0u) |
                      (e.delayFirstLoopOnly ? AgesVfxH.AGES_VFX_EMITTER_DELAY_FIRST_LOOP : 0u);

            Range(ref d.spawn_rate_min, ref d.spawn_rate_max, Mathf.Max(e.rateMin, 0f), Mathf.Max(e.rateMax, 0f));
            int burstCount = Mathf.Min(e.bursts.Count, (int)AgesVfxH.AGES_VFX_MAX_BURSTS);
            for (int i = 0; i < burstCount; i++)
            {
                var b = e.bursts[i];
                bursts.Add(new AgesVfxBurst
                {
                    time = Mathf.Max(b.time, 0f),
                    count_min = (uint)Mathf.Max(Mathf.Min(b.countMin, b.countMax), 0),
                    count_max = (uint)Mathf.Max(Mathf.Max(b.countMin, b.countMax), 0),
                    loop_limit = (uint)Mathf.Max(b.loopLimit, 0),
                    probability = Mathf.Clamp01(b.probability),
                });
            }
            d.burst_count = (uint)burstCount;

            Range(ref d.lifetime_min, ref d.lifetime_max, Mathf.Max(e.lifetimeMin, 0f), Mathf.Max(e.lifetimeMax, 0.001f));
            Range(ref d.mass_min, ref d.mass_max, Mathf.Max(e.massMin, 0f), Mathf.Max(e.massMax, 0f));
            Range(ref d.rotation_min, ref d.rotation_max, e.rotationMin * Mathf.Deg2Rad, e.rotationMax * Mathf.Deg2Rad);
            Range(ref d.rotation_rate_min, ref d.rotation_rate_max, e.rotationRateMin * Mathf.Deg2Rad, e.rotationRateMax * Mathf.Deg2Rad);
            Color lo = e.colorMin.linear, hi = e.colorMax.linear;
            for (int i = 0; i < 4; i++)
            {
                d.color_min[i] = e.uniformColor ? lo[i] : Mathf.Min(lo[i], hi[i]);
                d.color_max[i] = e.uniformColor ? hi[i] : Mathf.Max(lo[i], hi[i]);
            }
            Set(d.size_min, Vector2.Min(e.sizeMin, e.sizeMax));
            Set(d.size_max, Vector2.Max(e.sizeMin, e.sizeMax));
            Range(d.mesh_scale_min, d.mesh_scale_max, e.meshScaleMin, e.meshScaleMax);
            Range(d.mesh_rotation_rate_min, d.mesh_rotation_rate_max, e.meshSpinMin * Mathf.Deg2Rad, e.meshSpinMax * Mathf.Deg2Rad);

            d.shape.type = (uint)e.shape.type;
            d.shape.flags = e.shape.surfaceOnly ? AgesVfxH.AGES_VFX_SHAPE_SURFACE_ONLY : 0u;
            Set(d.shape.size, Vector3.Max(e.shape.size, Vector3.zero));
            Set(d.shape.offset, e.shape.offset);
            Set(d.shape.axis, e.shape.axis.sqrMagnitude > 1e-8f ? e.shape.axis.normalized : Vector3.up);

            Range(d.velocity_min, d.velocity_max, e.velocityMin, e.velocityMax);
            Set(d.cone_axis, e.coneAxis.sqrMagnitude > 1e-8f ? e.coneAxis.normalized : Vector3.up);
            Range(ref d.cone_speed_min, ref d.cone_speed_max, e.coneSpeedMin, e.coneSpeedMax);
            Set(d.point_origin, e.pointOrigin);
            Range(ref d.point_speed_min, ref d.point_speed_max, e.pointSpeedMin, e.pointSpeedMax);

            Set(d.gravity, e.gravity);
            Range(ref d.drag_min, ref d.drag_max, Mathf.Max(e.dragMin, 0f), Mathf.Max(e.dragMax, 0f));
            Range(d.acceleration_min, d.acceleration_max, e.accelerationMin, e.accelerationMax);

            if (e.useColorOverLife) d.color_curve = AddCurve(curves, t => e.colorOverLife.Evaluate(t).linear);
            if (e.useSizeOverLife)
                d.size_curve = AddCurve(curves, t => { float s = e.sizeOverLife.Evaluate(t); return new Color(s, s, 1, 1); });
            if (e.useSizeBySpeed)
                d.size_speed_curve = AddCurve(curves, t => { float s = e.sizeBySpeed.Evaluate(t); return new Color(s, s, 1, 1); });
            if (e.useMeshScaleOverLife)
                d.mesh_scale_curve = AddCurve(curves, t => { float s = e.meshScaleOverLife.Evaluate(t); return new Color(s, s, s, 1); });
            Range(ref d.size_speed_min, ref d.size_speed_max, e.sizeBySpeedMin, e.sizeBySpeedMax);

            Set(d.facing_axis, e.facingAxis.sqrMagnitude > 1e-8f ? e.facingAxis.normalized : Vector3.up);
            Set(d.bounds_min, e.bounds.min);
            Set(d.bounds_max, e.bounds.max);
            return d;
        }
    }
}
