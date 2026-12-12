// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using UnityEngine;

namespace Ages.Envq
{
    /// <summary>What to run: a query, who asks, and the values it reads.</summary>
    public sealed class AgesQueryRequest
    {
        public AgesEnvQuery query;
        public EnvqRunMode mode = EnvqRunMode.SingleBest;
        /// <summary>The querier context: its AgesQueryEntity when it has one, else its transform.</summary>
        public Component querier;
        /// <summary>Keep per-item test values (query tester, debugger).</summary>
        public bool debug;
        /// <summary>Random-best stream. 0 = derived from the world seed and the query.</summary>
        public ulong seed;

        internal readonly Dictionary<string, float> Params = new Dictionary<string, float>();
        internal readonly Dictionary<AgesQueryContext, List<AgesContextValue>> Contexts =
            new Dictionary<AgesQueryContext, List<AgesContextValue>>();

        public AgesQueryRequest(AgesEnvQuery query, Component querier, EnvqRunMode mode = EnvqRunMode.SingleBest)
        {
            this.query = query;
            this.querier = querier;
            this.mode = mode;
        }

        /// <summary>A named parameter. Angles are in degrees, distances in metres.</summary>
        public AgesQueryRequest SetParam(string name, float value)
        {
            Params[name] = value;
            return this;
        }

        public AgesQueryRequest SetParam(string name, bool value) => SetParam(name, value ? 1f : 0f);

        /// <summary>Adds one value of a context, replacing what its provider would return.</summary>
        public AgesQueryRequest AddContext(AgesQueryContext context, AgesContextValue value)
        {
            if (!Contexts.TryGetValue(context, out var list)) Contexts[context] = list = new List<AgesContextValue>();
            list.Add(value);
            return this;
        }

        public AgesQueryRequest AddContext(AgesQueryContext context, Transform value) =>
            AddContext(context, AgesContextValue.From(value));

        public AgesQueryRequest AddContext(AgesQueryContext context, Vector3 value) =>
            AddContext(context, AgesContextValue.At(value));
    }

    /// <summary>One result item.</summary>
    public struct AgesQueryItem
    {
        public Vector3 position;
        public Quaternion rotation;
        public float score;
        public ulong entityId;
        public EnvqItemType type;

        /// <summary>The entity of an entity item, if it still exists.</summary>
        public AgesQueryEntity Entity => entityId == 0 ? null : AgesQueryEntity.Find(entityId);
    }

    public enum AgesQueryStatus { Processing = 0, Success = 1, Failed = 2, Aborted = 3, OwnerLost = 4 }

    /// <summary>A running or finished query.</summary>
    public sealed class AgesQueryHandle
    {
        public AgesQueryWorld World { get; internal set; }
        public AgesEnvQuery Query { get; internal set; }
        internal ulong Id;
        internal bool Debug;

        public AgesQueryStatus Status { get; internal set; }
        public bool IsDone => Status != AgesQueryStatus.Processing;
        public bool Succeeded => Status == AgesQueryStatus.Success;
        /// <summary>Best first. Single-result modes hold one item.</summary>
        public readonly List<AgesQueryItem> Results = new List<AgesQueryItem>();
        public AgesQueryItem Best => Results.Count > 0 ? Results[0] : default;
        /// <summary>The option that produced the result.</summary>
        public int OptionIndex { get; internal set; }
        public int Frames { get; internal set; }
        public int HostRequests { get; internal set; }
        /// <summary>The generator made more items than the cap; the rest were dropped.</summary>
        public bool Truncated { get; internal set; }
        /// <summary>The library read a parameter that the run did not supply.</summary>
        public bool ReadMissingParam { get; internal set; }
        /// <summary>Parameters the query reads that the request did not set. They read as 0.</summary>
        public readonly List<string> MissingParams = new List<string>();

        /// <summary>Raised on the main thread when the query ends, whatever its status.</summary>
        public event Action<AgesQueryHandle> Finished;
        AwaitableCompletionSource<AgesQueryHandle> _completion;

        /// <summary>For `await handle.Completion`. Await it once.</summary>
        public Awaitable<AgesQueryHandle> Completion
        {
            get
            {
                if (_completion == null)
                {
                    _completion = new AwaitableCompletionSource<AgesQueryHandle>();
                    if (IsDone) _completion.SetResult(this);
                }
                return _completion.Awaitable;
            }
        }

        public void Abort()
        {
            if (!IsDone && World != null) World.Abort(this);
        }

        /// <summary>Frees the native instance a debug run keeps for its item table.</summary>
        public void Release()
        {
            if (World != null) World.Release(this);
        }

        internal void Complete()
        {
            _completion?.TrySetResult(this);
            try { Finished?.Invoke(this); }
            catch (Exception e) { UnityEngine.Debug.LogException(e); }
        }
    }
}
