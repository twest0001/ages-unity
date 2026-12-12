// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Linq;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.Ability.EditorTools
{
    static class SceneMenus
    {
        [MenuItem("GameObject/AGES/Abilities/Ability World", false, 10)]
        internal static void CreateWorld(MenuCommand command)
        {
            var go = new GameObject("Ability World");
            var host = go.AddComponent<AbilityWorldHost>();
            host.database = AbilityProject.Find<AbilityDatabase>().FirstOrDefault();
            GameObjectUtility.SetParentAndAlign(go, command?.context as GameObject);
            AgesUndo.Created(go, "Create Ability World");
            Selection.activeGameObject = go;
        }

        [MenuItem("GameObject/AGES/Abilities/Ability Actor", false, 11)]
        static void CreateActor(MenuCommand command)
        {
            // A new actor works at once: it needs a world in the scene and an attribute schema.
            if (AgesFixes.FindInScene<AbilityWorldHost>() == null) CreateWorld(null);
            var go = GameObject.CreatePrimitive(PrimitiveType.Capsule);
            go.name = "Ability Actor";
            var actor = go.AddComponent<AbilityActor>();
            actor.schema = AbilityProject.Find<AttributeSchema>().FirstOrDefault()
                ?? AgesFixes.CreateAsset<AttributeSchema>("Abilities");
            GameObjectUtility.SetParentAndAlign(go, command.context as GameObject);
            AgesUndo.Created(go, "Create Ability Actor");
            Selection.activeGameObject = go;
        }
    }
}
