// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.EditorKit;
using Ages.Physics.Demo;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine.UIElements;

namespace Ages.Physics.EditorTools
{
    [CustomEditor(typeof(AgesPhysicsDemo))]
    public sealed class AgesPhysicsDemoEditor : PhysicsInspector
    {
        protected override string BannerText => "AGES Physics sample — press Play to build the scene.";

        protected override void BuildFields(VisualElement body)
        {
            body.Add(Field("scenario"));
            var count = Field("bodyCount");
            var ball = Field("ballAt");
            var paddle = Field("movePaddle");
            var swap = Field("swapAt");
            body.Add(count);
            body.Add(ball);
            body.Add(paddle);
            body.Add(swap);
            var scenario = serializedObject.FindProperty("scenario");
            void Show()
            {
                var s = (AgesDemoScenario)scenario.enumValueIndex;
                count.style.display = s == AgesDemoScenario.Pile ? DisplayStyle.Flex : DisplayStyle.None;
                ball.style.display = s == AgesDemoScenario.Stacking ? DisplayStyle.Flex : DisplayStyle.None;
                paddle.style.display = s == AgesDemoScenario.Coexistence ? DisplayStyle.Flex : DisplayStyle.None;
                swap.style.display = s == AgesDemoScenario.HotSwap ? DisplayStyle.Flex : DisplayStyle.None;
            }
            body.TrackPropertyValue(scenario, _ => Show());
            Show();
        }
    }
}
