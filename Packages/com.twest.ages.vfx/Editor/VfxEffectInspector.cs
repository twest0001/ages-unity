// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Vfx.Editor
{
    /// <summary>Effect asset inspector: the emitters, with problems listed above them.</summary>
    [CustomEditor(typeof(VfxEffect))]
    public sealed class VfxEffectInspector : AgesInspector
    {
        protected override void BuildBody(VisualElement body)
        {
            AddFields(body);
            body.TrackSerializedObjectValue(serializedObject, _ =>
            {
                ((VfxEffect)target).NotifyChanged();
                Revalidate();
            });
        }

        protected override IEnumerable<AgesIssue> Validate(Object target) => VfxChecks.Check((VfxEffect)target);
    }

    static class VfxChecks
    {
        public static IEnumerable<AgesIssue> Check(VfxEffect effect)
        {
            if (VfxCooker.Cook(effect, out string error) == null)
            {
                yield return AgesIssue.Error(error, effect);
                yield break;
            }
            foreach (var e in effect.emitters)
            {
                if (e == null || !e.enabled) continue;
                if (e.rateMax <= 0f && e.bursts.Count == 0)
                    yield return AgesIssue.Warning($"{e.name}: no spawn rate and no bursts, so it emits nothing: raise Rate, or add a burst.", effect);
                if (e.renderer == VfxRenderer.Mesh && e.mesh == null)
                    yield return AgesIssue.Error($"{e.name}: mesh renderer without a mesh: assign a Mesh, or choose another renderer type.", effect);
                if (e.rateMax * e.lifetimeMax > e.maxParticles)
                    yield return AgesIssue.Warning(
                        $"{e.name}: about {Mathf.CeilToInt(e.rateMax * e.lifetimeMax)} live particles at full rate, " +
                        $"above Max Particles ({e.maxParticles}).", effect)
                        .WithFix("Raise Max Particles to fit", () => AgesUndo.Modify(effect, "Raise max particles", () => e.maxParticles = Mathf.Min(1048576, Mathf.CeilToInt(e.rateMax * e.lifetimeMax))));
                if (e.simulation == VfxSimTarget.Gpu && !SystemInfo.supportsComputeShaders)
                    yield return AgesIssue.Warning($"{e.name}: this device has no compute shaders: set Simulation to CPU, or use a graphics API with compute shaders.", effect);
            }
        }
    }
}
