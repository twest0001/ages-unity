// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// A HUD, a pause menu with a settings panel, and a hold-to-confirm modal, built
// in code. Put it on the object that has the UI Flow Player.
using Ages.UiFlow;
using UnityEngine;
using UnityEngine.UIElements;

[DefaultExecutionOrder(-600)] // before the player enables, so it finds the action set
[RequireComponent(typeof(AgesUiFlowPlayer))]
public class MenuFlowSample : MonoBehaviour
{
    AgesUiFlowPlayer m_Player;
    ActionBar m_Bar;
    UiScreen m_Pause;

    void Awake()
    {
        m_Player = GetComponent<AgesUiFlowPlayer>();
        if (m_Player.actions != null) return;
        var set = ScriptableObject.CreateInstance<UiActionSet>();
        set.name = "MenuFlowActions";
        set.actions.Add(Action("Back", "Back", UiKeys.Escape, UiKeys.PadEast, 0f, true));
        set.actions.Add(Action("Pause", "Pause", "kb/p", UiKeys.PadStart, 0f, false));
        set.actions.Add(Action("Confirm", "Quit", UiKeys.Enter, UiKeys.PadSouth, 0.75f, false));
        m_Player.actions = set;
    }

    static UiAction Action(string name, string label, string key, string pad, float hold, bool back)
    {
        var action = new UiAction { name = name, displayName = label, isBack = back };
        action.keys.Add(new UiActionKey { key = key, inputType = UiInputType.KeyboardAndMouse, holdTime = hold, rollbackTime = 0.25f });
        action.keys.Add(new UiActionKey { key = pad, inputType = UiInputType.Gamepad, holdTime = hold, rollbackTime = 0.25f });
        return action;
    }

    void Start()
    {
        var hud = Make("Hud", UiInputMode.Game, false);
        hud.Root.Add(new Label("Press P or Start to pause"));
        m_Player.Push("Game", hud);
        // No screen: this one listens whatever is active, while the game has input.
        m_Player.Bind(null, "Pause", OpenPause, showInBar: false, mode: UiInputMode.Game);
        m_Bar = new ActionBar();
        m_Bar.style.position = Position.Absolute;
        m_Bar.style.right = 24;
        m_Bar.style.bottom = 24;
        m_Bar.Bind(m_Player);
    }

    void LateUpdate()
    {
        // The player adds its layers in its first Update; the bar goes in front.
        var root = m_Player.document != null ? m_Player.document.rootVisualElement : null;
        if (root == null || m_Bar == null || m_Bar.parent == root) return;
        root.Add(m_Bar);
    }

    UiScreen Make(string name, UiInputMode mode, bool back)
    {
        var asset = ScriptableObject.CreateInstance<UiScreenAsset>();
        asset.name = name;
        asset.inputMode = mode;
        asset.backHandler = back;
        asset.modal = name == "Confirm";
        var screen = m_Player.CreateScreen(asset);
        // The player drops released screens; the asset made for it goes too.
        screen.Released += _ => Destroy(asset);
        return screen;
    }

    static VisualElement Panel(UiScreen screen, string title)
    {
        var panel = new VisualElement();
        panel.style.alignSelf = Align.Center;
        panel.style.marginTop = 80;
        panel.style.minWidth = 320;
        panel.style.backgroundColor = new Color(0.1f, 0.1f, 0.12f, 0.95f);
        panel.style.paddingBottom = panel.style.paddingTop = panel.style.paddingLeft = panel.style.paddingRight = 16;
        panel.Add(new Label(title));
        screen.Root.Add(panel);
        return panel;
    }

    void OpenPause()
    {
        if (m_Pause != null) return;
        m_Pause = Make("Pause", UiInputMode.Menu, true);
        var pause = m_Pause;
        var panel = Panel(pause, "Paused");
        var side = new VisualElement();
        panel.Add(new Button(() => OpenSettings(pause, side)) { text = "Settings" });
        panel.Add(new Button(OpenConfirm) { text = "Quit" });
        panel.Add(side);
        pause.Released += _ => m_Pause = null;
        m_Player.Push("Menu", pause);
    }

    // A child screen: Back closes it first, then the pause menu.
    void OpenSettings(UiScreen parent, VisualElement into)
    {
        if (into.childCount > 0) return;
        var settings = Make("Settings", UiInputMode.Menu, true);
        settings.Root.style.position = Position.Relative; // inside the pause panel, not over it
        Panel(settings, "Settings").Add(new Toggle("Subtitles"));
        settings.Deactivated += s => s.Root.schedule.Execute(() => { if (!s.IsActive) m_Player.DestroyScreen(s); });
        m_Player.Attach(parent, settings, into);
    }

    void OpenConfirm()
    {
        var confirm = Make("Confirm", UiInputMode.Menu, true);
        Panel(confirm, "Quit the game? Hold to confirm.");
        m_Player.Bind(confirm, "Confirm", () => Debug.Log("Quit confirmed."));
        m_Player.Push("Modal", confirm);
    }
}
