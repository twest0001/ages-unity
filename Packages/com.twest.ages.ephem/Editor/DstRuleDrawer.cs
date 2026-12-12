// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Globalization;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.Ephem.Editor
{
    /// <summary>A daylight saving rule as a sentence ("2nd Sunday of March") above only the fields it uses.</summary>
    [CustomPropertyDrawer(typeof(DstRule))]
    sealed class DstRuleDrawer : PropertyDrawer
    {
        public override VisualElement CreatePropertyGUI(SerializedProperty property)
        {
            var kind = property.FindPropertyRelative("kind");
            var nth = property.FindPropertyRelative("nth");
            var weekday = property.FindPropertyRelative("weekday");
            var day = property.FindPropertyRelative("dayOfMonth");
            var month = property.FindPropertyRelative("month");

            var root = new Foldout { value = false };
            var nthField = new PropertyField(nth);
            var weekdayField = new PropertyField(weekday);
            var dayField = new PropertyField(day);
            root.Add(new PropertyField(kind));
            root.Add(nthField);
            root.Add(weekdayField);
            root.Add(dayField);
            root.Add(new PropertyField(month));

            string label = property.displayName;
            void Update()
            {
                var k = (DstRuleKind)kind.enumValueIndex;
                Show(nthField, k == DstRuleKind.NthWeekday);
                Show(weekdayField, k != DstRuleKind.FixedDate);
                Show(dayField, k == DstRuleKind.FixedDate);
                string m = CultureInfo.InvariantCulture.DateTimeFormat.GetMonthName(Mathf.Clamp(month.intValue, 1, 12));
                var w = (DstWeekday)weekday.enumValueIndex;
                string when = k == DstRuleKind.NthWeekday ? $"{Ordinal(Mathf.Clamp(nth.intValue, 1, 5))} {w} of {m}"
                    : k == DstRuleKind.LastWeekday ? $"last {w} of {m}"
                    : $"{day.intValue} {m}";
                root.text = $"{label}: {when}";
            }

            Update();
            root.TrackPropertyValue(property, _ => Update());
            return root;
        }

        static void Show(VisualElement element, bool on) =>
            element.style.display = on ? DisplayStyle.Flex : DisplayStyle.None;

        static string Ordinal(int n) => n == 1 ? "1st" : n == 2 ? "2nd" : n == 3 ? "3rd" : n + "th";
    }
}
