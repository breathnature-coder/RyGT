// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-926. Runs after a timed capture, outside the game. PresentMon 2.6.1 default CSV.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;

internal sealed class Sample
{
    internal double End, Ms, Busy, Display, Present;
#if GT7_TESS_FRAGMENT
    // PERF-GT7-932: parse optional fields only after PresentMon has finished.
    internal double CpuBusy, CpuWait, GpuWait, GpuLatency, DisplayInterval;
#endif
    internal static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    static double Number(string s)
    {
        double d;
        return double.TryParse(s, NumberStyles.Float, Inv, out d) &&
               !double.IsInfinity(d) && d >= 0 ? d : double.NaN;
    }

    internal static List<Sample> Read(string file, int pid)
    {
        var groups = new Dictionary<string, List<Sample>>();
        // The target is one of the two fixed GT7 filenames. No commas in its name.
        using (var csv = File.OpenText(file))
        {
            string header = csv.ReadLine();
            if (header == null) throw new InvalidDataException("没有采到呈现数据。");
            var cols = header.Split(',');
            Func<string, int> ix = key => Array.IndexOf(cols, key);
            int id = ix("ProcessID"), chain = ix("SwapChainAddress"), dt = ix("MsBetweenPresents");
#if GT7_TESS_FRAGMENT
            int cb = ix("MsCPUBusy"), cw = ix("MsCPUWait"), gw = ix("MsGPUWait");
            int gl = ix("MsGPULatency"), di = ix("MsBetweenDisplayChange");
#endif
            int busy = ix("MsGPUBusy"), display = ix("MsUntilDisplayed"), api = ix("MsInPresentAPI");
            if (id < 0 || chain < 0 || dt < 0)
                throw new InvalidDataException("PresentMon 列名不符合预期，请使用随附的版本。");
            string line;
            while ((line = csv.ReadLine()) != null)
            {
                if (line.Length == 0) continue;
                var v = line.Split(',');
                if (v.Length != cols.Length) throw new InvalidDataException("不完整的 CSV 行。");
                if (v[id] != pid.ToString(Inv)) continue;
                List<Sample> group;
                if (!groups.TryGetValue(v[chain], out group))
                {
                    groups.Add(v[chain], new List<Sample>());
                    continue; // first interval can straddle the hotkey
                }
                var ms = Number(v[dt]);
                if (!(ms > 0)) throw new InvalidDataException("无效帧间隔，已取消汇总。");
                group.Add(new Sample { Ms = ms, Busy = busy < 0 ? double.NaN : Number(v[busy]),
#if GT7_TESS_FRAGMENT
                    CpuBusy = cb < 0 ? double.NaN : Number(v[cb]),
                    CpuWait = cw < 0 ? double.NaN : Number(v[cw]),
                    GpuWait = gw < 0 ? double.NaN : Number(v[gw]),
                    GpuLatency = gl < 0 ? double.NaN : Number(v[gl]),
                    DisplayInterval = di < 0 ? double.NaN : Number(v[di]),
#endif
                    Display = display < 0 ? double.NaN : Number(v[display]),
                    Present = api < 0 ? double.NaN : Number(v[api]) });
            }
        }
        var rows = groups.Values.OrderByDescending(g => g.Count).FirstOrDefault();
        if (rows == null || rows.Count < 100)
            throw new InvalidDataException("有效帧数不足，请检查游戏是否在前台。");
        if (rows.Count < 0.95 * groups.Values.Sum(g => g.Count))
            throw new InvalidDataException("存在多个活跃交换链，请关闭额外叠加层再测。");
        double t = 0;
        foreach (var r in rows) r.End = t += r.Ms;
        // PERF-GT7-931: a truncated legacy trace must not pass as a 90-second run.
        double target = GT7Lows.CaptureSeconds * 1000.0;
        if (Math.Abs(t - target) > 1000)
            throw new InvalidDataException("采样时长异常，原始文件已保留。请只按一次热键，持续驾驶 " + GT7Lows.CaptureSeconds + " 秒。");
        // Exclude end-of-session spillover, keeping raw rows in the original file.
        rows.RemoveAll(r => r.End > target + 0.001);
        if (rows.Count == 0 || rows[rows.Count - 1].End < target - 1000)
            throw new InvalidDataException("有效采样时长不足，原始文件已保留。");
        foreach (var row in rows) row.End = Math.Min(target, Math.Round(row.End, 3));
        return rows;
    }
}

