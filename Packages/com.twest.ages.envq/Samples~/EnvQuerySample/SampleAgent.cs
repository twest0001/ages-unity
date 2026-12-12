// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using Ages.Envq;
using UnityEngine;

namespace Ages.Samples.EnvQueries
{
    /// <summary>
    /// Asks for a hiding spot (or a way out) every half second and walks there.
    /// </summary>
    public sealed class SampleAgent : MonoBehaviour
    {
        public AgesQueryWorld world;
        public Transform threat;
        public bool flee;
        public float speed = 4f;

        AgesQueryContext _threatContext;
        AgesEnvQuery _query;
        Vector3 _goal;
        float _next;
        bool _waiting;

        void Start()
        {
            // The agent's own collider must not block its trace tests (see the package docs).
            gameObject.layer = LayerMask.NameToLayer("Ignore Raycast");
            _threatContext = SampleQueries.Context("Threat");
            _query = flee ? SampleQueries.Flee(_threatContext) : SampleQueries.Cover(_threatContext);
            _goal = transform.position;
        }

        void Update()
        {
            if (!_waiting && Time.time >= _next && world != null && threat != null)
            {
                _next = Time.time + 0.5f;
                _waiting = true;
                var request = new AgesQueryRequest(_query, this).AddContext(_threatContext, threat);
                world.Run(request, done =>
                {
                    _waiting = false;
                    if (done.Succeeded) _goal = done.Best.position;
                });
            }
            Vector3 to = new Vector3(_goal.x, transform.position.y, _goal.z);
            transform.position = Vector3.MoveTowards(transform.position, to, speed * Time.deltaTime);
        }
    }
}
