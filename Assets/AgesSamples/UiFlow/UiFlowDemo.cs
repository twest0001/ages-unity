// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// UI flow demo: the Menu Flow sample (HUD, pause menu with a child settings
// screen, hold-to-confirm modal) driven by a timed script of key presses, over
// a small 3D scene. A caption says what each step does; checks run on the way.
using System;
using System.Collections.Generic;
using Ages.UiFlow;
using UnityEngine;
using UnityEngine.UIElements;

[DefaultExecutionOrder(-600)] // before the player enables, so it finds the action set
[RequireComponent(typeof(AgesUiFlowPlayer))]
public class UiFlowDemo : MonoBehaviour
{
    public const float Seconds = 29f;
    public Camera view;
    public Transform spinner;
    public readonly List<(bool ok, string what)> results = new List<(bool, string)>();

    AgesUiFlowPlayer m_Player;
    ActionBar m_Bar;
    Label m_Caption, m_Status;
    UiScreen m_Pause, m_Confirm;
    VisualElement m_Side;
    bool m_Confirmed;
    float m_Time;
    int m_Next;
    readonly List<(float t, Action run)> m_Steps = new List<(float, Action)>();

    void Awake()
    {
        m_Player = GetComponent<AgesUiFlowPlayer>();
        var set = ScriptableObject.CreateInstance<UiActionSet>();
        set.name = "UiFlowDemoActions";
        set.actions.Add(Act("Back", "Back", UiKeys.Escape, UiKeys.PadEast, 0f, true));
        set.actions.Add(Act("Pause", "Pause", "kb/p", UiKeys.PadStart, 0f, false));
        set.actions.Add(Act("Confirm", "Quit", UiKeys.Enter, UiKeys.PadSouth, 0.75f, false));
        m_Player.actions = set;
    }

    static UiAction Act(string name, string label, string key, string pad, float hold, bool back)
    {
        var action = new UiAction { name = name, displayName = label, isBack = back };
        action.keys.Add(new UiActionKey { key = key, inputType = UiInputType.KeyboardAndMouse, holdTime = hold, rollbackTime = 0.25f });
        action.keys.Add(new UiActionKey { key = pad, inputType = UiInputType.Gamepad, holdTime = hold, rollbackTime = 0.25f });
        return action;
    }

    void Start()
    {
        var hud = Make("Hud", UiInputMode.Game, false);
        var hudLabel = new Label("Game HUD (Game layer)");
        hudLabel.style.color = Color.white;
        hudLabel.style.marginTop = 70;
        hudLabel.style.marginLeft = 16;
        hud.Root.Add(hudLabel);
        m_Player.Push("Game", hud);
        m_Player.Bind(null, "Pause", OpenPause, showInBar: false, mode: UiInputMode.Game);
        m_Bar = new ActionBar();
        m_Bar.style.position = Position.Absolute;
        m_Bar.style.right = 24;
        m_Bar.style.bottom = 24;
        m_Bar.style.color = Color.white;
        m_Bar.style.fontSize = 15;
        m_Bar.style.backgroundColor = new Color(0f, 0f, 0f, 0.62f);
        m_Bar.style.paddingLeft = m_Bar.style.paddingRight = 12;
        m_Bar.style.paddingTop = m_Bar.style.paddingBottom = 6;
        m_Bar.Bind(m_Player);
        BuildScript();
    }

    // ---- the script ---------------------------------------------------------

    void BuildScript()
    {
        void At(float t, Action a) => m_Steps.Add((t, a));
        void Check(Func<bool> Expect, string what) => results.Add((Expect(), what));
        void Tap(string key, UiInputType type)
        {
            m_Player.SendKey(key, type, true);
            m_Player.SendKey(key, type, false);
        }
        var kb = UiInputType.KeyboardAndMouse;
        At(0.3f, () => Say("Game layer: the HUD is shown and game input is live. The cube spins."));
        At(2.0f, () => { Say("P pressed: Pause screen pushed on the Menu layer. Game input is blocked."); Tap("kb/p", kb); });
        At(2.6f, () => Check(() => m_Pause != null && m_Player.GameInputBlocked, "P opens Pause and blocks game input"));
        At(5.0f, () => { Say("Settings opens as a child screen inside Pause."); OpenSettings(m_Pause, m_Side); });
        At(5.6f, () => Check(() => m_Side.childCount > 0, "Settings child screen is attached"));
        At(8.0f, () => { Say("Back (Esc): the deepest screen closes first, Settings."); Tap(UiKeys.Escape, kb); });
        At(8.7f, () => Check(() => m_Side.childCount == 0 && m_Pause != null, "Back closes Settings, Pause stays"));
        At(10.0f, () => { Say("Back (Esc) again: Pause closes and game input returns."); Tap(UiKeys.Escape, kb); });
        At(10.7f, () => Check(() => m_Pause == null && !m_Player.GameInputBlocked, "Back closes Pause, game input returns"));
        At(12.0f, () => { Say("P again, then Quit opens a modal screen."); Tap("kb/p", kb); });
        At(14.0f, () => OpenConfirm());
        At(14.6f, () => Check(() => m_Confirm != null, "Quit modal is open"));
        At(16.0f, () => { Say("Enter held for under a second, then released early: the hold is aborted."); m_Player.SendKey(UiKeys.Enter, kb, true); });
        At(16.4f, () => m_Player.SendKey(UiKeys.Enter, kb, false));
        At(17.2f, () => Check(() => !m_Confirmed && m_Confirm != null, "Early release does not confirm"));
        At(18.5f, () => { Say("Enter held the full time: the hold completes and Quit is confirmed."); m_Player.SendKey(UiKeys.Enter, kb, true); });
        At(19.6f, () => m_Player.SendKey(UiKeys.Enter, kb, false));
        At(20.0f, () => Check(() => m_Confirmed, "Full hold confirms"));
        At(21.0f, () => { Say("Back closes the modal, then Pause."); Tap(UiKeys.Escape, kb); });
        At(22.0f, () => Check(() => m_Confirm == null && m_Pause != null, "Back closes the modal first"));
        At(23.0f, () => Tap(UiKeys.Escape, kb));
        At(23.7f, () => Check(() => m_Pause == null && !m_Player.GameInputBlocked, "Back closes Pause"));
        At(24.5f, () => { Say("A gamepad button arrives: prompts switch to gamepad. Start pauses."); Tap(UiKeys.PadStart, UiInputType.Gamepad); });
        At(25.3f, () => Check(() => m_Pause != null && m_Player.InputType == UiInputType.Gamepad, "Gamepad input switches the input type"));
        At(27.0f, () => { Say("East button: Back."); Tap(UiKeys.PadEast, UiInputType.Gamepad); });
        At(27.8f, () => Check(() => m_Pause == null && !m_Player.GameInputBlocked, "Gamepad Back closes Pause"));
    }