internal sealed class Stats
{
    internal const string Columns = "frames,ms,fps,low_1pct_fps,p95_ms,p99_ms,max_ms,over_17ms,n_50_to_under55,n_below50,below50_ms,longest_below50_ms,worst_halfsec_fps,gpu_samples,gpu_busy_mean_ms,gpu_busy_slow_ms,present_mean_ms,display_time_missing"
#if GT7_TESS_FRAGMENT
        + ",cpu_busy_ms,cpu_wait_ms,gpu_wait_ms,gpu_latency_ms,display_samples,display_over20,gpu_busy_over_budget"
#endif
        ;
    internal int N, Slow50, Slow55, Over17, GpuN, MissingDisplay;
    internal double Ms, Fps, Low, P95, P99, Worst, TotalSlow, Longest, Half, Gpu, SlowGpu, Present;
#if GT7_TESS_FRAGMENT
    internal double CpuBusy, CpuWait, GpuWait, GpuLatency;
    internal int DisplayN, DisplaySlow, GpuOver;
#endif
    static double Mean(IEnumerable<double> xs)
    {
        return xs.Where(x => !double.IsNaN(x)).DefaultIfEmpty(double.NaN).Average();
    }

    internal Stats(List<Sample> frames)
    {
        N = frames.Count;
        if (N == 0) throw new ArgumentException("没有完整帧。");
        var sorted = frames.Select(f => f.Ms).OrderBy(x => x).ToArray();
        Ms = sorted.Sum();
        Fps = 1000.0 * N / Ms;
        Low = 1000 / sorted.Skip(N - (N + 99) / 100).Average();
        P95 = sorted[(int)Math.Ceiling(.95 * N) - 1];
        P99 = sorted[(int)Math.Ceiling(.99 * N) - 1];
        Worst = sorted[N - 1];
        GpuN = frames.Count(f => !double.IsNaN(f.Busy));
        Gpu = Mean(frames.Select(f => f.Busy));
        SlowGpu = Mean(frames.Where(f => f.Ms > 20).Select(f => f.Busy));
        Present = Mean(frames.Select(f => f.Present));
        MissingDisplay = frames.Count(f => double.IsNaN(f.Display));
#if GT7_TESS_FRAGMENT
        CpuBusy = Mean(frames.Select(f => f.CpuBusy));
        CpuWait = Mean(frames.Select(f => f.CpuWait));
        GpuWait = Mean(frames.Select(f => f.GpuWait));
        GpuLatency = Mean(frames.Select(f => f.GpuLatency));
        DisplayN = frames.Count(f => f.DisplayInterval > 0);
        DisplaySlow = frames.Count(f => f.DisplayInterval > 20);
        GpuOver = frames.Count(f => f.Busy > 1000.0 / 60);
#endif
        double streak = 0, span = 0;
        Half = double.PositiveInfinity;
        int left = 0;
        for (int i = 0; i < N; ++i)
        {
            double dt = frames[i].Ms;
            if (dt > 17) ++Over17;
            if (dt > 20)
            {
                ++Slow50;
                TotalSlow += dt;
                streak += dt;
                Longest = Math.Max(Longest, streak);
            }
            else
            {
                if (dt > 1000.0 / 55) ++Slow55;
                streak = 0;
            }
            // Shortest trailing whole-frame interval spanning at least 0.5 s.
            span += dt;
            while (left < i && span - frames[left].Ms >= 500) span -= frames[left++].Ms;
            if (span >= 500) Half = Math.Min(Half, 1000.0 * (i - left + 1) / span);
        }
    }
    internal string Values()
    {
        return string.Join(",", new double[] { N, Ms, Fps, Low, P95, P99, Worst, Over17, Slow55,
            Slow50, TotalSlow, Longest, Half, GpuN, Gpu, SlowGpu, Present, MissingDisplay
#if GT7_TESS_FRAGMENT
            , CpuBusy, CpuWait, GpuWait, GpuLatency, DisplayN, DisplaySlow, GpuOver
#endif
            }
            .Select(x => double.IsNaN(x) || double.IsInfinity(x) ? "NA" : x.ToString("0.###", Sample.Inv)));
    }
}
