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
#if GT7_CONSTANTS
        // PERF-GT7-929: only the new memo may vary, never draw preparation or quality.
#if GT7_NATIVE_INPUTS
        // PERF-GT7-930
        var baseline = GT7Lows.InputProfile(false);
        var native = GT7Lows.InputProfile(true);
        Require(native.Count == baseline.Count && native.Keys.Where(k => baseline[k] != native[k]).Single() == "SHADGT_GT7_NATIVE_INPUTS");
        Require(native["SHADGT_GT7_NATIVE_INPUTS"] == "1" && baseline["SHADGT_GT7_NATIVE_INPUTS"] == "0");
        Require(native["SHADGT_GT7_CONSTANT_REUSE"] == "1" && native["SHADGT_NATIVE_PREPARE"] == "0");
        Require(!native.ContainsKey("SHADGT_MANUAL_INTERP") && native["SHADGT_INTERP_BY_ATTRIBUTE"] == "0");
        Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|SHADGT_GT7_NATIVE_INPUTS=0"}, native));
        Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|SHADGT_MANUAL_INTERP=0"}, native));
#if GT7_EXTENDED_INPUTS
        // PERF-GT7-931
        var trial = GT7Lows.ExtendedProfile(true);
        var reference = GT7Lows.ExtendedProfile(false);
        Require(trial.Count == reference.Count && trial.Keys.Where(k => trial[k] != reference[k]).Single() == "SHADGT_GT7_NATIVE_INPUTS");
        Require(trial["SHADGT_GT7_NATIVE_INPUTS"] == "2" && reference["SHADGT_GT7_NATIVE_INPUTS"] == "1");
        Require(GT7Lows.CaptureSeconds == 90 && trial["SHADGT_NATIVE_PREPARE"] == "0");
#endif
#if GT7_LONG_CAPTURE
#if GT7_TESS_FRAGMENT
        // PERF-GT7-932: D and F keep the same picture settings and D interpolation.
#if GT7_HOT_COLOUR
        // PERF-GT7-935: one variable separates both warmed ordinary Release arms.
        var hot = GT7Lows.HotColourProfile(true);
        var cold = GT7Lows.HotColourProfile(false);
        Require(hot.Count == cold.Count &&
                hot.Keys.Where(k => hot[k] != cold[k]).Single() == "SHADGT_GT7_HOT_COLOUR");
        Require(hot["SHADGT_GT7_HOT_COLOUR"] == "1" && cold["SHADGT_GT7_HOT_COLOUR"] == "0");
        Require(hot["SHADGT_GT7_TESS_FRAGMENT"] == "1" && hot["SHADGT_GT7_NATIVE_INPUTS"] == "1" &&
                hot["SHADGT_PARALLEL_RECORDING"] == "0" && hot["SHADGT_PIPELINE_LTO"] == "0" &&
                hot["SHADGT_PRECOMPILE_LIBRARIES_ONLY"] == "0");
        Require(!hot.ContainsKey("SHADGT_DIAG_GT7_PASS_PROFILE"));
        Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|SHADGT_GT7_HOT_COLOUR=0"}, hot));
#if GT7_UNIFORM_FLAT
        var uniform = GT7Lows.UniformFlatProfile(true);
        var storage = GT7Lows.UniformFlatProfile(false);
        Require(uniform.Count == storage.Count &&
                uniform.Keys.Where(k => uniform[k] != storage[k]).Single() == "SHADGT_GT7_UNIFORM_FLAT");
        Require(storage.Keys.All(k => storage[k] == hot[k]));
        Require(uniform["SHADGT_GT7_UNIFORM_FLAT"] == "1" && storage["SHADGT_GT7_UNIFORM_FLAT"] == "0");
        Require(uniform["SHADGT_GT7_HOT_COLOUR"] == "1" && uniform["SHADGT_PARALLEL_RECORDING"] == "0");
        Require(!uniform.ContainsKey("SHADGT_DIAG_GT7_PASS_PROFILE") && GT7Lows.CaptureSeconds == 90);
        Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|SHADGT_GT7_UNIFORM_FLAT=0"}, uniform));
