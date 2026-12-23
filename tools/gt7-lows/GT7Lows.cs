// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-926. No renderer modifications. Launch with per-process options only.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;

internal static class GT7Lows
{
#if GT7_CONSTANTS
    // PERF-GT7-929: pin to the exact PRX from the same Windows Release build.
    const string Release = Pinned.Renderer;
    internal static Dictionary<string,string> ConstantsProfile(bool enable)
    {
        var values = Profile(false);
        values["SHADGT_GT7_CONSTANT_REUSE"] = enable ? "1" : "0";
        values["SHADGT_NATIVE_REUSE"] = "1";
        values["SHADGT_SMALL_BUFFER_COPY"] = "4096";
        values["SHADGT_COMPUTE_PREFIX_SNAPSHOT"] = "1";
        return values;
    }
#if GT7_NATIVE_INPUTS
    // PERF-GT7-930: both arms retain C's constant memo and the original arithmetic flags.
    internal static Dictionary<string,string> InputProfile(bool enable)
    {
        var options = ConstantsProfile(true);
        options["SHADGT_GT7_NATIVE_INPUTS"] = enable ? "1" : "0";
        options["SHADGT_INTERP_BY_ATTRIBUTE"] = "0";
        // An explicit manual override changes the store key even on NVIDIA.
        // Keep C's warm store by accepting the original default instead.
        return options;
    }
#if GT7_EXTENDED_INPUTS
    // PERF-GT7-931: E and D differ only in the shader input mode.
    internal static Dictionary<string,string> ExtendedProfile(bool enable)
    {
        var options = InputProfile(true);
        if (enable) options["SHADGT_GT7_NATIVE_INPUTS"] = "2";
        return options;
    }
#endif
#if GT7_TESS_FRAGMENT
    // PERF-GT7-932: the only experimental variable is split fragment compilation.
    internal static Dictionary<string,string> TessProfile(bool enable)
    {
        var options = InputProfile(true);
        options["SHADGT_GT7_TESS_FRAGMENT"] = enable ? "1" : "0";
        options["SHADGT_GPL"] = "1";
        options["SHADGT_NO_LIBRARIES"] = "0";
        options["SHADGT_PIPELINE_LTO"] = "0";
        options["SHADGT_SHADER_OBJECT"] = "0";
        options["SHADGT_TESSELLATION"] = "1";
        return options;
    }
#if GT7_HOT_COLOUR
    // PERF-GT7-935: both arms keep F's translation and identical serial settings.
    internal static Dictionary<string,string> HotColourProfile(bool enable)
    {
        var options = TessProfile(true);
        options["SHADGT_PARALLEL_RECORDING"] = "0";
        options["SHADGT_PRECOMPILE_LIBRARIES_ONLY"] = "0";
        options["SHADGT_GT7_HOT_COLOUR"] = enable ? "1" : "0";
        options["SHADGT_GT7_UNIFORM_FLAT"] = "0";
        return options;
    }
#if GT7_UNIFORM_FLAT
    // PERF-GT7-938: both arms keep H; only the uniform flatbuf switch differs.
    internal static Dictionary<string,string> UniformFlatProfile(bool enable)
    {
        var options = HotColourProfile(true);
        options["SHADGT_GT7_UNIFORM_FLAT"] = enable ? "1" : "0";
        return options;
    }
#endif
#endif
#if GT7_PASS_PROFILE
    // DIAG-GT7-934: both arms keep the F rendering path and cache. Only sparse sampling differs.
    internal static Dictionary<string,string> PassProfile(bool enable)
    {
#if GT7_CROWD_PROFILE
        var options = HotColourProfile(true); // DIAG-GT7-941: pin both groups to H
#else
        var options = TessProfile(true);
#endif
        options["SHADGT_PARALLEL_RECORDING"] = "0"; // sample the serial native stream
        options["SHADGT_DIAG_GT7_PASS_PROFILE"] = enable ? "1" : "0";
        return options;
    }
#endif
#endif
    internal static int WorstStart(List<Sample> frames)
    {
        // Whole-second start, allowing a partial final bucket at capture end.
        int best = 0;
        double worst = double.PositiveInfinity;
        for (int s = 0; s <= CaptureSeconds - 4; ++s)
        {
            var part = Slice(frames, s + 1, s + 4);
            double duration = part.Sum(f => f.Ms);
            if (duration < 3800) continue;
            double rate = 1000.0 * part.Count / duration;
            if (rate < worst) { best = s + 1; worst = rate; }
        }
        return best;
    }
    internal static List<Sample> Slice(List<Sample> frames, int first, int last)
    {
        return frames.Where(f => f.End > (first - 1) * 1000 && f.End <= last * 1000).ToList();
    }
#endif
    internal static bool SameQuality(string label)
    {
        return label == "custom_4k_lod_blur_60_noConfiguredFG";
    }
#else
    const string Release = "7c06119b3ef3ef79f2f7ab13fdb73b958bd15e87aacb756fac0be94d90eca46b";
#endif
    // PERF-GT7-931: PresentMon and validation use the same duration.
#if GT7_LONG_CAPTURE
    internal const int CaptureSeconds = 90;
#else
    internal const int CaptureSeconds = 30;
#endif
    const string Launcher = "RyGTLauncher.exe";
    static readonly string Home = AppDomain.CurrentDomain.BaseDirectory;
    static readonly string Root = File.Exists(Path.Combine(Home, Launcher)) ? Home :
        Path.GetFullPath(Path.Combine(Home, ".."));
    static readonly string[] Exes = { "Gran Turismo 7", "GT7" };

