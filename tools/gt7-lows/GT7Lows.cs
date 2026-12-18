// SPDX-License-Identifier: GPL-2.0-or-later
// DIAG-GT7-926. No renderer modifications. Launch with per-process options only.
using System;
using System.Collections.Generic;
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
    const string Release = "7c06119b3ef3ef79f2f7ab13fdb73b958bd15e87aacb756fac0be94d90eca46b";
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
            string[] row = s.Split(new char[] {'='}, 3);
            if (row.Length != 3 || row[0].Trim() != "env" || !row[1].StartsWith("1|")) continue;
            string name = row[1].Substring(2).ToUpperInvariant();
            string expected;
            if ((options.TryGetValue(name, out expected) && expected != row[2]) ||
                (name == "SHADGT_TESS_LDS_EMULATION" && row[2] != "0" && row[2] != "") ||
                name == "SHADGT_NATIVE" && row[2] == "0" ||
                name == "SHADGT_FPS_LOCK" || name.StartsWith("SHADGT_NEO") || name.StartsWith("RYGT_NEO"))
                throw new InvalidOperationException("启动器高级选项可能覆盖本次测试，请先停用 " + name);
        }
    }
    static void CheckSetup(Dictionary<string,string> options)
    {
        if (!File.Exists(Path.Combine(Root, Launcher)))
            throw new FileNotFoundException("请将工具目录放在 RyGTLauncher.exe 旁边。");
        if (Hash(Path.Combine(Root, "libs", "libSceVideoOut.prx")) != Release)
            throw new InvalidOperationException("渲染器与 Release 64963289 不匹配。请确认已换回性能版。");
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
        var mode = get("ps4_pro_mode") as string;
        if (mode != "4k" && mode != "full") mode = "other";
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
            " --hotkey CTRL+F7 --timed 30 --terminate_after_timed --terminate_on_proc_exit" +
            " --no_console_stats --no_track_input --output_file \"" + file + "\"";
    }
    static void Capture(int pid, string arm, string settings)
    {
        var tool = Path.Combine(Home, "PresentMon-2.6.1-x64.exe");
        if (Hash(tool) != Pinned.PresentMon)
            throw new InvalidDataException("PresentMon 校验失败。");
        string stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss") + "-" + pid;
        var folder = Path.Combine(Home, "results", arm + "-" + stamp);
        Directory.CreateDirectory(folder);
        var start = new ProcessStartInfo(tool, Arguments(pid, Guid.NewGuid().ToString("N"),
            Path.Combine(folder, "raw.csv"))) { WorkingDirectory = Home, UseShellExecute = false };
        Console.WriteLine("配置标签 {0}。请确认关闭内外插帧，设置比赛 60 帧。", settings);
        Console.WriteLine("预热一圈后，在看台前按一次 Ctrl+F7，继续驾驶 30 秒，中途不要切换窗口。");
        int rc;
        using (var p = Process.Start(start)) { p.WaitForExit(); rc = p.ExitCode; }
        if (rc == 6 && !Directory.GetFiles(folder, "raw*.csv").Any())
        {
            Console.WriteLine("采样会话未启动。如上方提示访问被拒绝，按 Y 仅允许 PresentMon 请求 Windows 授权，其他键退出。");
            if (Console.ReadKey(true).Key == ConsoleKey.Y)
            {
                start.Arguments += " --restart_as_admin";
                using (var p = Process.Start(start)) { p.WaitForExit(); rc = p.ExitCode; }
            }
        }
        if (rc != 0) throw new InvalidOperationException("PresentMon 未完成，退出码 " + rc);
        string[] raw = Directory.GetFiles(folder, "raw*.csv");
        if (raw.Length != 1)
            throw new InvalidDataException("未取得单次采样。请在跑到看台前只按一次 Ctrl+F7。");
        var frames = Sample.Read(raw[0], pid);
        var file = Path.Combine(Home, "results", "GT7-summary.csv");
        string label = settings == ReadLabel() ? settings : "changed";
        Save(file, stamp, arm, label, frames);
        Console.WriteLine("已写入 " + file);
    }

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
            if (scope == "total" || scope == "first10s")
                Console.WriteLine("{0}  平均 {1:F2} FPS   1% Low {2:F2}   超过 20 ms 共 {3} 帧   最长连续 {4:F0} ms",
                                  scope, s.Fps, s.Low, s.Slow50, s.Longest);
        };
        add("total", frames);
        add("first10s", frames.Where(f => f.End <= 10000).ToList());
        foreach (var bucket in frames.GroupBy(f => (int)Math.Ceiling(f.End / 1000)))
            add("s" + bucket.Key, bucket.ToList());
        File.AppendAllLines(file, lines, new UTF8Encoding(false));
    }

    static void Run()
    {
        if (new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator))
            throw new InvalidOperationException("请以普通用户启动，避免游戏继承管理员权限。");
        Console.WriteLine("GT7  |  Release 64963289  |  戴通纳 30 秒对照");
        Console.WriteLine("A  基准并采样        B  双线程绘制预处理并采样");
        Console.WriteLine("P  仅试用 B，不采样。其他键退出。普通启动器始终使用原设置。");
        var key = Console.ReadKey(true).Key;
        if (key != ConsoleKey.A && key != ConsoleKey.B && key != ConsoleKey.P) return;
        string arm = key == ConsoleKey.A ? "A" : "B";
        var options = Profile(arm == "B");
        CheckSetup(options);
        if (Game() != null || Process.GetProcessesByName("RyGTLauncher").Length != 0)
            throw new InvalidOperationException("请先关闭游戏和所有 RyGTLauncher 窗口。");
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
                    if (!string.Equals(Path.GetFullPath(Path.GetDirectoryName(game.MainModule.FileName)).TrimEnd('\\'),
                        Path.GetFullPath(Root).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
                        throw new InvalidOperationException("GT7 进程来自另一目录，无法对照。");
                    CheckSetup(options);
                    Capture(game.Id, arm, ReadLabel());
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
