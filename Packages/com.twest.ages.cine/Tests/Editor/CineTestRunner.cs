// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace Ages.Cine.Tests
{
    /// <summary>
    /// Batch runner for the package tests, because the Test Runner window crashes a batch editor here:
    ///   -executeMethod Ages.Cine.Tests.CineTestRunner.Run      (leave out -quit)
    /// Runs the validator, every edit-mode [Test], then enters Play mode and runs every [UnityTest],
    /// stepping nested coroutines (yield return Other()) and giving frames real time. Prints
    /// AGES-PASS or AGES-FAIL per test and exits 0 when all passed. The test assemblies compile only
    /// when the package is listed under "testables" in the project manifest.
    /// </summary>
    public static class CineTestRunner
    {
        static readonly string[] EditAssemblies = { "Ages.Cine.Tests.EditMode" };
        static readonly string[] PlayAssemblies = { "Ages.Cine.Tests.PlayMode" };

        static DateTime _start, _lastFrame;
        static int _failures, _ran;
        static IEnumerator _play;

        public static void Run()
        {
            _start = DateTime.UtcNow;
            try
            {
                _failures += CineValidator.RunChecks();
                foreach (var type in Types(EditAssemblies)) _failures += RunEditTests(type);
            }
            catch (Exception e)
            {
                Debug.LogError("AGES-FAIL cine.tests setup | " + e);
                EditorApplication.Exit(1);
                return;
            }
            _play = PlayAll();
            EditorApplication.update += Pump;
            EditorApplication.EnterPlaymode();
        }

#pragma warning disable UAC0005 // only the loaded, current assemblies matter here
        static IEnumerable<Type> Types(string[] assemblies) =>
            AppDomain.CurrentDomain.GetAssemblies().Where(a => assemblies.Contains(a.GetName().Name))
                .SelectMany(a => a.GetTypes()).Where(t => t.IsClass && !t.IsAbstract);
#pragma warning restore UAC0005

        static IEnumerable<MethodInfo> WithAttribute(Type type, string attribute) =>
            type.GetMethods(BindingFlags.Public | BindingFlags.Instance)
                .Where(m => m.GetCustomAttributes(true).Any(a => a.GetType().Name == attribute));

        static void Hook(Type type, object o, string attribute)
        {
            foreach (var m in WithAttribute(type, attribute)) m.Invoke(o, null);
        }

        static int RunEditTests(Type type)
        {
            int failed = 0;
            foreach (var m in WithAttribute(type, "TestAttribute"))
            {
                var o = Activator.CreateInstance(type);
                string name = type.Name + "." + m.Name;
                try { Hook(type, o, "SetUpAttribute"); m.Invoke(o, null); Debug.Log("AGES-PASS cine test " + name); _ran++; }
                catch (Exception e) { failed++; Debug.LogError("AGES-FAIL cine test " + name + " | " + (e.InnerException ?? e).Message); }
                finally { try { Hook(type, o, "TearDownAttribute"); } catch (Exception) { } }
            }
            return failed;
        }

        // A coroutine that yields another IEnumerator runs it to the end first, as the Test Runner does.
        sealed class Routine
        {
            readonly Stack<IEnumerator> _stack = new Stack<IEnumerator>();
            public Routine(IEnumerator root) => _stack.Push(root);

            /// <summary>One frame of progress. False when finished.</summary>
            public bool Step()
            {
                while (_stack.Count > 0)
                {
                    var top = _stack.Peek();
                    if (!top.MoveNext()) { _stack.Pop(); continue; }
                    if (top.Current is IEnumerator nested) { _stack.Push(nested); continue; }
                    return true;
                }
                return false;
            }
        }

        static IEnumerator PlayAll()
        {
            foreach (var type in Types(PlayAssemblies))
            foreach (var m in WithAttribute(type, "UnityTestAttribute"))
            {
                var o = Activator.CreateInstance(type);
                string name = type.Name + "." + m.Name;
                string why = null;
                Routine routine = null;
                try { Hook(type, o, "SetUpAttribute"); routine = new Routine((IEnumerator)m.Invoke(o, null)); }
                catch (Exception e) { why = (e.InnerException ?? e).Message; }
                while (why == null)
                {
                    bool more;
                    try { more = routine.Step(); }
                    catch (Exception e) { why = (e.InnerException ?? e).Message; break; }
                    if (!more) break;
                    yield return null;
                }
                try { Hook(type, o, "TearDownAttribute"); } catch (Exception) { }
                _ran++;
                if (why == null) Debug.Log("AGES-PASS cine playtest " + name);
                else { _failures++; Debug.LogError("AGES-FAIL cine playtest " + name + " | " + why); }
                yield return null;
            }
            Debug.Log(_failures == 0 ? $"AGES-PASS cine tests ({_ran} ran)" : $"AGES-FAIL cine tests | {_failures} failed of {_ran + 0}");
            EditorApplication.Exit(_failures == 0 ? 0 : 1);
        }

        // A batch editor does not tick the player loop by itself. Frames are spaced 20 ms apart so
        // Time.deltaTime is real, which tests that play in real time rely on.
        static void Pump()
        {
            if (EditorApplication.isPlaying && (DateTime.UtcNow - _lastFrame).TotalSeconds >= 0.02)
            {
                _lastFrame = DateTime.UtcNow;
                EditorApplication.QueuePlayerLoopUpdate();
                if (_play != null && !_play.MoveNext()) _play = null;
            }
            if ((DateTime.UtcNow - _start).TotalMinutes > 14)
            {
                Debug.LogError("AGES-FAIL cine tests | watchdog: the run took more than 14 minutes");
                EditorApplication.Exit(1);
            }
        }
    }
}
