// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.UIElements;
using UnityEditor.UIElements;

namespace Ages.Physics.EditorTools
{
    /// <summary>Project Settings > AGES > Physics: the project's collision settings asset.</summary>
    static class PhysicsProjectSettings
    {
        const string Key = "com.twest.ages.physics.collisionSettings";
        const string AssetName = "AgesProjectCollisionSettings";

        [InitializeOnLoadMethod]
        static void Load()
        {
            if (EditorBuildSettings.TryGetConfigObject(Key, out AgesCollisionSettings settings)) AgesCollisionSettings.ProjectDefault = settings;
        }

        public static void Assign(AgesCollisionSettings settings)
        {
            var preloaded = PlayerSettings.GetPreloadedAssets().Where(a => a != null && !(a is AgesCollisionSettings)).ToList();
            if (settings != null)
            {
                EditorBuildSettings.AddConfigObject(Key, settings, true);
                preloaded.Add(settings);
            }
            else EditorBuildSettings.RemoveConfigObject(Key);
            PlayerSettings.SetPreloadedAssets(preloaded.ToArray());
            AgesCollisionSettings.ProjectDefault = settings;
        }

        public static AgesCollisionSettings Create()
        {
            var settings = ScriptableObject.CreateInstance<AgesCollisionSettings>();
            string path = Ages.EditorKit.AgesPaths.Unique(Ages.EditorKit.AgesPaths.Shared("Physics"), AssetName);
            AssetDatabase.CreateAsset(settings, path);
            AssetDatabase.SaveAssets();
            Assign(settings);
            return settings;
        }

        [SettingsProvider]
        static SettingsProvider Provider() => new SettingsProvider("Project/AGES/Physics", SettingsScope.Project)
        {
            keywords = new[] { "AGES", "physics", "collision", "channel", "preset" },
            activateHandler = (_, root) =>
            {
                Ages.EditorKit.AgesStyles.Apply(root);
                PhysicsStyles.Apply(root);
                var title = new Label("AGES Physics");
                title.AddToClassList("ages-header__title");
                root.Add(title);
                root.Add(PhysicsStyles.Banner("The AGES physics world is separate from Unity's: its channels and presets are set here, not in the layer matrix."));
                var field = new ObjectField("Collision settings")
                {
                    objectType = typeof(AgesCollisionSettings), value = AgesCollisionSettings.ProjectDefault, allowSceneObjects = false,
                };
                field.RegisterValueChangedCallback(e => Assign(e.newValue as AgesCollisionSettings));
                root.Add(field);
                var create = new Button(() => field.value = Create()) { text = "Create settings asset" };
                root.Add(create);
            },
        };
    }
}
