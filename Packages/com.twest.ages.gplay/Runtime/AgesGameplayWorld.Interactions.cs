// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System.Collections.Generic;

namespace Ages.Gameplay
{
    /// <summary>
    /// Sessions, behaviors and condition states of the world. The library only
    /// queues commands (see Command); the project runs them and reports back here.
    /// </summary>
    public unsafe partial class AgesGameplayWorld
    {
        public AgesGplaySession BeginSession(ulong interactionId, ulong objectDefinitionId, ulong agent, ulong smartObject,
            ulong claim, uint slot, bool moveTo, AgesGplaySlotSnapshot[] slots = null)
        {
            var handle = GameplaySystem.Handle;
            var desc = new AgesGplaySessionDesc
            {
                size = (uint)sizeof(AgesGplaySessionDesc),
                version = AgesGplayH.AGES_GPLAY_SESSION_DESC_VERSION,
                interaction_id = interactionId,
                object_def_id = objectDefinitionId,
                agent = agent,
                @object = smartObject,
                claim = claim,
                slot = slot,
                flags = moveTo ? AgesGplayH.AGES_GPLAY_SESSION_MOVE_TO : 0u,
            };
            AgesGplaySession session;
            fixed (AgesGplaySlotSnapshot* p = slots)
                AgesCore.Check(handle.Api.session_begin(handle.Context, World, &desc, p, (uint)(slots?.Length ?? 0), &session), "session_begin");
            return session;
        }

        /// <summary>One of AGES_GPLAY_SESSION_EVENT_*.</summary>
        public void Post(AgesGplaySession session, uint kind)
        {
            var handle = GameplaySystem.Handle;
            var e = new AgesGplaySessionEvent { session = session, kind = kind };
            AgesCore.Check(handle.Api.sessions_post(handle.Context, World, &e, 1), "sessions_post");
        }

        public void Post(AgesGplayTaskEvent e)
        {
            var handle = GameplaySystem.Handle;
            AgesCore.Check(handle.Api.tasks_post(handle.Context, World, &e, 1), "tasks_post");
        }

        public void Post(AgesGplaySlotEvent e)
        {
            var handle = GameplaySystem.Handle;
            AgesCore.Check(handle.Api.slots_post(handle.Context, World, &e, 1), "slots_post");
        }

        public bool TryGetSession(AgesGplaySession session, out AgesGplaySessionInfo info)
        {
            var handle = GameplaySystem.Handle;
            var i = new AgesGplaySessionInfo { size = (uint)sizeof(AgesGplaySessionInfo), version = AgesGplayH.AGES_GPLAY_SESSION_INFO_VERSION };
            bool ok = handle.Api.session_info(handle.Context, World, session, &i) >= 0;
            info = i;
            return ok;
        }

        public void Release(AgesGplaySession session)
        {
            var handle = GameplaySystem.Handle;
            AgesCore.Check(handle.Api.session_release(handle.Context, World, session), "session_release");
        }

        public AgesGplayBehavior BeginBehavior(ulong agent, ulong definition, ulong user = 0)
        {
            var handle = GameplaySystem.Handle;
            AgesGplayBehavior behavior;
            AgesCore.Check(handle.Api.behavior_begin(handle.Context, World, agent, definition, user, &behavior), "behavior_begin");
            return behavior;
        }

        public void EndBehavior(AgesGplayBehavior behavior)
        {
            var handle = GameplaySystem.Handle;
            handle.Api.behavior_end(handle.Context, World, behavior);
        }

        /// <summary>Stops the agent's behaviors of one definition, or all with 0.</summary>
        public void StopBehaviors(ulong agent, ulong definition = 0)
        {
            var handle = GameplaySystem.Handle;
            handle.Api.behavior_stop(handle.Context, World, agent, definition);
        }

        public AgesGplayCondState CreateConditions(ConditionQueryAsset query, ulong user = 0)
        {
            query.Register();
            var handle = GameplaySystem.Handle;
            AgesGplayCondState state;
            AgesCore.Check(handle.Api.cond_state_create(handle.Context, World, query.Id, user, &state), "cond_state_create");
            return state;
        }

        public void DestroyConditions(AgesGplayCondState state)
        {
            var handle = GameplaySystem.Handle;
            handle.Api.cond_state_destroy(handle.Context, World, state);
        }

        public void Write(AgesGplayCondState state, int slot, AgesGplayValue value)
        {
            var handle = GameplaySystem.Handle;
            var write = new AgesGplayCondWrite { state = state, slot = (uint)slot, value = value };
            AgesCore.Check(handle.Api.cond_write(handle.Context, World, &write, 1), "cond_write");
        }

        public bool Activate(AgesGplayCondState state)
        {
            var handle = GameplaySystem.Handle;
            return handle.Api.cond_activate(handle.Context, World, state) >= 0;
        }

        /// <summary>Evaluates one state. `values` fills the query's dynamic slots, in order.</summary>
        public bool Evaluate(AgesGplayCondState state, params AgesGplayValue[] values)
        {
            var handle = GameplaySystem.Handle;
            int result = 0;
            fixed (AgesGplayValue* p = values)
            {
                uint stride = (uint)(values?.Length ?? 0);
                var states = new AgesCview { data = &state, count = 1, stride = (uint)sizeof(AgesGplayCondState) };
                var inputs = new AgesCview { data = p, count = stride, stride = (uint)sizeof(AgesGplayValue) };
                var results = new AgesView { data = &result, count = 1, stride = sizeof(int) };
                AgesCore.Check(handle.Api.cond_eval_range(handle.Context, World, &states, &inputs, stride, 0, 1, &results), "cond_eval_range");
            }
            return result != 0;
        }

        public static AgesGplayValue Value(int v)
        {
            var value = new AgesGplayValue { type = AgesGplayH.AGES_GPLAY_VALUE_I32 };
            value.words[0] = unchecked((uint)v);
            return value;
        }

        public static AgesGplayValue Value(bool v)
        {
            var value = new AgesGplayValue { type = AgesGplayH.AGES_GPLAY_VALUE_BOOL };
            value.words[0] = v ? 1u : 0u;
            return value;
        }

        public static AgesGplayValue Value(float v)
        {
            var value = new AgesGplayValue { type = AgesGplayH.AGES_GPLAY_VALUE_F32 };
            value.words[0] = *(uint*)&v;
            return value;
        }

        public static AgesGplayValue Value(IReadOnlyList<string> tags)
        {
            var value = new AgesGplayValue { type = AgesGplayH.AGES_GPLAY_VALUE_TAGS };
            for (int i = 0; i < tags.Count && i < 8; i++)
            {
                value.words[i] = AgesCore.TagId(tags[i]);
                value.count = (uint)i + 1;
            }
            return value;
        }
    }
}
