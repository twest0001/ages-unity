// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using Ages.EditorKit;
using Unity.Collections.LowLevel.Unsafe;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.UIElements;
using Object = UnityEngine.Object;

namespace Ages.Nav.Editor
{
    /// <summary>
    /// Batch checks: -executeMethod Ages.Nav.Editor.NavValidation.Run. Prints AGES-PASS /
    /// AGES-FAIL lines and exits 1 on a FAIL. Needs the built ages_nav library.
    /// </summary>
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
    public static class NavValidation
    {
        static bool s_Ok;

        public static void Run()
        {
            RunChecks();
            if (Application.isBatchMode) EditorApplication.Exit(s_Ok ? 0 : 1);
        }

        /// <summary>The same checks without exiting; false if one failed.</summary>
        public static bool RunChecks()
        {
            s_Ok = true;
            Check("bindings.layout", Layout);
            Check("bake.plane", () => Scene((world, surface) =>
            {
                var result = surface.Bake();
                var info = world.Info;
                Require(result.tiles_failed == 0 && info.tile_count > 0 && info.poly_count > 0,
                    $"{info.tile_count} tiles, {info.poly_count} polygons, {result.tiles_failed} failed");
            }));
            Check("agent.arrives", () => Scene((world, surface) =>
            {
                surface.Bake();
                var agent = Agent(world, new Vector3(-8f, 0f, 0f));
                Require(agent.MoveTo(new Vector3(8f, 0f, 0f)), "MoveTo refused");
                for (int i = 0; i < 600; i++) world.Tick(1f / 60f);
                float off = Vector3.Distance(agent.Position, new Vector3(8f, 0f, 0f));
                Require(agent.Result == AgesNavH.AGES_NAV_RESULT_SUCCESS && off < 0.5f, $"result {agent.Result}, {off:0.00} m off");
            }));
            Check("agent.avoids", () => Scene((world, surface) =>
            {
                surface.Bake();
                var a = Agent(world, new Vector3(-6f, 0f, 0f));
                var b = Agent(world, new Vector3(6f, 0f, 0.05f));
                a.MoveTo(new Vector3(6f, 0f, 0f));
                b.MoveTo(new Vector3(-6f, 0f, 0f));
                float closest = float.MaxValue;
                for (int i = 0; i < 600; i++)
                {
                    world.Tick(1f / 60f);
                    closest = Mathf.Min(closest, Vector3.Distance(a.Position, b.Position));
                }
                // Force-based avoidance allows a small overlap.
                Require(closest > 0.5f, $"closest {closest:0.00} m");
            }));
            Check("editor.windows", () =>
            {
                NavigationWindow.Open();
                NavDebuggerWindow.Open();
                foreach (var type in new[] { typeof(NavigationWindow), typeof(NavDebuggerWindow) })
                {
                    var window = (AgesWindow)EditorWindow.GetWindow(type);
                    window.BuildInto(new VisualElement());
                    window.Close();
                }
            });
            Check("editor.audit", () => Require(AgesEditorAudit.Print(NavSystem.Package), "see above"));
            return s_Ok;
        }

        static void Check(string id, Action check)
        {
            try
            {
                check();
                Debug.Log($"AGES-PASS nav.{id}");
            }
            catch (Exception e)
            {
                s_Ok = false;
                Debug.Log($"AGES-FAIL nav.{id} {e.Message}");
            }
        }

        static void Require(bool condition, string detail)
        {
            if (!condition) throw new InvalidOperationException(detail);
        }

        static void Layout()
        {
            foreach (var (name, type, size) in AgesNavH.Structs)
                Require(size == 0 || UnsafeUtility.SizeOf(type) == size, $"{name}: {UnsafeUtility.SizeOf(type)} != {size}");
        }

        /// <summary>A 20 x 20 m plane with a world and a surface, in a new scene.</summary>
        static void Scene(Action<NavWorld, NavSurface> body)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var type = ScriptableObject.CreateInstance<NavAgentType>();
            var root = new GameObject("Nav");
            var world = root.AddComponent<NavWorld>();
            world.agentType = type;
            world.autoUpdate = false;
            var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
            ground.transform.localScale = new Vector3(2f, 1f, 2f);
            ground.transform.SetParent(root.transform);
            var surface = root.AddComponent<NavSurface>();
            surface.world = world;
            try
            {
                world.Create();
                body(world, surface);
            }
            finally
            {
                world.Shutdown();
                Object.DestroyImmediate(root);
                Object.DestroyImmediate(type);
            }
        }

        static NavAgent Agent(NavWorld world, Vector3 position)
        {
            var go = new GameObject("Agent");
            go.transform.SetParent(world.transform);
            go.transform.position = position;
            var agent = go.AddComponent<NavAgent>();
            agent.world = world;
            Require(agent.Join(), "agent did not join");
            return agent;
        }
    }
}
