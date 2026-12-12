// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using UnityEditor;
using UnityEngine;

namespace Ages.Gameplay.Editor
{
    /// <summary>Cooks and registers one asset of each kind (acceptance GP-D-1).</summary>
    public static class GameplayValidate
    {
        [MenuItem("Tools/AGES/Gameplay/Validate")]
        public static void Run()
        {
            try
            {
                GameplaySystem.Open();
                var condition = ScriptableObject.CreateInstance<ConditionQueryAsset>();
                condition.slots.Add(new ContextSlot());
                condition.conditions.Add(new Condition());
                var preset = ScriptableObject.CreateInstance<TargetingPresetAsset>();
                preset.tasks.Add(new AreaSelection());
                preset.tasks.Add(new DistanceSort());
                var interaction = ScriptableObject.CreateInstance<InteractionAsset>();
                interaction.behaviorId = 1;
                var slots = ScriptableObject.CreateInstance<ObjectSlotsAsset>();
                slots.slots.Add(new ObjectSlot());
                foreach (var asset in new GameplayAsset[] { condition, preset, interaction, slots })
                {
                    asset.Register();
                    GameplaySystem.UnregisterAsset(asset.Id);
                    UnityEngine.Object.DestroyImmediate(asset);
                }
                const ulong BatchId = 0x6770766131UL;
                GameplaySystem.RegisterAsset(BatchId, new CopyBatchBuilder().Add(0, 0, 1, 0, AgesGplayDefsH.AGES_GPLAY_COPY_PLAIN, 4).Build(2));
                GameplaySystem.UnregisterAsset(BatchId);
                Debug.Log("AGES-PASS GP-D-1");
            }
            catch (Exception e)
            {
                Debug.LogError($"AGES-FAIL GP-D-1 {e.Message}");
            }
        }
    }
}
