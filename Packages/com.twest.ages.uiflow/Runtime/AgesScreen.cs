// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;
using UnityEngine.Events;

namespace Ages.UiFlow
{
    /// <summary>A screen authored in the scene.</summary>
    [DefaultExecutionOrder(-400)]
    [AddComponentMenu("AGES/UI Flow/Screen")]
    [UnityEngine.Icon("Packages/com.twest.ages.uiflow/Editor/Icons/AgesUiflowComponent.png")]
    public class AgesScreen : MonoBehaviour
    {
        [Tooltip("UI flow player that owns the layers and input for this screen.")]
        public AgesUiFlowPlayer player;
        [Tooltip("Screen asset that defines how this screen behaves.")]
        public UiScreenAsset screen;
        [Tooltip("Name of the layer the screen is pushed onto when it opens.")]
        public string layer = "Menu";
        [Tooltip("Open the screen as soon as the scene starts.")]
        public bool openOnStart;
        [Tooltip("Raised when the screen becomes the active one.")]
        public UnityEvent onActivated = new UnityEvent();
        [Tooltip("Raised when the screen stops being the active one.")]
        public UnityEvent onDeactivated = new UnityEvent();
        [Tooltip("Raised when the asset says the screen handles back itself.")]
        public UnityEvent onBackRequested = new UnityEvent();

        public UiScreen Live { get; private set; }

        void Start()
        {
            if (openOnStart) Open();
        }

        public void Open()
        {
            if (Live != null || player == null || screen == null || !player.IsReady) return;
            Live = player.CreateScreen(screen);
            Live.Activated += _ => onActivated.Invoke();
            Live.Deactivated += _ => onDeactivated.Invoke();
            Live.BackRequested += _ => onBackRequested.Invoke();
            Live.Released += _ => Live = null;
            foreach (var binding in GetComponents<AgesActionBinding>()) binding.Bind(player, Live);
            player.Push(layer, Live);
        }

        public void Close()
        {
            if (Live != null && player != null && player.IsReady) player.Remove(layer, Live);
        }

        void OnDisable()
        {
            if (Live != null && player != null && player.IsReady) player.DestroyScreen(Live);
            Live = null;
        }
    }
}
