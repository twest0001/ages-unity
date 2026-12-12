// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEditor;
using UnityEngine.UIElements;

namespace Ages.EditorTools
{
    /// <summary>Lists every ages_swap_report of this editor session (since the last script reload).</summary>
    public sealed class SwapHistoryWindow : EditorWindow
    {
        ScrollView _list;
        VisualElement _buttons;

        [MenuItem("Window/AGES/Core/Swap History")]
        public static void Open() => GetWindow<SwapHistoryWindow>("AGES Swap History");

        public void CreateGUI()
        {
            var watch = new Toggle("Watch native/out for new builds") { value = HotSwapWatcher.Enabled };
            watch.RegisterValueChangedCallback(e => HotSwapWatcher.Enabled = e.newValue);
            rootVisualElement.Add(watch);
            _buttons = new VisualElement { style = { flexDirection = FlexDirection.Row, flexWrap = Wrap.Wrap } };
            rootVisualElement.Add(_buttons);
            _list = new ScrollView { style = { flexGrow = 1 } };
            rootVisualElement.Add(_list);
            HotSwap.Swapped += OnSwapped;
            Rebuild();
        }

        void OnDisable() => HotSwap.Swapped -= OnSwapped;

        void OnSwapped(SwapRecord _) => Rebuild();

        void Rebuild()
        {
            _buttons.Clear();
            foreach (var h in SystemHandle.All)
            {
                if (!h.IsAttached) continue;
                string name = h.Name;
                _buttons.Add(new Button(() => HotSwap.Request(name)) { text = $"Swap {name}" });
                var revert = new Button(() => { HotSwap.Revert(name); }) { text = $"Revert {name}" };
                revert.SetEnabled(HotSwap.CanRevert(name));
                _buttons.Add(revert);
            }
            _list.Clear();
            for (int i = HotSwap.History.Count - 1; i >= 0; i--)
            {
                var r = HotSwap.History[i];
                var p = r.Report;
                string head = $"{r.Time:HH:mm:ss}  {r.System}  {(r.Succeeded ? "OK" : "FAILED: " + AgesCore.ResultName(p.result))}" +
                              $"  gen {p.generation}  {r.Milliseconds:F2} ms";
                var item = new Foldout { text = head, value = i == HotSwap.History.Count - 1 };
                item.Add(new Label($"build: {r.BuildId}\nfrom: {r.Path}\nstage reached: {p.stage}\n" +
                                   $"state: {p.state_bytes} bytes, schema {p.old_schema} -> {p.new_schema}\n" +
                                   $"old image unloaded: {p.old_unloaded}, leaked: {p.old_leaked_bytes} bytes"));
                _list.Add(item);
            }
            if (HotSwap.History.Count == 0) _list.Add(new Label("No swaps yet."));
        }
    }
}
