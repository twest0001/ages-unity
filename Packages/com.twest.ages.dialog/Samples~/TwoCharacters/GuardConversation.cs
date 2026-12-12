// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Dialog;
using UnityEngine;

/// <summary>
/// Builds a short conversation between a guard and a traveller in code and starts
/// it. Add to an empty GameObject with a DialogueSampleView. In a game, author a
/// Dialogue asset instead and assign it to the runner.
/// </summary>
[RequireComponent(typeof(DialogueRunner))]
public sealed class GuardConversation : MonoBehaviour
{
    [Tooltip("Coins the traveller starts with; the toll is 10.")]
    public int gold = 25;

    DialogueAsset _asset;

    void Start()
    {
        _asset = Build();
        var runner = GetComponent<DialogueRunner>();
        runner.asset = _asset;
        runner.SetInt("gold", gold);
        runner.StartDialogue("start");
    }

    void OnDestroy()
    {
        GetComponent<DialogueRunner>().Release();
        if (_asset != null) Destroy(_asset);
    }

    static DialogueAsset Build()
    {
        var asset = ScriptableObject.CreateInstance<DialogueAsset>();
        asset.name = "Guard at the gate";
        asset.Id = 0x4167657347756131UL;
        asset.variables.Add(new DialogueAsset.Variable { name = "gold", type = DialogueVariableType.Int });

        DialogueAsset.Node Line(string speaker, string text)
        {
            var node = asset.AddNode(DialogueNodeKind.Line);
            node.speaker = speaker;
            node.text = text;
            return node;
        }

        void Pick(DialogueAsset.Node node, string text) => node.choices.Add(new DialogueAsset.Choice { text = text });

        var halt = Line("Guard", "Halt. State your business.");
        var trade = Line("Guard", "A trader, are you? The toll is ten coins.");
        Pick(trade, "I'm here to trade.");
        var bye = Line("Traveller", "On second thought, I'll go the long way.");
        Pick(bye, "Never mind.");
        var paid = Line("Guard", "That will do. Through you go.");
        Pick(paid, "Here are ten coins.");
        paid.requirements.Add(new DialogueAsset.Requirement
        {
            variable = "gold", op = DialogueCompare.GreaterOrEqual, value = 10,
            onFail = DialogueFailMode.ShowUnavailable,
        });
        paid.effects.Add(new DialogueAsset.Effect { kind = DialogueEffectKind.Add, variable = "gold", value = -10 });
        var back = asset.AddNode(DialogueNodeKind.ReturnToStart);
        Pick(back, "Say that again?");

        halt.links.AddRange(new[] { trade.id, bye.id });
        trade.links.AddRange(new[] { paid.id, back.id, bye.id });

        var start = new DialogueAsset.Entry { name = "start" };
        start.links.Add(halt.id);
        asset.entries.Add(start);
        asset.Invalidate();
        return asset;
    }
}
