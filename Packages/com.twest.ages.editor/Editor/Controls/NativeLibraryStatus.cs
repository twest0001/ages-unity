// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Linq;
using Ages.EditorTools;
using UnityEngine.UIElements;

namespace Ages.EditorKit
{
    /// <summary>
    /// Status of one native system library (e.g. "hsm"): loaded or not, build id,
    /// generation, memory, whether a newer dev build is waiting, the last swap, and
    /// Swap now / Revert / History buttons. Compact mode is a single chip for headers.
    /// Call Refresh() from the owner's timer.
    /// </summary>
    public sealed class NativeLibraryStatus : VisualElement
    {
        public readonly string System;
        readonly string _package;
        readonly bool _compact;
        readonly StatusChip _chip = new StatusChip();
        readonly StatsPanel _stats;
        readonly Button _swap, _revert;

        /// <param name="package">Package that ships the binary; lets the view find it before the system is first used.</param>
        public NativeLibraryStatus(string system, string package = null, bool compact = false)
        {
            System = system;
            _package = package;
            _compact = compact;
            AddToClassList("ages-libstatus");
            if (compact)
            {
                Add(_chip);
                _chip.RegisterCallback<ClickEvent>(_ => SwapHistoryWindow.Open());
            }
            else
            {
                var row = new VisualElement();
                row.AddToClassList("ages-row");
                row.AddToClassList("ages-wrap");
                var name = new Label(SystemPaths.FileName(system));
                name.AddToClassList("ages-bold");
                row.Add(name);
                row.Add(_chip);
                var spacer = new VisualElement();
                spacer.AddToClassList("ages-spacer");
                row.Add(spacer);
                _swap = new Button(() => HotSwap.Request(System)) { text = "Swap now", tooltip = "Reload this library at the next frame boundary; state moves across." };
                _revert = new Button(() => HotSwap.Revert(System)) { text = "Revert", tooltip = "Swap back to the image loaded before the current one." };
                row.Add(_swap);
                row.Add(_revert);
                row.Add(new Button(SwapHistoryWindow.Open) { text = "History" });
                Add(row);
                _stats = new StatsPanel();
                Add(_stats);
            }
            Refresh();
        }

        public void Refresh()
        {
            var h = SystemHandle.Find(System);
            bool attached = h != null && h.IsAttached;
            string dev = SystemPaths.DevOutput(System);
            bool devExists = File.Exists(dev);
            var last = HotSwap.History.LastOrDefault(r => r.System == System);

            string packagedFile = PackagedPath(h);
            bool onDisk = devExists || (packagedFile != null && File.Exists(packagedFile));
            if (!attached && !onDisk)
                _chip.Set(AgesStatus.Error, _compact ? $"{System}: missing" : "missing: no binary on disk",
                    $"No {SystemPaths.FileName(System)} was found for this OS in the package's Plugins folder or in native/out. The system cannot load; reinstall the package or build the library.");
            else if (!attached)
                _chip.Set(AgesStatus.Ok, _compact ? $"{System}: on disk" : "on disk, not loaded yet",
                    "The binary is present and loads when a component that uses the system is in the scene or in Play mode. Nothing is wrong.");
            else if (last != null && !last.Succeeded)
                _chip.Set(AgesStatus.Error, _compact ? $"{System} gen {h.Generation}" : $"gen {h.Generation}, last swap failed",
                    $"Last swap failed: {AgesCore.ResultName(last.Report.result)}. The previous image is still running.");
            else
                _chip.Set(AgesStatus.Ok, _compact ? $"{System} gen {h.Generation}" : $"loaded, gen {h.Generation}",
                    $"build {h.BuildId}");

            if (_compact) return;
            _swap.SetEnabled(attached);
            _revert.SetEnabled(attached && HotSwap.CanRevert(System));
            if (attached)
            {
                var s = h.Stats();
                _stats.Set("Build", h.BuildId);
                _stats.Set("Memory", $"{StatsPanel.Bytes(s.live_bytes)} live · {s.live_allocs} allocs · peak {StatsPanel.Bytes(s.peak_bytes)}");
            }
            else
            {
                _stats.Set("Build", packagedFile != null && File.Exists(packagedFile)
                    ? $"packaged, {File.GetLastWriteTime(packagedFile):yyyy-MM-dd HH:mm}" : "no packaged binary for this OS",
                    packagedFile != null && File.Exists(packagedFile) ? AgesStatus.Ok : (devExists ? (AgesStatus?)null : AgesStatus.Error));
            }
            _stats.Set("Dev build", devExists ? $"{File.GetLastWriteTime(dev):yyyy-MM-dd HH:mm:ss} ({SystemPaths.Preset})" : "none",
                devExists ? AgesStatus.Ok : (AgesStatus?)null);
            _stats.Set("Last swap", last == null ? "none this session"
                : $"{last.Time:HH:mm:ss} {(last.Succeeded ? "OK" : "FAILED " + AgesCore.ResultName(last.Report.result))} · {last.Milliseconds:F1} ms",
                last == null ? (AgesStatus?)null : last.Succeeded ? AgesStatus.Ok : AgesStatus.Error);
        }

        string PackagedPath(SystemHandle h)
        {
            if (h != null) return SystemPaths.Packaged(h);
            return _package == null ? null : SystemPaths.Packaged(_package, System);
        }
    }
}
