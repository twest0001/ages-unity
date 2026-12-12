// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// Batch validator:
// -batchmode -quit -executeMethod Ages.UiFlow.Tests.UiFlowValidator.Run
using System;
using System.Runtime.InteropServices;
using Ages.EditorKit;
using UnityEditor;
using UnityEngine;

namespace Ages.UiFlow.Tests
{
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static unsafe class UiFlowValidator
    {
        static bool s_Failed;

        public static void Run()
        {
            RunAll();
            if (Application.isBatchMode) EditorApplication.Exit(s_Failed ? 1 : 0);
        }

        /// <summary>The checks, without exiting; false if any failed.</summary>
        public static bool RunAll()
        {
            s_Failed = false;
            Check("uiflow.layout", Layout);
            Check("uiflow.back_flow", BackFlow);
            Check("editor.audit", () => AgesEditorAudit.Print("com.twest.ages.uiflow"));
            Check("editor.windows", AgesWindowCapture.OpenEachWindow);
            return !s_Failed;
        }

        static void Check(string name, Func<bool> test)
        {
            bool ok = false;
            try { ok = test(); }
            catch (Exception e) { Debug.LogException(e); }
            if (!ok) s_Failed = true;
            Debug.Log((ok ? "AGES-PASS " : "AGES-FAIL ") + name);
        }

        static bool Layout() =>
            Marshal.SizeOf<AgesUiflowPlayerDesc>() == 56 && Marshal.SizeOf<AgesUiflowLayerDesc>() == 32 &&
            Marshal.SizeOf<AgesUiflowScreenDesc>() == 40 && Marshal.SizeOf<AgesUiflowBindingDesc>() == 48 &&
            Marshal.SizeOf<AgesUiflowEvent>() == 48 && Marshal.SizeOf<AgesUiflowBarEntry>() == 48;

        /// <summary>Cook a catalog, push a screen, press Escape: the screen leaves its layer.</summary>
        static bool BackFlow()
        {
            var actions = ScriptableObject.CreateInstance<UiActionSet>();
            var back = new UiAction { name = "Back", isBack = true };
            back.keys.Add(new UiActionKey { key = UiKeys.Escape, inputType = UiInputType.KeyboardAndMouse });
            actions.actions.Add(back);

            var system = UiFlowSystem.Handle;
            system.Open();
            ulong catalog = AgesCore.NameId("uiflow/validator");
            UiFlowSystem.RegisterCatalog(catalog, UiCatalog.Cook(actions, null));
            UnityEngine.Object.DestroyImmediate(actions);
            system.Complete();
            void* ctx = system.Context;

            var playerDesc = new AgesUiflowPlayerDesc
            {
                size = 56,
                version = AgesUiflowH.AGES_UIFLOW_PLAYER_DESC_VERSION,
                catalog_id = catalog,
                back_action_id = UiKeys.Id("Back"),
                supported_inputs = 7u,
            };
            AgesUiflowPlayer player;
            AgesCore.Check(system.Api.player_create(ctx, &playerDesc, &player), "player_create");
            try
            {
                var layerDesc = new AgesUiflowLayerDesc { size = 32, version = AgesUiflowH.AGES_UIFLOW_LAYER_DESC_VERSION };
                AgesUiflowLayer layer;
                AgesCore.Check(system.Api.layer_create(ctx, player, &layerDesc, &layer), "layer_create");
                var screenDesc = new AgesUiflowScreenDesc
                {
                    size = 40,
                    version = AgesUiflowH.AGES_UIFLOW_SCREEN_DESC_VERSION,
                    flags = AgesUiflowH.AGES_UIFLOW_SCREEN_BACK_HANDLER,
                };
                AgesUiflowScreen screen;
                AgesCore.Check(system.Api.screen_create(ctx, player, &screenDesc, &screen), "screen_create");
                AgesCore.Check(system.Api.layer_push(ctx, layer, screen), "layer_push");

                var key = new AgesUiflowKeyEvent { key_id = UiKeys.Id(UiKeys.Escape) };
                int route;
                AgesCore.Check(system.Api.input_key(ctx, player, &key, &route), "input_key");

                AgesUiflowEvent* events = stackalloc AgesUiflowEvent[64];
                uint count, remaining;
                AgesCore.Check(system.Api.events_drain(ctx, player, events, 64, &count, &remaining), "events_drain");
                bool released = false;
                for (int i = 0; i < count; i++)
                    released |= events[i].type == AgesUiflowH.AGES_UIFLOW_EV_SCREEN_RELEASED && events[i].screen.id == screen.id;
                return route == AgesUiflowH.AGES_UIFLOW_ROUTE_HANDLED && released;
            }
            finally
            {
                system.Api.player_destroy(ctx, player);
            }
        }
    }
}
