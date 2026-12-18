# GT7 戴通纳低帧对照工具

DIAG-GT7-926 · Windows x64 · 仅适配 64963289 性能版。解压后把整个 GT7-Lows 文件夹放在 RyGTLauncher.exe 旁边，保留文件夹里的文件。不替换 libs、配置或存档。游戏与工具都用普通用户打开。

## 测试

1. 退出所有 RyGT 启动器和游戏。普通双击 GT7-Lows.exe，按 A。第一次测量选 GT7、PS4 Pro, 4K TV、比赛 60 帧，帧生成与外部插帧关闭。若继续验证 Full，两组都用 Full。两档均保留游戏的棋盘格重建，比赛中 Full 还会启用动态模糊和 1.3 倍细节距离。请勿在两个组之间切换档位。
2. 在启动器里开始游戏。工具只跟踪这次 GT7 的进程号。若 Windows 报 access denied，返回工具窗口按 Y，可由 PresentMon 单独请求授权。也可放弃采样，游戏仍能运行。先完成授权再开始跑圈。
3. 戴通纳同一场次、天气、车辆数和视角，预热一圈。第二圈在到看台前同一个路标只按一次 Ctrl+F7，继续驾驶至少 32 秒。不要切换窗口或暂停。若热键冲突，先关掉占用该组合键的叠加层。采样结束后会自动统计。
4. 退出游戏和启动器，再次打开 GT7-Lows.exe，按 B，重复上面的操作。两组测完后，可只提供工具目录下的 results\GT7-summary.csv。无需提交游戏文件、配置或整份系统跟踪。若差别很小，反过来再测 B、A，尽量排除温度和缓存的影响。
5. P 只运行 B，不启动 PresentMon。B 若有黑块、闪烁、崩溃或更卡，退出游戏及本次启动器，直接用原 RyGTLauncher.exe 恢复原来的启动方式。普通启动不会打开外部采集。工具不修改已保存的选项，手动在启动器中改动的画质仍会保存。

## 对照内容

A 关闭绘制预处理。B 请求在比赛中启用两个预处理线程，尝试分担绘制密集路段的工作。其余启动变量一致。两组都保留命令内存生命周期检查、关闭强制预处理和菜单预处理。若机器需要非零的 LDS 模式，请保留原值并放弃这项对照。请勿在高级设置中强制开启预处理。

只使用这份 [Release 渲染器](https://github.com/breathnature-coder/RyGT/actions/runs/50206243964/artifacts/17187694135)，SHA-256 为 7c06119b3ef3ef79f2f7ab13fdb73b958bd15e87aacb756fac0be94d90eca46b。另一版本、启动器的冲突覆盖或多个游戏进程会阻止有效对照。B 是实验选项，能否生效还取决于游戏版本和现有渲染器内部的判断。工具不读取游戏内存，无法确认预处理命中率。

## 怎样看结果

- total 为整段，first10s 为热键后前 10 秒，s1、s2 等为每秒的小计。帧按结束时刻归组。first10s 是否全在看台取决于路标和车速。先看两组的 first10s 和 total。
- 帧间隔取自 [PresentMon 2.6.1](https://github.com/GameTechDev/PresentMon/releases/tag/v2.6.1) 的 MsBetweenPresents。它反映 GT7 进程提交画面的节奏。重复呈现、丢弃或插帧会使其与游戏逻辑帧率、屏幕显示帧率不同。外部采样也有开销。
- low_1pct_fps 为最慢 1% 帧间隔取均值后再换算的 FPS，样本数向上取整。p95_ms、p99_ms 是帧间隔分位数。60 帧预算为 16.67 ms，over_17ms 是观察抖动的辅助计数。
- n_50_to_under55 是瞬时帧率在 [50,55) 的帧数。n_below50、below50_ms、longest_below50_ms 分别为超过 20 ms 的帧数、累计时长、最长连续时长。worst_halfsec_fps 是连续完整帧跨度至少 0.5 秒的最短滑动窗口中的最低平均帧率。每秒小计处的连续区间会分段，计算总体以 total 为准。
- GPU 指标只在有有效测量时统计，gpu_samples 是有效帧数，gpu_busy_slow_ms 为超过 20 ms 的帧对应的 GPU 活跃时间均值。NA 表示无此测量。display_time_missing 是缺失显示延迟的数量。单项不足以判定瓶颈。
- requested_profile 为请求的启动方式。launcher_preset 仅反映配置文件，不能验证外部插帧。unknown 或 changed 需人工核对。文件保存在本机，原始数据在每次运行的独立目录。工具不上传数据。

工具开源文件在 src 中，随附 PresentMon 官方独立控制台和许可。无需安装服务。Ctrl+F7 由 PresentMon 注册，已关闭输入延迟跟踪。
