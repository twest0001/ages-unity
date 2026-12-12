// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;
using Ages.EditorKit;
using UnityEngine;
using UnityEngine.Rendering;

namespace Ages.Cloth
{
    /// <summary>
    /// Runs every AgesCloth of the scene: steps in LateUpdate, after animation, and uploads
    /// the vertices just before rendering. One is created on demand.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup] // a destroyed world compares as null
    [DefaultExecutionOrder(10000)]
    [DisallowMultipleComponent]
    [AddComponentMenu("AGES/Cloth/Cloth World")]
    [Icon("Packages/com.twest.ages.cloth/Editor/Icons/AgesClothWorld.png")]
    [HelpURL("Packages/com.twest.ages.cloth/Documentation~/index.md")]
    public sealed class AgesClothWorld : MonoBehaviour
    {
        [Tooltip("Jobs: one Burst job per cloth. Step: the library fans out itself. Same results.")]
        public ClothSchedule schedule = ClothSchedule.Jobs;
        [Min(0), AgesUnit("s"), Tooltip("Longest time one frame simulates; longer frames run in slow motion.")]
        public float maxDeltaTime = 1f / 30f;
        [Tooltip("Record contacts and self-collision pairs for the debugger.")]
        public bool recordDebug;

        static AgesClothWorld s_Instance;

        ClothScheduler _scheduler;

        public static AgesClothWorld Instance
        {
            get
            {
                if (s_Instance) return s_Instance;
                s_Instance = FindAnyObjectByType<AgesClothWorld>();
                if (!s_Instance) s_Instance = new GameObject("AGES Cloth World").AddComponent<AgesClothWorld>();
                return s_Instance;
            }
        }

        public ClothScheduler Scheduler => _scheduler ?? (_scheduler = new ClothScheduler());

        void OnEnable()
        {
            if (!s_Instance) s_Instance = this;
            RenderPipelineManager.beginContextRendering += BeforeRender;
            Camera.onPreCull += BeforeCull;
        }

        void OnDisable()
        {
            RenderPipelineManager.beginContextRendering -= BeforeRender;
            Camera.onPreCull -= BeforeCull;
            _scheduler?.Finish();
        }

        void OnDestroy()
        {
            _scheduler?.Dispose();
            _scheduler = null;
            if (s_Instance == this) s_Instance = null;
        }

        void LateUpdate()
        {
            Scheduler.schedule = schedule;
            Scheduler.maxDeltaTime = maxDeltaTime;
            Scheduler.recordDebug = recordDebug;
            Scheduler.Tick(Time.deltaTime, Time.time);
        }

        void BeforeRender(ScriptableRenderContext context, List<Camera> cameras) => _scheduler?.Finish();
        void BeforeCull(Camera camera) => _scheduler?.Finish();
    }
}