    static string Hash(string path)
    {
        using (var stream = File.OpenRead(path))
        using (var sha = SHA256.Create())
            return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", "").ToLowerInvariant();
    }
    internal static Dictionary<string, string> Profile(bool b)
    {
        // Both arms request the same settings except for the prepared-draw switch.
        return new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase) {
            { "SHADGT_NATIVE_PREPARE", b ? "1" : "0" },
            { "SHADGT_NATIVE_PREPARE_WORKERS", "2" },
            { "SHADGT_NATIVE_PREPARE_FORCE", "0" },
            { "SHADGT_NATIVE_PREPARE_MENUS", "0" },
            { "SHADGT_PREPARED_LIFETIME", "1" }
        };
    }

    internal static void CheckOverrides(IEnumerable<string> entries, Dictionary<string,string> options)
    {
        foreach (string s in entries)
        {
#if GT7_PASS_PROFILE
            string probe;
            if (options.TryGetValue("SHADGT_DIAG_GT7_PASS_PROFILE", out probe) && probe == "1" &&
                (s.Trim().Equals("stdout_level=Error", StringComparison.OrdinalIgnoreCase) ||
                 s.Trim().Equals("stdout_level=Critical", StringComparison.OrdinalIgnoreCase)))
                throw new InvalidOperationException("采样版保留 Warning 日志级别，否则阶段样本无法写出。");
#endif
            string[] row = s.Split(new char[] {'='}, 3);
            if (row.Length != 3 || row[0].Trim() != "env" || !row[1].StartsWith("1|")) continue;
            string name = row[1].Substring(2).ToUpperInvariant();
#if GT7_NATIVE_INPUTS
            if ((name == "SHADGT_MANUAL_INTERP" || name == "SHADGT_MANUAL_INTERP_ALL") && row[2].Length > 0)
                throw new InvalidOperationException("请先恢复默认插值设置，停用 " + name);
#endif
#if GT7_TESS_FRAGMENT
            if (name == "SHADGT_DISABLE_PERF" && row[2].Length > 0)
                throw new InvalidOperationException("对照时请先停用 SHADGT_DISABLE_PERF。");
#endif
            string expected;
            if ((options.TryGetValue(name, out expected) && expected != row[2]) ||
                (name == "SHADGT_TESS_LDS_EMULATION" && row[2] != "0" && row[2] != "") ||
                name == "SHADGT_NATIVE" && row[2] == "0" ||
                name == "SHADGT_FPS_LOCK" || name.StartsWith("SHADGT_NEO") || name.StartsWith("RYGT_NEO"))
                throw new InvalidOperationException("启动器高级选项可能覆盖本次测试，请先停用 " + name);
        }
    }
    // FIX-GT7-928: resuming an existing game does not set or assume a profile.
    static void CheckRelease()
    {
        if (!File.Exists(Path.Combine(Root, Launcher)))
            throw new FileNotFoundException("请将工具目录放在 RyGTLauncher.exe 旁边。");
        if (Hash(Path.Combine(Root, "libs", "libSceVideoOut.prx")) != Release)
#if GT7_CONSTANTS
            throw new InvalidOperationException("当前 PRX 与本工具指定的版本不符。请核对工具目录、渲染器版本和随附说明。");
#else
            throw new InvalidOperationException("渲染器与 Release 64963289 不匹配。请确认已换回性能版。");
#endif
    }
    static void CheckSetup(Dictionary<string,string> options)
    {
        CheckRelease();
#if GT7_NATIVE_INPUTS
        foreach (var k in new [] {"SHADGT_MANUAL_INTERP", "SHADGT_MANUAL_INTERP_ALL"})
            if (!string.IsNullOrEmpty(Environment.GetEnvironmentVariable(k)))
                throw new InvalidOperationException("请先移除环境中的自定义插值设置 " + k);
#endif
#if GT7_TESS_FRAGMENT
        if (!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("SHADGT_DISABLE_PERF")))
            throw new InvalidOperationException("对照时请先清除环境中的 SHADGT_DISABLE_PERF。");
