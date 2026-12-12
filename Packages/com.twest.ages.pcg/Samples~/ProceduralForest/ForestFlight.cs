// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using UnityEngine;

namespace Ages.Pcg.Samples
{
    /// <summary>Flies the camera slowly along the river, so runtime generation can be seen.</summary>
    public sealed class ForestFlight : MonoBehaviour
    {
        public float speed = 25;
        public float height = 70;
        public float fromZ = 100, toZ = 900;

        void Update()
        {
            float z = fromZ + Mathf.PingPong(Time.time * speed, toZ - fromZ);
            float x = River(z);
            transform.position = new Vector3(x, height, z - 40);
            transform.LookAt(new Vector3(River(z + 60), 10, z + 60));
        }

        /// <summary>The river's centre line: x as a function of z.</summary>
        public static float River(float z) => 500 + 80 * Mathf.Sin(z / 150f);
    }
}
