// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using UnityEditor;
using UnityEditor.UIElements;
using UnityEngine;
using UnityEngine.UIElements;

namespace Ages.AudioMod.EditorTools
{
    /// <summary>
    /// Drives a Motor Model with sliders, in or out of Play mode, and plots its
    /// RPM. The motor is made again when the model or Restart is chosen.
    /// </summary>
    public sealed class MotorLabWindow : AgesWindow
    {
        const int History = 300;

        protected override string SystemName => AudioModSystem.Name;
        protected override string SystemPackage => "com.twest.ages.audiomod";
        protected override int RefreshMs => 33;

        [SerializeField] MotorModel _model;
        [SerializeField] float _throttle, _brake, _speed;
        readonly float[] _rpm = new float[History];
        int _next;
        AgesAmMotor _motor;
        double _lastTime;
        StatsPanel _stats;
        VisualElement _graph;

        [AgesTool("com.twest.ages.audiomod", "Motor Lab", Description = "Drive a motor model and watch RPM and gear")]
        [MenuItem("Window/AGES/Audio Modulation/Motor Lab")]
        public static void Open() => GetWindow<MotorLabWindow>();

        void OnEnable()
        {
            titleContent = new GUIContent("Motor Lab");
            AudioModSystem.Handle.Closed += OnClosed;
        }

        void OnDisable()
        {
            AudioModSystem.Handle.Closed -= OnClosed;
            DestroyMotor();
        }

        void OnClosed() => _motor = default;

        protected override void BuildContent(VisualElement content)
        {
            var pick = new ObjectField("Model") { objectType = typeof(MotorModel), value = _model };
            pick.RegisterValueChangedCallback(e => { _model = e.newValue as MotorModel; Restart(); });
            content.Add(pick);
            content.Add(new Button(Restart) { text = "Restart" });
            content.Add(Control("Throttle", -1f, 1f, _throttle, v => _throttle = v));
            content.Add(Control("Brake", 0f, 1f, _brake, v => _brake = v));
            content.Add(Control("Speed (m/s)", 0f, 100f, _speed, v => _speed = v));
            _stats = new StatsPanel();
            content.Add(_stats);
            _graph = new VisualElement();
            _graph.style.flexGrow = 1;
            _graph.style.minHeight = 100;
            _graph.generateVisualContent += Draw;
            content.Add(_graph);
        }

        static Slider Control(string label, float low, float high, float value, Action<float> changed)
        {
            var slider = new Slider(label, low, high) { value = value, showInputField = true };
            slider.RegisterValueChangedCallback(e => changed(e.newValue));
            return slider;
        }

        void Restart()
        {
            DestroyMotor();
            Array.Clear(_rpm, 0, _rpm.Length);
            _next = 0;
            if (_model != null) _motor = _model.Create();
            _lastTime = EditorApplication.timeSinceStartup;
        }

        unsafe void DestroyMotor()
        {
            var system = AudioModSystem.Handle;
            if (_motor.id != 0 && system.IsAttached) system.Api.motor_destroy(system.Context, _motor);
            _motor = default;
        }

        protected override unsafe void OnRefresh()
        {
            var system = AudioModSystem.Handle;
            if (_stats == null || _motor.id == 0 || !system.IsAttached) return;
            double now = EditorApplication.timeSinceStartup;
            float dt = Mathf.Clamp((float)(now - _lastTime), 0f, 0.1f);
            _lastTime = now;

            var input = new AgesAmMotorInput
            {
                speed = _speed, forward_speed = _speed, throttle = _throttle, brake = _brake,
                surface_friction = 1f, motor_friction = 1f,
                flags = 1u | 2u | 4u, // driving, grounded, can shift
            };
            var motor = _motor;
            AgesAmMotorOutput output;
            var packet = new AgesAmMotorsPacket
            {
                motors = &motor, inputs = &input, outputs = &output, dt = dt, count = 1,
            };
            if (system.Api.motors_update(system.Context, &packet, 0, 1) < 0) return;

            _rpm[_next] = output.rpm;
            _next = (_next + 1) % History;
            _stats.Set("RPM", output.rpm.ToString("0.000"));
            _stats.Set("Gear", output.gear.ToString());
            _stats.Set("Volume / pitch", $"{output.volume:0.00} / {output.pitch:0.00}");
            _graph.MarkDirtyRepaint();
        }

        void Draw(MeshGenerationContext context)
        {
            var area = _graph.contentRect;
            var painter = context.painter2D;
            painter.strokeColor = new Color(0.4f, 0.75f, 1f);
            painter.lineWidth = 1f;
            painter.BeginPath();
            for (int i = 0; i < History; i++) // oldest first
            {
                float v = Mathf.Clamp01(_rpm[(_next + i) % History]);
                var at = new Vector2(area.width * i / (History - 1), area.height * (1f - v));
                if (i == 0) painter.MoveTo(at);
                else painter.LineTo(at);
            }
            painter.Stroke();
        }
    }
}