#endif
#endif
#if GT7_PASS_PROFILE
        // DIAG-GT7-933: one experimental option, QPC-aligned raw capture.
        var sparse = GT7Lows.PassProfile(true);
#if GT7_CROWD_PROFILE
        // DIAG-GT7-941: no accidental reuse of the I or F profiles.
        var expectedH = GT7Lows.HotColourProfile(true);
        Require(sparse.Count == expectedH.Count + 1 && expectedH.All(e => sparse[e.Key] == e.Value));
        Require(sparse["SHADGT_GT7_UNIFORM_FLAT"] == "0" && sparse["SHADGT_GT7_HOT_COLOUR"] == "1");
#endif
        var noProbe = GT7Lows.PassProfile(false);
        Require(sparse.Count == noProbe.Count &&
                sparse.Keys.Where(k => sparse[k] != noProbe[k]).Single() == "SHADGT_DIAG_GT7_PASS_PROFILE");
        Require(sparse["SHADGT_DIAG_GT7_PASS_PROFILE"] == "1" && noProbe["SHADGT_DIAG_GT7_PASS_PROFILE"] == "0");
        Require(sparse["SHADGT_GT7_TESS_FRAGMENT"] == "1" && sparse["SHADGT_NATIVE_PREPARE"] == "0");
        Require(GT7Lows.Arguments(77, "sample", "test.csv").Contains(" --qpc_time "));
        // DIAG-GT7-934: old four-list saturation and partial query reads are not complete.
        Require(GT7Lows.CompleteCoverage("DIAG-GT7-934-COVER seen=73 captured=73 valid=73"));
        Require(!GT7Lows.CompleteCoverage("DIAG-GT7-934-COVER seen=73 captured=4 valid=4"));
        Require(!GT7Lows.CompleteCoverage("DIAG-GT7-934-COVER seen=73 captured=73 valid=71"));
        Require(!GT7Lows.CompleteCoverage("DIAG-GT7-934-COVER seen=0 captured=0 valid=0"));
        Require(!GT7Lows.CompleteCoverage("DIAG-GT7-934-COVER seen=73 captured=73"));
        Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|SHADGT_DIAG_GT7_PASS_PROFILE=0"}, sparse));
#endif
        var split = GT7Lows.TessProfile(true);
        var original = GT7Lows.TessProfile(false);
        Require(split.Count == original.Count && split.Keys.Where(k => split[k] != original[k]).Single() == "SHADGT_GT7_TESS_FRAGMENT");
        Require(split["SHADGT_GT7_TESS_FRAGMENT"] == "1" && original["SHADGT_GT7_TESS_FRAGMENT"] == "0");
        Require(split["SHADGT_GT7_NATIVE_INPUTS"] == "1" && split["SHADGT_TESSELLATION"] == "1");
        Require(split["SHADGT_PIPELINE_LTO"] == "0" && split["SHADGT_SHADER_OBJECT"] == "0" && split["SHADGT_GPL"] == "1");
        Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|SHADGT_GT7_TESS_FRAGMENT=0"}, split));
        Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|SHADGT_DISABLE_PERF=79"}, split));
#endif
        var late = new List<Sample>();
        for (int second = 0; second < 90; ++second)
        {
            int fps = second >= 86 ? 45 : 60;
            for (int j = 1; j <= fps; ++j)
                late.Add(new Sample { End = second * 1000 + 1000.0 * j / fps, Ms = 1000.0 / fps });
        }
        Require(GT7Lows.WorstStart(late) == 87);
        Require(GT7Lows.Slice(late, 61, 90).Count == 1740);
#endif
        var track = new List<Sample>();
        for (int i = 0; i < 30; i++)
        {
            int n = i >= 26 ? 48 : 60;
            for (int j = 1; j <= n; j++)
                track.Add(new Sample { End = i * 1000 + 1000.0 * j / n, Ms = 1000.0 / n });
        }
        Require(GT7Lows.WorstStart(track) == 27);
        Require(GT7Lows.Slice(track, 27, 30).Count == 192 && GT7Lows.Slice(track, 1, 4).Count == 240);
        track.RemoveRange(track.Count - 4, 4);
        Require(GT7Lows.WorstStart(track) == 27);
