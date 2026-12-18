// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-926. CI exercises the packaged analyser without a game, GPU or ETW session.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

class Checks
{
    static int passed;
    static void Require(bool yes)
    {
        if (!yes) throw new Exception("Failed check " + (passed + 1));
        ++passed;
    }
    static void Reject<T>(Action action) where T:Exception
    {
        try { action(); }
        catch (T) { ++passed; return; }
        throw new Exception("Missing rejection at " + (passed + 1));
    }
    public static int Main()
    {
        var a = GT7Lows.Profile(false);
        var b = GT7Lows.Profile(true);
        Require(a.Count == b.Count && a.Keys.Where(k => a[k] != b[k]).Single() == "SHADGT_NATIVE_PREPARE");
        Require(a["SHADGT_NATIVE_PREPARE"] == "0" && b["SHADGT_NATIVE_PREPARE"] == "1");
        Require(b["SHADGT_NATIVE_PREPARE_WORKERS"] == "2" && b["SHADGT_NATIVE_PREPARE_FORCE"] == "0");
        Require(b["SHADGT_NATIVE_PREPARE_MENUS"] == "0" && b["SHADGT_PREPARED_LIFETIME"] == "1");
        GT7Lows.CheckOverrides(new [] { "env=0|SHADGT_NATIVE_PREPARE_FORCE=1", "other=data" }, b);
        foreach (string key in new [] { "SHADGT_NATIVE_PREPARE_FORCE=1", "shadgt_native_prepare=0",
            "SHADGT_TESS_LDS_EMULATION=2", "SHADGT_NATIVE=0", "SHADGT_FPS_LOCK=30" })
            Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|" + key}, b));
        Require(GT7Lows.SettingsLabel("{\"GPU\":{\"race_fps_lock\":60,\"ps4_pro_mode\":\"4k\"}}") == "4k_60_noConfiguredFG");
        Require(GT7Lows.SettingsLabel("{\"GPU\":{\"race_fps_lock\":60,\"ps4_pro_mode\":\"full\",\"dlssg_enabled\":true}}") == "full_60_fg");
        Require(GT7Lows.SettingsLabel("{}") == "unknown");
        var args = GT7Lows.Arguments(77, "test", "A B.csv");
        Require(args.Contains("--process_id 77 ") && args.Contains("--no_track_input ") &&
            args.Contains("--timed 30 ") && !args.Contains("--restart_as_admin"));
        var dir = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N")));
        try {
            var csv = Path.Combine(dir.FullName, "test.csv");
            var lines = new List<string> {
                "Application,ProcessID,SwapChainAddress,MsBetweenPresents,MsGPUBusy,MsUntilDisplayed,MsInPresentAPI",
                "GT7.exe,11,0x22,1000,4,2,0.2", "GT7.exe,77,0x22,800,4,2,0.2"
            };
            string fast = "GT7.exe,77,0x22,16.6666666667,12.5,2,0.2";
            lines.AddRange(Enumerable.Repeat(fast, 1800));
            File.WriteAllLines(csv, lines, Encoding.UTF8);
            var rows = Sample.Read(csv, 77);
            var s = new Stats(rows);
            Require(s.N == 1800 && s.Slow50 == 0 && Math.Abs(s.Fps - 60) < .001);
            Require(Math.Abs(s.Low - 60) < .001 && Math.Abs(s.Half - 60) < .001);
            Require(s.GpuN == 1800 && Math.Abs(s.Gpu - 12.5) < .001 && double.IsNaN(s.SlowGpu));
            rows[100].Ms = 25; rows[101].Ms = 30; rows[103].Ms = 24;
            rows[102].Ms = 20; rows[107].Ms = 1000.0 / 55;
            s = new Stats(rows);
            Require(s.Slow50 == 3 && s.Slow55 == 1 && s.Longest == 55 && s.TotalSlow == 79);
            Require(s.Low < 60 && s.Half < 60 && s.Worst == 30 && s.P99 < 17);
            var result = Path.Combine(dir.FullName, "summary.csv");
            GT7Lows.Save(result, "x", "A", "4k", rows);
            GT7Lows.Save(result, "y", "B", "4k", rows);
            var output = File.ReadAllLines(result);
            Require(output.All(line => line.Split(',').Length == output[0].Split(',').Length));
            Require(output.Count(line => line.Contains(",total,")) == 2 && output.Count(line => line.StartsWith("run,")) == 1);
            File.WriteAllLines(csv, lines.Take(500));
            Reject<InvalidDataException>(() => Sample.Read(csv, 77));
            File.WriteAllLines(csv, lines.Concat(Enumerable.Repeat(fast.Replace("0x22","0x33"), 500)));
            Reject<InvalidDataException>(() => Sample.Read(csv, 77));
            File.WriteAllLines(csv, lines.Concat(new [] {fast.Replace("16.6666666667","NaN")}));
            Reject<InvalidDataException>(() => Sample.Read(csv, 77));
            File.WriteAllLines(csv, lines.Select(x => x.Replace("12.5","NA")));
            Require(new Stats(Sample.Read(csv, 77)).GpuN == 0);
            File.WriteAllLines(csv, new [] { "kind,t0,t1,t2,t3,arg" });
            Reject<InvalidDataException>(() => Sample.Read(csv, 77));
        }
        finally { dir.Delete(true); }
        Console.WriteLine("Passed " + passed + " checks");
        return 0;
    }
}
