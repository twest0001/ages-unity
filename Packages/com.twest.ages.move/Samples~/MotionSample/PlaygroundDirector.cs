// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.Move;
using UnityEngine;

namespace Ages.Samples.Movement
{
    /// <summary>
    /// Runs the playground: platforms, pads, routes, the player and the HUD. One
    /// character is yours (WASD, Space, C, Shift, Tab to change, H to hot swap
    /// mid-jump); the others walk their routes.
    /// </summary>
    public sealed class PlaygroundDirector : MonoBehaviour
    {
        public AgesMotionWorld world;
        public List<PlaygroundMover> movers = new List<PlaygroundMover>();
        public List<PlaygroundPad> pads = new List<PlaygroundPad>();
        public List<PlaygroundRoute> routes = new List<PlaygroundRoute>();
        public List<AgesCharacterMotor> playable = new List<AgesCharacterMotor>();
        public PlaygroundGhost ghost;
        public Camera view;

        int _player;
        bool _bound;

        public AgesCharacterMotor Player => playable.Count > 0 ? playable[_player % playable.Count] : null;

        void Start()
        {
            Bind();
#if UNITY_EDITOR
            if (ghost != null) ghost.swap = () => HotSwap.Request(MoveSystem.Name);
#endif
        }

        void OnDestroy() => Unbind();

        /// <summary>Hook the world's ticks. Start() does this; hand-stepped tools call it themselves.</summary>
        public void Bind()
        {
            if (_bound || world == null) return;
            _bound = true;
            world.BeforeTick += BeforeTick;
            world.AfterTick += AfterTick;
        }

        public void Unbind()
        {
            if (!_bound || world == null) return;
            _bound = false;
            world.BeforeTick -= BeforeTick;
            world.AfterTick -= AfterTick;
        }

        void BeforeTick(AgesMotionWorld w)
        {
            float t = w.Tick * w.TickSeconds;
            foreach (var m in movers) m.Simulate(t);
            foreach (var r in routes)
                if (r != null && r.enabled && (!Application.isPlaying || r.GetComponent<AgesCharacterMotor>() != Player)) r.Tick();
            if (ghost != null) ghost.BeforeTick();
        }

        void AfterTick(AgesMotionWorld w)
        {
            foreach (var pad in pads)
                foreach (var motor in w.Motors)
                    pad.Check(motor);
            if (ghost != null) ghost.AfterTick();
        }

        /// <summary>Platform visuals at the time characters are being shown.</summary>
        public void Present(float simulationTime)
        {
            foreach (var m in movers) m.Present(simulationTime);
        }

        void Update()
        {
            if (!Application.isPlaying || world == null) return;
            float alpha = Time.fixedDeltaTime > 0 ? (Time.time - Time.fixedTime) / Time.fixedDeltaTime : 1f;
            Present((world.Tick - 2 + alpha) * world.TickSeconds);
#if ENABLE_LEGACY_INPUT_MANAGER
            if (Input.GetKeyDown(KeyCode.Tab)) Switch();
            if (Input.GetKeyDown(KeyCode.H) && ghost != null) ghost.Begin();
            var player = Player;
            if (player == null) return;
            var intent = new Vector3(Input.GetAxisRaw("Horizontal"), 0, Input.GetAxisRaw("Vertical"));
            if (view != null) intent = Quaternion.Euler(0, view.transform.eulerAngles.y, 0) * intent;
            player.Move(intent);
            if (Input.GetKeyDown(KeyCode.Space))
            {
                var route = player.GetComponent<PlaygroundRoute>();
                if (route != null && route.doubleJump && player.IsGrounded) player.MultiJump(1, 5.5f);
                player.Jump();
            }
            player.SetJumpHeld(Input.GetKey(KeyCode.Space));
            player.Crouch(Input.GetKey(KeyCode.C));
            if (Input.GetKeyDown(KeyCode.LeftShift)) player.Dash(player.transform.forward * 18f, 0.2f);
#endif
        }

        void Switch()
        {
            if (Player != null) Player.Move(Vector3.zero);
            _player++;
        }

        void LateUpdate()
        {
            var player = Player;
            if (!Application.isPlaying || view == null || player == null || player.visual == null) return;
            Vector3 target = player.visual.position + new Vector3(0, 4.5f, -7.5f);
            view.transform.position = Vector3.Lerp(view.transform.position, target, 1f - Mathf.Exp(-6f * Time.deltaTime));
            view.transform.rotation = Quaternion.LookRotation(player.visual.position + Vector3.up * 0.5f - view.transform.position);
        }

        void OnGUI()
        {
            var player = Player;
            GUILayout.BeginArea(new Rect(12, 12, 360, 260), GUI.skin.box);
            GUILayout.Label("WASD move · Space jump · C crouch · Shift dash · Tab character");
            if (player != null)
                GUILayout.Label($"{player.name}: {player.Mode}, {player.Velocity.magnitude:F1} m/s" +
                                (player.IsGrounded ? ", on the ground" : ", in the air") + (player.IsCrouched ? ", crouched" : ""));
            if (world != null)
            {
                GUILayout.Label($"tick {world.Tick}: {world.LastBatches} host batches (mean {world.AverageBatches:F2}, max {world.MaxBatches}), " +
                                $"{world.LastQueries} queries");
                if (world.TryGetStats(out var stats))
                    GUILayout.Label($"rounds {stats.rounds}, over budget {world.BudgetExceededTotal}");
            }
            if (ghost != null)
            {
                if (GUILayout.Button("Hot swap mid-jump (H)")) ghost.Begin();
                GUILayout.Label(ghost.Result);
            }
            GUILayout.EndArea();
        }
    }
}