    void Say(string text)
    {
        if (m_Caption != null) m_Caption.text = text;
        Debug.Log("uiflow demo: " + text);
    }

    // ---- frame --------------------------------------------------------------

    void Update()
    {
        m_Time += Time.deltaTime;
        if (spinner != null && !m_Player.GameInputBlocked)
        {
            spinner.Rotate(0f, 70f * Time.deltaTime, 0f, Space.World);
            var p = spinner.position;
            p.y = 1.3f + 0.25f * Mathf.Sin(m_Time * 2f);
            spinner.position = p;
        }
        while (m_Next < m_Steps.Count && m_Time >= m_Steps[m_Next].t) m_Steps[m_Next++].run();
        if (m_Status != null)
            m_Status.text = $"Input: {m_Player.InputType}    Game input: {(m_Player.GameInputBlocked ? "BLOCKED" : "live")}";
    }

    void LateUpdate()
    {
        var root = m_Player.document != null ? m_Player.document.rootVisualElement : null;
        if (root == null || m_Bar == null || m_Bar.parent == root) return;
        m_Caption = Strip(root, 16, true);
        m_Status = Strip(root, 16, false);
        root.Add(m_Bar);
    }

    static Label Strip(VisualElement root, float margin, bool top)
    {
        var label = new Label();
        label.style.position = Position.Absolute;
        label.style.left = margin;
        if (top) label.style.top = margin; else label.style.bottom = margin;
        label.style.unityFontStyleAndWeight = FontStyle.Bold;
        label.style.fontSize = 15;
        label.style.color = Color.white;
        label.style.backgroundColor = new Color(0f, 0f, 0f, 0.62f);
        label.style.paddingLeft = label.style.paddingRight = 10;
        label.style.paddingTop = label.style.paddingBottom = 6;
        label.pickingMode = PickingMode.Ignore;
        root.Add(label);
        return label;
    }

    // ---- the Menu Flow sample's screens --------------------------------------

    UiScreen Make(string name, UiInputMode mode, bool back)
    {
        var asset = ScriptableObject.CreateInstance<UiScreenAsset>();
        asset.name = name;
        asset.inputMode = mode;
        asset.backHandler = back;
        asset.modal = name == "Confirm";
        var screen = m_Player.CreateScreen(asset);
        screen.Released += _ => Destroy(asset);
        return screen;
    }

    static VisualElement Panel(UiScreen screen, string title, float top = 80)
    {
        var panel = new VisualElement();
        panel.style.alignSelf = Align.Center;
        panel.style.marginTop = top;
        panel.style.color = Color.white;
        panel.style.fontSize = 16;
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
        m_Side = new VisualElement();
        panel.Add(new Button(() => OpenSettings(pause, m_Side)) { text = "Settings" });
        panel.Add(new Button(OpenConfirm) { text = "Quit" });
        panel.Add(m_Side);
        pause.Released += _ => m_Pause = null;
        m_Player.Push("Menu", pause);
    }

    void OpenSettings(UiScreen parent, VisualElement into)
    {
        if (parent == null || into.childCount > 0) return;
        var settings = Make("Settings", UiInputMode.Menu, true);
        settings.Root.style.position = Position.Relative;
        Panel(settings, "Settings").Add(new Toggle("Subtitles"));
        settings.Deactivated += s => s.Root.schedule.Execute(() => { if (!s.IsActive) m_Player.DestroyScreen(s); });
        m_Player.Attach(parent, settings, into);
    }

    void OpenConfirm()
    {
        if (m_Confirm != null) return;
        m_Confirm = Make("Confirm", UiInputMode.Menu, true);
        Panel(m_Confirm, "Quit the game? Hold Enter to confirm.", 330);
        m_Confirm.Released += _ => m_Confirm = null;
        m_Player.Bind(m_Confirm, "Confirm", () => { m_Confirmed = true; Debug.Log("Quit confirmed."); });
        m_Player.Push("Modal", m_Confirm);
    }
}
