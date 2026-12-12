// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Dialog;
using UnityEngine;
using UnityEngine.UIElements;

/// <summary>A line and its choice buttons, drawn into the UIDocument on this object.</summary>
[RequireComponent(typeof(UIDocument))]
public sealed class DialogueSampleView : MonoBehaviour
{
    public DialogueRunner runner;

    VisualElement _panel, _buttons;
    Label _speaker, _text;

    void OnEnable()
    {
        if (runner == null) runner = GetComponent<DialogueRunner>();
        _panel = new VisualElement();
        _panel.style.position = Position.Absolute;
        _panel.style.left = _panel.style.right = _panel.style.bottom = 24;
        _panel.style.paddingLeft = _panel.style.paddingRight = _panel.style.paddingTop = _panel.style.paddingBottom = 16;
        _panel.style.backgroundColor = new Color(0.08f, 0.08f, 0.1f, 0.92f);
        _speaker = new Label();
        _speaker.style.unityFontStyleAndWeight = FontStyle.Bold;
        _speaker.style.color = new Color(1f, 0.82f, 0.4f);
        _text = new Label();
        _text.style.whiteSpace = WhiteSpace.Normal;
        _text.style.color = Color.white;
        _text.style.marginBottom = 8;
        _buttons = new VisualElement();
        _panel.Add(_speaker);
        _panel.Add(_text);
        _panel.Add(_buttons);
        _panel.style.display = DisplayStyle.None;
        GetComponent<UIDocument>().rootVisualElement.Add(_panel);

        runner.LineShown += Show;
        runner.ChoicesChanged += Offer;
        runner.Ended += Hide;
    }

    void OnDisable()
    {
        _panel?.RemoveFromHierarchy();
        if (runner == null) return;
        runner.LineShown -= Show;
        runner.ChoicesChanged -= Offer;
        runner.Ended -= Hide;
    }

    void Show(DialogueLine line)
    {
        _panel.style.display = DisplayStyle.Flex;
        _speaker.text = line.speaker;
        _text.text = line.text;
    }

    void Offer(IReadOnlyList<DialogueOption> options)
    {
        _buttons.Clear();
        foreach (var option in options)
        {
            int index = option.index;
            var button = new Button(() => runner.Choose(index)) { text = option.isContinue ? "Continue" : option.text };
            button.SetEnabled(option.available);
            _buttons.Add(button);
        }
        if (_buttons.childCount > 0) _buttons[0].schedule.Execute(() => _buttons.Q<Button>()?.Focus());
    }

    void Hide(DialogueEndReason reason) => _panel.style.display = DisplayStyle.None;
}
