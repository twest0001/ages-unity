// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
#pragma warning disable UAC0005 // the loaded-assembly list is wanted exactly as the runtime has it
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace Ages.EditorKit
{
    /// <summary>
    /// Batch-mode entry points that drive the Hub's install path without the GUI. They plan and run
    /// exactly what the Install button does (same planner, same job, same client).
    ///   Unity -batchmode -projectPath P -executeMethod Ages.EditorKit.AgesHubBatch.Install -agesInstall com.twest.ages.destruct,com.twest.ages.vehicles
    ///   Unity -batchmode -projectPath P -executeMethod Ages.EditorKit.AgesHubBatch.Verify  -agesVerify com.twest.ages.destruct,com.twest.ages.vehicles
    /// Install exits when the Package Manager has finished (the editor reloads scripts afterwards); Verify
    /// runs in the next session once the new packages have compiled, and opens each system's native library.
    /// </summary>
    public static class AgesHubBatch
    {
        static string[] Names(string flag)
        {
            var args = Environment.GetCommandLineArgs();
            int i = Array.IndexOf(args, flag);
            return i >= 0 && i + 1 < args.Length ? args[i + 1].Split(new[] { ',' }, StringSplitOptions.RemoveEmptyEntries) : new string[0];
        }

        public static void Install()
        {
            int code = 1;
            try
            {
                var names = Names("-agesInstall");
                var catalog = AgesCatalog.LoadShipped();
                var source = AgesPackageSource.Detect();
                var installed = AgesInstaller.ReadInstalled();
                var plan = AgesInstaller.PlanInstall(catalog, names, installed, source,
                    System.IO.Path.GetFullPath(System.IO.Path.Combine(Application.dataPath, "..", "Packages")));
                Debug.Log($"AGES-HUB source: {source.Kind} ({source.Describe()}), value {source.Value}");
                Debug.Log("AGES-HUB plan: " + (plan.Ok ? string.Join(" | ", plan.AddIds) : "ERROR " + plan.Error));
                var job = AgesInstallRunner.RunBlocking(catalog, plan);
                if (job.Status == InstallJob.State.Succeeded) { Debug.Log("AGES-PASS hub.install: " + job.Description); code = 0; }
                else Debug.LogError("AGES-FAIL hub.install: " + job.Error + " | " + job.RawError);
            }
            catch (Exception e) { Debug.LogError("AGES-FAIL hub.install: " + e); }
            EditorApplication.Exit(code);
        }

        /// <summary>
        /// Runs the live GitHub check and then Update all, as the Hub buttons do, and logs the locked hash of each AGES git package before and after.
        ///   Unity -batchmode -projectPath P -executeMethod Ages.EditorKit.AgesHubBatch.UpdateAll
        /// </summary>
        public static void UpdateAll()
        {
            EditorApplication.delayCall += () => RunUpdateAll();
        }

        static async void RunUpdateAll()
        {
            int code = 1;
            try
            {
                string Locks() => string.Join(", ", AgesInstaller.ReadInstalled().Values.OrderBy(p => p.Name).Select(p => $"{p.Name}={UpdateReport.Short(p.GitHash)}({p.Source})"));
                Debug.Log("AGES-HUB locked before: " + Locks());
                var report = await AgesUpdates.CheckNow();
                Debug.Log($"AGES-HUB check: status {report.Status} head {UpdateReport.Short(report.Head)} available {report.AvailableCount} notes {report.Notes.Count}{(report.NotesTruncated ? "+" : "")}");
                foreach (var u in report.Packages) Debug.Log($"AGES-HUB   {u.Name}: {u.State} {UpdateReport.Short(u.LockedHash)} {u.Note}");
                if (!report.Reached) throw new Exception("GitHub check did not work: " + report.Status + " " + report.Message);
                var catalog = AgesCatalog.LoadShipped();
                var plan = AgesUpdateChecker.PlanUpdateAll(report);
                Debug.Log("AGES-HUB update plan: " + string.Join(" | ", plan.AddIds));
                var job = AgesInstallRunner.RunBlocking(catalog, plan);
                if (job.Status != InstallJob.State.Succeeded) throw new Exception(job.Error + " | " + job.RawError);
                Debug.Log("AGES-HUB locked after: " + Locks());
                Debug.Log("AGES-PASS hub.updateAll: " + job.Description);
                code = 0;
            }
            catch (Exception e) { Debug.LogError("AGES-FAIL hub.updateAll: " + e); }
            EditorApplication.Exit(code);
        }

        /// <summary>Removes the packages named after -agesRemove, and every installed system that needs them (what "Remove all" does).</summary>
        public static void Remove()
        {
            int code = 1;
            try
            {
                var catalog = AgesCatalog.LoadShipped();
                var installed = AgesInstaller.ReadInstalled();
                var plan = new InstallPlan();
                foreach (string n in Names("-agesRemove"))
                {
                    var one = AgesInstaller.PlanRemove(catalog, n, installed, true);
                    if (!one.Ok) { plan.Error = one.Error; break; }
                    foreach (string r in one.RemoveNames) if (!plan.RemoveNames.Contains(r)) plan.RemoveNames.Add(r);
                }
                Debug.Log("AGES-HUB remove plan: " + (plan.Ok ? string.Join(" | ", plan.RemoveNames) : "ERROR " + plan.Error));
                var job = AgesInstallRunner.RunBlocking(catalog, plan);
                if (job.Status == InstallJob.State.Succeeded) { Debug.Log("AGES-PASS hub.remove: " + job.Description); code = 0; }
                else Debug.LogError("AGES-FAIL hub.remove: " + job.Error + " | " + job.RawError);
            }
            catch (Exception e) { Debug.LogError("AGES-FAIL hub.remove: " + e); }
            EditorApplication.Exit(code);
        }

        public static void Verify()
        {
            int failures = 0;
            foreach (string package in Names("-agesVerify"))
            {
                var info = UnityEditor.PackageManager.PackageInfo.FindForPackageName(package);
                if (info == null) { Debug.LogError($"AGES-FAIL hub.verify {package}: not installed"); failures++; continue; }
                Debug.Log($"AGES-HUB {package} {info.version} source={info.source} at {info.resolvedPath}");
                var holder = FindSystemClass(package);
                if (holder == null) { Debug.LogError($"AGES-FAIL hub.verify {package}: no system class with a Package constant and a Handle found"); failures++; continue; }
                try
                {
                    AgesHost.EnsureInitialized();
                    var handle = (SystemHandle)holder.GetProperty("Handle", BindingFlags.Public | BindingFlags.Static).GetValue(null);
                    handle.Open();
                    if (handle.IsAttached)
                        Debug.Log($"AGES-PASS hub.verify {package}: library ages_{handle.Name} loaded, generation {handle.Generation}, build {handle.BuildId}");
                    else { Debug.LogError($"AGES-FAIL hub.verify {package}: library did not attach"); failures++; }
                }
                catch (Exception e) { Debug.LogError($"AGES-FAIL hub.verify {package}: {(e is TargetInvocationException t ? t.InnerException : e)}"); failures++; }
            }
            // -agesShotDir given: take the Hub shots in this same session (they exit with the combined result).
            if (Array.IndexOf(Environment.GetCommandLineArgs(), "-agesShotDir") >= 0) { AgesWindowCapture.CaptureHubInstall(failures > 0); return; }
            EditorApplication.Exit(failures == 0 ? 0 : 1);
        }

        /// <summary>The static class that declares const Package == package and a static Handle (e.g. PhysSystem, VehicleSystem).</summary>
        static Type FindSystemClass(string package)
        {
            foreach (var asm in AppDomain.CurrentDomain.GetAssemblies())
            {
                if (!asm.GetName().Name.StartsWith("Ages.")) continue;
                Type[] types;
                try { types = asm.GetTypes(); } catch (ReflectionTypeLoadException e) { types = e.Types.Where(t => t != null).ToArray(); }
                foreach (var t in types)
                {
                    var f = t.GetField("Package", BindingFlags.Public | BindingFlags.Static);
                    if (f == null || !f.IsLiteral || !Equals(f.GetRawConstantValue(), package)) continue;
                    var p = t.GetProperty("Handle", BindingFlags.Public | BindingFlags.Static);
                    if (p != null && typeof(SystemHandle).IsAssignableFrom(p.PropertyType)) return t;
                }
            }
            return null;
        }
    }
}