#endif
        var off = GT7Lows.ConstantsProfile(false);
        var on = GT7Lows.ConstantsProfile(true);
        Require(on.Count == off.Count && on.Keys.Where(k => off[k] != on[k]).Single() == "SHADGT_GT7_CONSTANT_REUSE");
        Require(on["SHADGT_GT7_CONSTANT_REUSE"] == "1" && off["SHADGT_GT7_CONSTANT_REUSE"] == "0");
        Require(on["SHADGT_NATIVE_PREPARE"] == "0" && on["SHADGT_SMALL_BUFFER_COPY"] == "4096");
        Reject<InvalidOperationException>(() => GT7Lows.CheckOverrides(new [] {"env=1|SHADGT_GT7_CONSTANT_REUSE=0"}, on));
        var label = GT7Lows.SettingsLabel(@"{""GPU"":{""ps4_pro_mode"":""custom"",""ps4_pro_checkerboard"":true,""ps4_pro_lod"":true,""ps4_pro_blur"":true,""race_fps_lock"":60}}");
        Require(GT7Lows.SameQuality(label));
        foreach (var drop in new [] {"_lod", "_blur", "_4k", "_60", "_noConfiguredFG"})
            Require(!GT7Lows.SameQuality(label.Replace(drop, "")));
#endif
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
        // FIX-GT7-928: do not claim a standard preset when reading Custom or legacy data.
        Require(GT7Lows.SettingsLabel("{\"GPU\":{\"race_fps_lock\":60}}") == "missing_60_noConfiguredFG");
        foreach (var mode in new [] {"off", "1080p", "4k", "full"})
            Require(GT7Lows.SettingsLabel("{\"GPU\":{\"ps4_pro_mode\":\"" + mode + "\"}}").StartsWith(mode + "_"));
        Require(GT7Lows.SettingsLabel("{\"GPU\":{\"ps4_pro_mode\":\"custom\",\"ps4_pro_lod\":true,\"ps4_pro_checkerboard\":true}}").StartsWith("custom_4k_lod_"));
        Require(GT7Lows.SettingsLabel("{\"GPU\":{\"ps4_pro_mode\":\"custom\"}}").StartsWith("custom_noCB_"));
        Require(GT7Lows.SettingsLabel("{\"GPU\":{\"ps4_pro_mode\":\"=wrong\"}}").StartsWith("unrecognized_"));
        var args = GT7Lows.Arguments(77, "test", "A B.csv");
        Require(args.Contains("--process_id 77 ") && args.Contains("--no_track_input ") &&
            args.Contains("--timed " + GT7Lows.CaptureSeconds + " ") && !args.Contains("--restart_as_admin"));
        // Replay the failed session and inspect launch requests without invoking UAC on CI.
        const string denied = "warning: PresentMon requires elevated privilege\r\nerror: failed to start trace session: access denied.\r\n";
        Require(GT7Lows.NeedsConsent(6, denied, false));
        Require(!GT7Lows.NeedsConsent(6, denied, true));
        Require(!GT7Lows.NeedsConsent(0, denied, false));
        Require(!GT7Lows.NeedsConsent(5, denied, false));
        Require(!GT7Lows.NeedsConsent(6, "error: failed to start trace session: file not found.", false));
        Require(!GT7Lows.NeedsConsent(6, "warning: PresentMon requires elevated privilege", false));
        var normal = GT7Lows.Monitor(args, false);
        var retry = GT7Lows.Monitor(args, true);
        Require(!normal.UseShellExecute && normal.RedirectStandardError && normal.Verb == "");
        Require(retry.UseShellExecute && !retry.RedirectStandardError && retry.Verb == "runas");
        Require(normal.FileName == retry.FileName && Path.GetFileName(retry.FileName) == "PresentMon-2.6.1-x64.exe");
        Require(normal.Arguments == retry.Arguments && retry.Arguments.Contains("--process_id 77 "));
        var dir = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N")));
        try {
            var csv = Path.Combine(dir.FullName, "test.csv");
            var lines = new List<string> {
                "Application,ProcessID,SwapChainAddress,MsBetweenPresents,MsGPUBusy,MsUntilDisplayed,MsInPresentAPI",
                "GT7.exe,11,0x22,1000,4,2,0.2", "GT7.exe,77,0x22,800,4,2,0.2"
            };
            string fast = "GT7.exe,77,0x22,16.6666666667,12.5,2,0.2";
            int expected = GT7Lows.CaptureSeconds * 60;
#if GT7_LONG_CAPTURE
            Require(args.Contains("--timed 90 ") && retry.Arguments.Contains("--timed 90 "));
            File.WriteAllLines(csv, lines.Concat(Enumerable.Repeat(fast, 1800)));
            Reject<InvalidDataException>(() => Sample.Read(csv, 77));
            File.WriteAllLines(csv, lines.Concat(Enumerable.Repeat(fast, expected - 3)));
            Require(Sample.Read(csv, 77).Count == expected - 3);
            File.WriteAllLines(csv, lines.Concat(Enumerable.Repeat(fast, expected + 3)));
            Require(Sample.Read(csv, 77).Count == expected);
#endif
            lines.AddRange(Enumerable.Repeat(fast, expected));
            File.WriteAllLines(csv, lines, Encoding.UTF8);
            var rows = Sample.Read(csv, 77);
            var s = new Stats(rows);
            Require(s.N == expected && s.Slow50 == 0 && Math.Abs(s.Fps - 60) < .001);
            Require(Math.Abs(s.Low - 60) < .001 && Math.Abs(s.Half - 60) < .001);
            Require(s.GpuN == expected && Math.Abs(s.Gpu - 12.5) < .001 && double.IsNaN(s.SlowGpu));
            rows[100].Ms = 25; rows[101].Ms = 30; rows[103].Ms = 24;
            rows[102].Ms = 20; rows[107].Ms = 1000.0 / 55;
            s = new Stats(rows);
            Require(s.Slow50 == 3 && s.Slow55 == 1 && s.Longest == 55 && s.TotalSlow == 79);
            Require(s.Low < 60 && s.Half < 60 && s.Worst == 30 && s.P99 < 17);
            var result = Path.Combine(dir.FullName, "summary.csv");
            GT7Lows.Save(result, "x", "A", "4k", rows);
            GT7Lows.Save(result, "y", "B", "4k", rows);
            var output = File.ReadAllLines(result);
#if GT7_NATIVE_INPUTS
            Require(output.Count(line => line.Contains(",s27-s30,")) == 2);
            Require(output.Count(line => line.Contains(",worst4s-")) == 2);
#elif GT7_CONSTANTS
            Require(output.Count(line => line.Contains(",s15-s20,")) == 2);
#endif
#if GT7_LONG_CAPTURE
            foreach (string interval in new [] {"s1-s30","s31-s60","s61-s90"})
                Require(output.Count(line => line.Contains("," + interval + ",1800,")) == 2);
            Require(output.Count(line => line.Contains(",s90,")) == 2);
            Require(!output.Any(line => line.Contains(",s91,")));
#if GT7_TESS_FRAGMENT
            foreach (string scope in new [] {",s15-s31,1020,",",s23-s26,240,",",s39-s42,240,",",s59-s72,840,"})
                Require(output.Count(line => line.Contains(scope)) == 2);
            Require(double.IsNaN(s.GpuWait) && double.IsNaN(s.CpuBusy) && s.DisplayN == 0);
            File.WriteAllLines(csv, lines.Select((line, i) => line + (i == 0 ?
                ",MsCPUBusy,MsCPUWait,MsGPUWait,MsGPULatency,MsBetweenDisplayChange" :
                (i == 3 ? ",NA,NA,NA,NA,25" : ",16,0.5,2,3,16.67"))));
            var extended = new Stats(Sample.Read(csv, 77));
            Require(extended.DisplaySlow == 1 && extended.DisplayN == expected);
            Require(extended.GpuWait == 2 && extended.GpuLatency == 3 && extended.GpuOver == 0);
            Require(extended.CpuBusy == 16 && extended.CpuWait == .5);
            Require(extended.Values().EndsWith(",16,0.5,2,3,5400,1,0"));
#endif
#endif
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
