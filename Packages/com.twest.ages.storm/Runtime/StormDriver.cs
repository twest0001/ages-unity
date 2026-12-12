// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Storm
{
    /// <summary>
    /// Base of the things the storm moves (sky, wind, rain, lightning, flood water). It follows a director,
    /// applies each state in Play mode or editor preview, and puts the scene back when that stops.
    /// </summary>
    [ExecuteAlways]
    public abstract class StormDriver : MonoBehaviour
    {
        [Tooltip("The director to follow. Empty: the first Storm Director in the scene.")]
        public StormDirector director;

        StormDirector _bound;
        bool _applied;
        float _nextLookup;

        public StormDirector Bound => _bound;

        protected virtual void OnEnable() => Bind(director != null ? director : StormDirector.Active);

        protected virtual void OnDisable()
        {
            Unbind();
            RestoreIfApplied();
        }

        void Bind(StormDirector d)
        {
            if (d == _bound) return;
            Unbind();
            _bound = d;
            if (d == null) return;
            d.Evaluated += OnEvaluated;
            d.PreviewEnded += OnPreviewEnded;
            Subscribe(d);
            if (d.Applying) OnEvaluated(d.State);
        }

        void Unbind()
        {
            if (_bound == null) return;
            _bound.Evaluated -= OnEvaluated;
            _bound.PreviewEnded -= OnPreviewEnded;
            Unsubscribe(_bound);
            _bound = null;
        }

        void Update()
        {
            var want = director != null ? director : StormDirector.Active;
            if (want != _bound && UnityEngine.Time.realtimeSinceStartup >= _nextLookup)
            {
                _nextLookup = UnityEngine.Time.realtimeSinceStartup + 1f;
                Bind(want);
            }
            if (_bound != null && _bound.Applying) OnFrame(UnityEngine.Time.deltaTime);
        }

        void OnEvaluated(StormState s)
        {
            if (_bound == null || !_bound.Applying) return;
            _applied = true;
            Apply(s);
        }

        void OnPreviewEnded() => RestoreIfApplied();

        void RestoreIfApplied()
        {
            if (!_applied) return;
            _applied = false;
            Restore();
        }

        /// <summary>Runs the per-frame work once with the given step. The player loop does this; tools, tests and screenshots call it when no frame runs.</summary>
        public void ManualUpdate(float deltaSeconds)
        {
            if (_bound != null && _bound.Applying) OnFrame(deltaSeconds);
        }

        /// <summary>Applies one storm state. Cheap: it runs every frame.</summary>
        protected abstract void Apply(in StormState state);
        /// <summary>Puts the scene back as it was before the storm touched it.</summary>
        protected abstract void Restore();
        /// <summary>Per-frame work between states (flashes, smoothing); optional.</summary>
        protected virtual void OnFrame(float deltaSeconds) { }
        protected virtual void Subscribe(StormDirector d) { }
        protected virtual void Unsubscribe(StormDirector d) { }
    }
}