#endif
        var lds = Environment.GetEnvironmentVariable("SHADGT_TESS_LDS_EMULATION");
        if ((!string.IsNullOrEmpty(lds) && lds != "0") ||
            Environment.GetEnvironmentVariable("SHADGT_NATIVE") == "0")
            throw new InvalidOperationException("当前环境修改了 LDS 或关闭了原生渲染，请保留安全设置并退出本次对照。");
        string ini = Path.Combine(Root, "CUSA24769.RyGT.ini");
        if (File.Exists(ini)) CheckOverrides(File.ReadLines(ini), options);
    }
    internal static string SettingsLabel(string json)
    {
        var data = new JavaScriptSerializer().DeserializeObject(json) as Dictionary<string, object>;
        object item;
        var gpu = data != null && data.TryGetValue("GPU", out item) ? item as Dictionary<string, object> : null;
        if (gpu == null) return "unknown";
        Func<string,object> get = key => { object v; return gpu.TryGetValue(key, out v) ? v : null; };
        // FIX-GT7-928: preserve the launcher's preset and all six Custom switches.
        var mode = get("ps4_pro_mode") as string;
        if (string.IsNullOrEmpty(mode)) mode = "missing";
        else if (mode == "custom")
        {
            mode += object.Equals(get("ps4_pro_checkerboard"), true) ? "_4k" : "_noCB";
            foreach (string effect in new [] {"lod", "blur", "replays60", "replay_blur", "garage60"})
                if (object.Equals(get("ps4_pro_" + effect), true)) mode += "_" + effect;
        }
        else if (mode != "4k" && mode != "full" && mode != "1080p" && mode != "off")
            mode = "unrecognized";
        return mode + (object.Equals(get("race_fps_lock"), 60) ? "_60" : "_other") +
            ((object.Equals(get("framegen_enabled"),true) || object.Equals(get("dlssg_enabled"),true)) ?
                "_fg" : "_noConfiguredFG");
    }
    static string ReadLabel()
    {
        string path = Path.Combine(Root, "user", "custom_configs", "CUSA24769.json");
        return File.Exists(path) ? SettingsLabel(File.ReadAllText(path)) : "unknown";
    }
    static Process Game()
    {
        var games = Exes.SelectMany(n => Process.GetProcessesByName(n)).ToArray();
        if (games.Length > 1) throw new InvalidOperationException("检测到多个 GT7 进程。");
        return games.FirstOrDefault();
    }
    internal static string Arguments(int pid, string code, string file)
    {
        return "--process_id " + pid + " --session_name RyGT_" + code +
            " --hotkey CTRL+F7 --timed " + CaptureSeconds.ToString(Sample.Inv) + " --terminate_after_timed --terminate_on_proc_exit" +
#if GT7_PASS_PROFILE
            " --qpc_time" +
#endif
            " --no_console_stats --no_track_input --output_file \"" + file + "\"";
    }
    // FIX-GT7-928: 6 can also mean a session name collision or a bad path.
    // Only a confirmed access denial from the pinned console can request UAC.
    internal static bool NeedsConsent(int code, string error, bool hasFile)
    {
        return code == 6 && !hasFile &&
            error.IndexOf("failed to start trace session: access denied", StringComparison.OrdinalIgnoreCase) >= 0;
    }
    internal static ProcessStartInfo Monitor(string args, bool consent)
    {
        return new ProcessStartInfo(Path.Combine(Home, "PresentMon-2.6.1-x64.exe"), args) {
            WorkingDirectory = Home, UseShellExecute = consent, Verb = consent ? "runas" : "",
            RedirectStandardError = !consent
        };
    }
    static int RunMonitor(ProcessStartInfo info, out string error)
    {
        error = "";
        if (Hash(info.FileName) != Pinned.PresentMon)
            throw new InvalidDataException("PresentMon 校验失败。");
        try
        {
            using (var p = Process.Start(info))
            {
                if (p == null) throw new InvalidOperationException("Windows 未返回采样进程，请确认权限。");
                if (!p.WaitForExit(1200))
                    Console.WriteLine("PresentMon 正在运行。预热后只按一次 Ctrl+F7，采样 {0} 秒，继续驾驶至少 {1} 秒。", CaptureSeconds, CaptureSeconds + 2);
                if (info.RedirectStandardError) error = p.StandardError.ReadToEnd();
                p.WaitForExit();
                return p.ExitCode;
            }
        }
        catch (Win32Exception e)
        {
            if (e.NativeErrorCode == 1223)
                throw new InvalidOperationException("本次 Windows 授权已取消。游戏不受影响，需要补采时重新打开工具按 R。");
            throw;
        }
    }
    static void Capture(Process game, string arm)
    {
        if (game == null || game.HasExited)
            throw new InvalidOperationException("未检测到正在运行的 GT7，请用本工具启动。");
        if (!string.Equals(Path.GetFullPath(Path.GetDirectoryName(game.MainModule.FileName)).TrimEnd('\\'),
            Path.GetFullPath(Root).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("GT7 进程来自另一目录，无法对照。");
        string settings = ReadLabel();
        int pid = game.Id;
        string stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss-fff") + "-" + pid;
        var folder = Path.Combine(Home, "results", arm + "-" + stamp);
        Directory.CreateDirectory(folder);
        string args = Arguments(pid, Guid.NewGuid().ToString("N"), Path.Combine(folder, "raw.csv"));
        Console.WriteLine("配置标签 {0}。请确认关闭内外插帧，设置比赛 60 帧。", settings);
#if GT7_CONSTANTS
        if (!SameQuality(settings))
            throw new InvalidOperationException("本次未采样。请核对 GT7 自定义画质，开启 4K TV 棋盘格、1.3 倍模型细节距离及比赛动态模糊，比赛 60 帧，关闭帧生成。请保持与上次相同的其余选项。");
#else
        if (!settings.StartsWith("4k_") && !settings.StartsWith("full_"))
            Console.WriteLine("未读到标准 4K TV 或 Full 预设。请核对启动器，勿混用不同画质的样本。");
#endif
        string error;
        int rc = RunMonitor(Monitor(args, false), out error);
        if (NeedsConsent(rc, error, Directory.GetFiles(folder, "raw*.csv").Any()))
        {
            if (game.HasExited) throw new InvalidOperationException("GT7 已退出，采样已取消。");
            Console.WriteLine("Windows 拒绝普通采样，正在为 PresentMon 单独请求授权。请在系统弹窗中确认。");
            rc = RunMonitor(Monitor(args, true), out error);
        }
        if (rc != 0 && error.Length > 0) Console.Error.WriteLine(error);
        if (rc == 6) throw new InvalidOperationException("Windows 未能创建跟踪会话。可用 R 补采，或选 P 直接试跑。");
        if (rc == 5) throw new InvalidOperationException("Ctrl+F7 已被占用。关闭其他采样窗口后用 R 补采。");
        if (rc != 0) throw new InvalidOperationException("PresentMon 未完成，退出码 " + rc);
        string[] raw = Directory.GetFiles(folder, "raw*.csv");
        if (raw.Length != 1)
            throw new InvalidDataException("未取得单次采样。请在跑到看台前只按一次 Ctrl+F7。");
        var frames = Sample.Read(raw[0], pid);
        var file = Path.Combine(Home, "results", "GT7-summary.csv");
        string label = settings == ReadLabel() ? settings : "changed";
        Save(file, stamp, arm, label, frames);
        Console.WriteLine("已写入 " + file);
#if GT7_PASS_PROFILE
        if (arm == "G2" || arm == "G3" || arm == "R") {
            // Renderer uses the normal asynchronous warning sink. Extract only our records;
            // never package the entire user log or interrupt gameplay to read it.
            Thread.Sleep(1500);
            string log = Path.Combine(Root, "logs", "CUSA24769", "stdout.log");
            try {
                if (!File.Exists(log)) throw new FileNotFoundException("未找到本次游戏 stdout.log。", log);
                var path = Path.Combine(folder, "gpu-pass.log");
                int n = 0, cover = 0, full = 0, work = 0;
                using (var reader = new StreamReader(new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)))
                using (var writer = new StreamWriter(path, false, new UTF8Encoding(false))) {
                    string line;
                    while ((line = reader.ReadLine()) != null) {
                        int start = line.IndexOf("DIAG-GT7-934", StringComparison.Ordinal);
                        if (start < 0) continue;
                        if (line.IndexOf("DIAG-GT7-934 frame=", StringComparison.Ordinal) >= 0) ++n;
                        string record = line.Substring(start);
                        if (record.StartsWith("DIAG-GT7-934-COVER ", StringComparison.Ordinal)) {
                            ++cover;
                            if (CompleteCoverage(record)) ++full;
                        }
                        if (record.StartsWith("DIAG-GT7-934-WORK ", StringComparison.Ordinal) &&
                            record.Contains(" all=true ")) ++work;
                        writer.WriteLine(record);
                    }
                }
                Console.WriteLine("已提取 {0} 条 GPU 列表样本，{1} 个帧覆盖记录，其中 {2} 个列表完整（含预热）。", n, cover, full);
                if (arm == "G3" || work > 0)
                    Console.WriteLine("间接绘制计数共 {0} 帧（含预热），以采样时间内的有效帧为准。", work);
                Console.WriteLine("请发送本次 results 子目录（raw-1.csv 和 gpu-pass.log）及汇总。");
                if (n == 0 || full == 0) Console.WriteLine("未取得完整覆盖，请保留完整 stdout.log，文件为 " + log);
            } catch (IOException e) {
                Console.WriteLine("原始呈现记录已保存，GPU 日志提取失败。请保留 " + log + "。" + e.Message);
            }
        }
#endif
    }

#if GT7_PASS_PROFILE
    // DIAG-GT7-934: distinguish missing, truncated and fully read *started* lists.
    // A list crossing a display boundary is still flagged separately in the raw record.
    internal static bool CompleteCoverage(string line)
    {
        int seen = -1, captured = -1, valid = -1;
        foreach (string token in line.Split(' ')) {
            string[] kv = token.Split('=');
            int value;
            if (kv.Length != 2 || !Int32.TryParse(kv[1], out value)) continue;
            if (kv[0] == "seen") seen = value;
            else if (kv[0] == "captured") captured = value;
            else if (kv[0] == "valid") valid = value;
        }
        return seen > 0 && seen == captured && captured == valid;
    }
#endif

    internal static void Save(string file, string stamp, string arm, string label, List<Sample> frames)
    {
        const string header = "run,requested_profile,launcher_preset,interval," + Stats.Columns;
        if (File.Exists(file) && File.ReadLines(file).FirstOrDefault() != header)
            throw new InvalidDataException("结果文件格式不一致，请先保留并移走旧文件。");
        var lines = new List<string>();
        if (!File.Exists(file)) lines.Add(header);
        Action<string,List<Sample>> add = (scope, rows) => {
            if (rows.Count == 0) return;
            var s = new Stats(rows);
            lines.Add(string.Join(",", stamp, arm, label, scope, s.Values()));
            if (scope == "s15-s31" || scope == "s23-s26" || scope == "s39-s42" || scope == "s59-s72" ||
                scope == "s1-s30" || scope == "s31-s60" || scope == "s61-s90" ||
                scope == "total" || scope == "first10s" || scope == "s15-s20" || scope.StartsWith("worst4s-") || scope == "s27-s30")
                Console.WriteLine("{0}  平均 {1:F2} FPS   1% Low {2:F2}   超过 20 ms 共 {3} 帧   最长连续 {4:F0} ms",
                                  scope, s.Fps, s.Low, s.Slow50, s.Longest);
        };
        add("total", frames);
        add("first10s", frames.Where(f => f.End <= 10000).ToList());
#if GT7_NATIVE_INPUTS
        // PERF-GT7-930: fixed Blue Moon Bay segments plus the lowest rolling four buckets.
        add("s1-s4", Slice(frames, 1, 4));
        add("s27-s30", Slice(frames, 27, 30));
#if GT7_LONG_CAPTURE
        // PERF-GT7-931: use the first segment to compare against old captures.
        add("s1-s30", Slice(frames, 1, 30));
        add("s31-s60", Slice(frames, 31, 60));
        add("s61-s90", Slice(frames, 61, 90));
#if GT7_TESS_FRAGMENT
        // PERF-GT7-932: keep the outlier separate from the two repeatable loads.
        add("s15-s31", Slice(frames, 15, 31));
        add("s23-s26", Slice(frames, 23, 26));
        add("s39-s42", Slice(frames, 39, 42));
        add("s59-s72", Slice(frames, 59, 72));
#endif
#endif
        int first = WorstStart(frames);
        if (first > 0) add("worst4s-s" + first + "-s" + (first + 3), Slice(frames, first, first + 3));
#elif GT7_CONSTANTS
        // PERF-GT7-929: match buckets s15 through s20 from the earlier captures.
        add("s15-s20", frames.Where(f => f.End > 14000 && f.End <= 20000).ToList());
#endif
        foreach (var bucket in frames.GroupBy(f => (int)Math.Ceiling(f.End / 1000)))
            add("s" + bucket.Key, bucket.ToList());
        File.AppendAllLines(file, lines, new UTF8Encoding(false));
    }

    static void Run()
    {
        if (new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator))
            throw new InvalidOperationException("请以普通用户启动，避免游戏继承管理员权限。");
#if GT7_UNIFORM_FLAT
        Console.WriteLine("GT7  |  Release I  |  蓝月湾 90 秒  |  938");
        Console.WriteLine("I  常量缓冲区优化并采样    H  原路径并采样");
        Console.WriteLine("P  仅试跑 I，不采样        R  补采运行中的游戏");
        Console.WriteLine("保留 4K TV、1.3 倍细节距离、比赛动态模糊和 60 帧，关闭内外帧生成。");
        Console.WriteLine("I 使用独立缓存。完成着色器编译并预热两圈后，按一次 Ctrl+F7。");
#elif GT7_CROWD_PROFILE
        Console.WriteLine("GT7  |  G3 主画面间接绘制计数  |  蓝月湾 90 秒  |  941");
        Console.WriteLine("G  采集 GPU 计数和呈现时间    H  仅呈现时间    P  试跑 H    R  补采当前游戏");
        Console.WriteLine("保留 4K TV 棋盘格、1.3 倍细节距离和比赛动态模糊，关闭内外插帧，比赛 60 帧。");
        Console.WriteLine("预热两圈。看台前按一次 Ctrl+F7。G3 仅用于定位瓶颈，采样帧可能变慢。");
#elif GT7_HOT_COLOUR
        Console.WriteLine("GT7  |  Release H  |  蓝月湾 90 秒  |  935");
        Console.WriteLine("H  热点颜色管线整体优化并采样    F  原渲染路径并采样");
        Console.WriteLine("P  仅试跑 H，不采样        R  补采运行中的游戏");
        Console.WriteLine("保留 4K TV、增强细节距离、比赛动态模糊和 60 帧，关闭内外帧生成。");
        Console.WriteLine("H 使用独立缓存。完成着色器编译并预热两圈后，按一次 Ctrl+F7。");
#elif GT7_PASS_PROFILE
        Console.WriteLine("GT7  |  GPU 全帧采样 G2  |  蓝月湾 90 秒  |  934");
        Console.WriteLine("G  全帧 GPU 采样（G2）+ PresentMon    F  同构建，关闭阶段采样");
        Console.WriteLine("P  仅试跑 F              R  补采运行中的游戏");
        Console.WriteLine("保持 4K TV、1.3 倍细节距离、比赛动态模糊、60 帧，关闭所有插帧。");
        Console.WriteLine("采样后自动提取阶段记录，请发送本次 results 子目录及汇总。");
#elif GT7_TESS_FRAGMENT
        Console.WriteLine("GT7  |  Release F  |  蓝月湾 90 秒  |  932");
        Console.WriteLine("F  试验分阶段编译并采样      D  基准并采样");
        Console.WriteLine("P  仅试跑 F，不采样         R  补采已运行的游戏，标记为 R");
        Console.WriteLine("保持 4K TV、1.3 倍模型细节距离、比赛动态模糊、60 帧，关闭所有插帧。");
        Console.WriteLine("F 使用独立缓存。先预热两圈，待画面稳定后，在相同路标按一次 Ctrl+F7。");
#elif GT7_EXTENDED_INPUTS
        Console.WriteLine("GT7  |  Release E  |  蓝月湾 90 秒对照  |  931");
        Console.WriteLine("D  已实测路径并采样       E  扩展硬件插值并采样");
        Console.WriteLine("P  仅试跑 E，不采样       R  补采运行中的游戏，组别标为 R");
        Console.WriteLine("D 和 E 均保留 4K TV、1.3 倍模型细节距离和比赛动态模糊。比赛 60 帧，请关闭所有插帧。");
        Console.WriteLine("E 使用独立缓存，先预热再采样。只有 PresentMon 可能请求 Windows 授权。");
#elif GT7_NATIVE_INPUTS
        Console.WriteLine("GT7  |  Release D  |  蓝月湾 {0} 秒对照", CaptureSeconds);
        Console.WriteLine("D  新插值路径并采样       C  原插值路径并采样");
        Console.WriteLine("P  试跑 D，不采样         R  补采当前游戏，组别标为 R");
        Console.WriteLine("保持 4K TV 棋盘格、1.3 倍模型细节距离与比赛动态模糊，比赛 60 帧，关闭所有插帧。");
        Console.WriteLine("D 使用独立着色器缓存，先预热。采样时只有 PresentMon 可能请求 Windows 授权。");
#elif GT7_CONSTANTS
        Console.WriteLine("GT7  |  Release C  |  戴通纳 30 秒对照  |  929");
        Console.WriteLine("C  开启常量复用并采样     A  关闭常量复用并采样");
        Console.WriteLine("P  仅试跑 C，无采样      R  补采当前游戏，组别标为 R");
        Console.WriteLine("保持自定义 4K TV、模型细节距离与比赛动态模糊，比赛 60 帧，关闭内外插帧。");
        Console.WriteLine("采样时仅 PresentMon 可能请求 Windows 授权。其他键退出。");
#else
        Console.WriteLine("GT7  |  Release 64963289  |  戴通纳 30 秒对照  |  928");
        Console.WriteLine("A  基准并采样        B  双线程绘制预处理并采样");
        Console.WriteLine("R  补采已运行的 GT7，保留当前设置        P  仅试用 B，不采样");
        Console.WriteLine("A、B、R 在权限不足时会请求 Windows 授权，仅限 PresentMon。其他键退出。");
#endif
        var key = Console.ReadKey(true).Key;
        if (key == ConsoleKey.R)
        {
            CheckRelease();
            Console.WriteLine("仅补采当前游戏，结果标为 R。请记下本次启动使用的组别。");
            using (var game = Game()) Capture(game, "R");
            return;
        }
#if GT7_UNIFORM_FLAT
        if (key != ConsoleKey.I && key != ConsoleKey.H && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.H ? "H" : "I";
        var options = UniformFlatProfile(arm == "I");
#elif GT7_CROWD_PROFILE
        if (key != ConsoleKey.G && key != ConsoleKey.H && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.G ? "G3" : "H";
        var options = PassProfile(arm == "G3");
#elif GT7_HOT_COLOUR
        if (key != ConsoleKey.H && key != ConsoleKey.F && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.F ? "F" : "H";
        var options = HotColourProfile(arm == "H");
#elif GT7_PASS_PROFILE
        if (key != ConsoleKey.G && key != ConsoleKey.F && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.G ? "G2" : "F";
        var options = PassProfile(arm == "G2");
#elif GT7_TESS_FRAGMENT
        if (key != ConsoleKey.D && key != ConsoleKey.F && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.D ? "D" : "F";
        var options = TessProfile(arm == "F");
#elif GT7_EXTENDED_INPUTS
        if (key != ConsoleKey.D && key != ConsoleKey.E && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.D ? "D" : "E";
        var options = ExtendedProfile(arm == "E");
#elif GT7_NATIVE_INPUTS
        if (key != ConsoleKey.C && key != ConsoleKey.D && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.C ? "C" : "D";
        var options = InputProfile(arm == "D");
#elif GT7_CONSTANTS
        if (key != ConsoleKey.A && key != ConsoleKey.C && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.A ? "A" : "C";
        var options = ConstantsProfile(arm == "C");
#else
        if (key != ConsoleKey.A && key != ConsoleKey.B && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.A ? "A" : "B";
        var options = Profile(arm == "B");
#endif
        CheckSetup(options);
        if (Game() != null || Process.GetProcessesByName("RyGTLauncher").Length != 0)
            throw new InvalidOperationException("切换组别需先退出游戏和启动器。补采当前游戏请用 R。");
        var info = new ProcessStartInfo(Path.Combine(Root, Launcher), "--game gt7")
            { WorkingDirectory = Root, UseShellExecute = false };
        foreach (var entry in options) info.EnvironmentVariables[entry.Key] = entry.Value;
        Console.WriteLine("已选择 {0}，请在启动器里选择 GT7 并开始游戏。测试完请彻底退出这个启动器。", arm);
        using (var launcher = Process.Start(info))
        {
            if (key == ConsoleKey.P) return;
            var wait = Stopwatch.StartNew();
            while (wait.Elapsed.TotalMinutes < 10)
            {
                Thread.Sleep(800);
                using (var game = Game())
                {
                    if (game == null) continue;
                    CheckSetup(options);
                    Capture(game, arm);
                    return;
                }
            }
        }
        throw new TimeoutException("未在 10 分钟内检测到 GT7。");
    }
    public static int Main()
    {
        Console.OutputEncoding = new UTF8Encoding(false);
        int code = 0;
        try { Run(); }
        catch (Exception e) { Console.Error.WriteLine(e.Message); code = 1; }
        Console.WriteLine("按回车关闭此窗口。");
        Console.ReadLine();
        return code;
    }
}
