# GT7 Pro 4K TV Release I — targeted uniform flatbuffer (PERF-GT7-938)

目标不变：PS4 Pro 4K TV 棋盘格、增强模型细节距离 1.3 倍、比赛动态模糊开启，游戏/驱动/外部帧生成关闭，实际 60 FPS。

## H 实机与着色器证据

H 的平均帧率 57.50（F 为 57.29），1% low 41.62（F 为 40.72）。H 的 90 秒采样中，351 个 >20 ms 帧间隔中有 326 个 GPU busy >16.67 ms。22–34 秒均值 51.18 FPS、GPU busy 17.97 ms；GPU busy P99 20.44 ms。继续优先缩短 GPU 工作时间。

离线验证七组候选的 14 个 SPIR-V 程序（每个一个排列）。五个复杂片元程序各有 90–94 个固定地址的扁平常量 dword 读取；七个顶点程序各有 19–112 个。共计 847 条静态读取，最高观察到的 dword 索引为 219，均处于 4 KiB 内。这不是 GPU 动态执行次数或独占 GPU 耗时；驱动可能已对部分 SSBO 读取进行了优化。

## I 实验

严格 opt-in、GT7 + H + NVIDIA 专有驱动 + native renderer、非 shader objects；按完整 hash 与阶段匹配七个顶点、五个复杂片元候选，原有只读 U32 flatbuf、16–1024 dword、没有动态 ReadConst/DMA、地址全部在范围内才转换。其它程序仍走原 SSBO 路径。

使用 std140 uvec4 数组，索引 word/4、word%4；每个 dword 原始字节、数据更新频率及偏移不变，只有末尾 0–12 字节填充。UniformBuffer 与 UniformBufferDynamic 描述符与着色器声明匹配，分别校验动态描述符上限并满足两类缓冲区对齐。保留原有浮点、采样、纹理、LOD、棋盘格、动态模糊、绘制状态与 H 的管线策略。I 缓存独立；活动与不活动翻译版本额外区分。没有重型 GPU 时间戳采样。无原始游戏 shader 数据进入仓库。

收益可能有限（驱动已有常量优化、描述符/对齐开销可能抵消）；实际画面和 GPU 收益必须实机验证。

## 使用说明

1. 完全退出游戏及启动器，备份当前 libs/libSceVideoOut.prx，替换为本包 PRX，将整个 GT7-I 文件夹放在 RyGTLauncher.exe 旁边。
2. 普通用户启动 GT7-I/GT7-I.exe。**I** 优化 + 90 秒采样；**H** 同构建基准 + 90 秒采样；**P** 仅试跑 I；**R** 补采当前游戏。
3. I 使用 shaders-4ktv-i 新缓存。不要删除 H/F 原缓存。等待编译完成且预热至少两圈。冷启动不纳入对比。
4. 保持同一蓝月湾比赛、视角、车流、天气、画质、相同路标，按一次 Ctrl+F7 后连续驾驶至少 92 秒。先 I，若有明显收益再 H 对照，最好重复。切换前完全退出。
5. 发送 results 子目录（raw-1.csv、GT7-summary.csv）。关注低帧区间、GPU busy P99、1% low、最差四秒和 >20ms 时间。若闪烁、纹理或车体异常，保存 stdout.log 并回退。
