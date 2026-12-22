# NFA's For Android · No-Flash-Amnesia

Profile-driven Flash-MoE inference and long-context experiments for ARM64 Android.

**12 GB · Dimensity 9300+ · Qwen4-35B-A3B NVQ2 · 每 token 完整选用 8 个专家。** 32K FP16 KV 候选在同一进程完成四阶续写。末轮 32,416 输入 + 119 输出，头、中、尾代码检索 **12/12**，解码 **5.827 token/s**，最低可用 **3,660.46 MiB（约 3.57 GiB）**，进程 **VmSwap = 0**。

这里的“无损”指保留既定 NVQ2 权重、路由数和 FP16 KV 精度，以单步参考、逐 ID 和逐字节对照验证计算。B1 双路径检查 8,205 行 KV 全部通过，三模式各 440 个输出 ID 一致。真机最远 32,535 个位置，32,768 端点由合成单测覆盖。有限样本无法证明任意输入、硬件及编译器上的数学等价，也不能据此推断与未量化模型等价。

[完整基准](docs/BENCHMARKS.md) · [32K 内存账](docs/MEMORY-BUDGET-32K.md) · [Compact 网关设计](docs/GATEWAY-COMPACT-DESIGN.md)

## 从专家读取到长上下文

|改动|做法与证据|
|---|---|
|P0 有序 GDN|四行状态块内按单步顺序重放，仅提交接受前缀。修复批量递推中的舍入分叉，1,632 组合成比较通过。|
|M4.7 Linux Kernel AIO|4 KiB 对齐、O_DIRECT、QD64。校验文件身份、完成事件和长度，完成前等待或处理已就绪任务，短读时回退原矩阵。|
|层内重叠 R|gate/up 就绪后立即派发对应下投影，最终混合仍沿用原始顺序。|
|动态零首猜暂停|10 轮累计额外接受少于 5 个，暂停草稿 12 步。探测首猜未中则再暂停。|
|M5.2a 环形 QSA|仅把原始索引缩到 32 行，保留池化历史和绝对位置。32K 节省 79.92 MiB。|
|M5.2b KV-only|无输出的 MTP 追赶只生成必要 KV。7,817 输入续写的首字后追赶 8.916 → 0.588 s（−93.4%），解码 3.869 → 5.968 token/s（+54.2%）。该次整轮反而多用 17.15 s。|

## Cross-SoC & Cross-Model Validation

|SoC|Model|配置|实测位置|检索|解码 token/s|最低可用 MiB|
|---|---|---|---:|---:|---:|---:|
|Dimensity 9300+|Qwen4-35B-A3B NVQ2|[B2](profiles/dimensity-9300-qwen4-35b/README.md)|32,535|12/12|5.827|3,660.46|
|Snapdragon 778G|MiniCPM5-15B-A2.5B Q3|[实机验证](profiles/snapdragon-778g-minicpm5-15b/README.md)|96 tok ABBA|100% SHA 一致|6.987 (`mmap`) / 3.959 (`QD64+R`, 单独 `R +6.41%`)|3,596|

[Snapdragon 778G + MiniCPM5-15B-A2.5B](profiles/snapdragon-778g-minicpm5-15b/README.md) 已完成跨芯片/跨模型实测：174,184 次 Linux Kernel AIO QD64 请求全部完成、0 同步补读、VmSwap=0、384 个输出位置逐 token 一致；其中**层内就绪计算 R 单独带来 +6.41% 提速（3.852 → 4.099 token/s）**，但因 15B 模型较小、系统页缓存命中高，36 槽 `O_DIRECT` 绕开页缓存导致读盘放大 3.84 倍，验证了 NFA 必须按设备/模型 Profile 选择 `mmap` 或 `AIO QD64`。[通用模板](profiles/generic-android/profile.env) 定义容量、槽数、绑核和监管阈值。当前开箱即用的构建补丁对应 nord52 + Qwen4 NVQ2，其他模型可复用相同的调度思路并接入各自后端。

## 构建与测试

ARM64 Android / Termux，安装 Git、Python 3、Clang。先取得[固定版本上游](https://github.com/off-grid-ai/qwen4-phone/tree/1dab7b50e9cab87e40d03f0a99d724f884309c66)并阅读 [NOTICE](NOTICE)。以下命令从 NFA 根目录运行，使用两个新的仓库外目录。

```sh
git clone https://github.com/off-grid-ai/qwen4-phone.git ../qwen4-phone
git -C ../qwen4-phone checkout --detach 1dab7b50e9cab87e40d03f0a99d724f884309c66
python3 tools/build.py ../qwen4-phone ../nfa-build --test
python3 tools/profile.py profiles/dimensity-9300-qwen4-35b/profile.env
```

已有固定源码时只需第三行即可离线构建并运行 GDN、环形索引、快照与滑窗单测。构建器仅读取指定源文件，按 M4.4 基线 → M4.7 → M5.2 顺序应用零上下文补丁，每步核验 SHA-256。手工审阅可用 `git apply --stat patches/m47-aio-overlap.patch`。实际应用须用 `--unidiff-zero` 和匹配的源树。产物 `nord52` 按本机 CPU 编译，模型另备。

可选探针在目标文件系统的独立可写目录运行 `(cd ../nfa-build && ./probe_aio)`。它生成约 27 MiB 临时数据，执行 64 波 QD64 读取并检查非对齐与短尾。系统策略可能拒绝调用，请先在独立进程验证。

## 真机取舍

- **Mali-G720 Vulkan 预填**。矩阵误差很小，五组完整输出全部分叉。同频目标下 512 和 2,048 输入的首字耗时分别增加 16.70% 和 25.17%。保留 CPU。
- **M5.2c 固定滑窗**。保留最早 64 和最近 2,048 行使扫描减少 94.18%，主干验证由 28 批增至 58 批，吞吐下降 10.04%。稠密草稿胜出。
- **INT8 KV**。本次 FP16 容量已过关，最低可用量比硬停线高 960.46 MiB。继续保留 FP16，避免新增量化误差。
- **Android 15 与 seccomp**。[Android 应用过滤策略](https://security.googleblog.com/2023/06/learnings-from-kctf-vrps-42-linux.html)限制 io_uring。目标执行环境实测传统 Linux AIO 可用，QD64 首次轮询仍有在途请求。不同进程域和文件系统要各自验证。

## 运行、回滚与电源

[设备配置说明](profiles/dimensity-9300-qwen4-35b/README.md)列出模型参数和温控要求。Profile 工具输出供外部监管程序使用的 JSON。调用方负责执行阈值与总长度限制。停止引擎后以 `--rollback` 生成旧调度、全索引和完整追赶配置，或切回保留的原引擎。固定滑窗只在测试中编译。

可选 `sh tools/bypass-charging-mt6375.sh status` 查询驱动。仅适用于确认具备独立供电能力且暴露 [charge_behaviour](https://docs.kernel.org/admin-guide/abi-testing.html) 的 MT6375 设备。需节点读写权限。使用 `run` 前台监控，外接电源在线且电量高于 20% 才允许暂停充电。掉电、降至 20%、读数失效或常规退出时恢复 auto。强杀后用 `restore` 并检查读回值。驱动暂停充电不保证物理旁路，保持系统电池与热保护。此工具仅做过模拟节点测试。

## 归属与发布审查

感谢 [off-grid-ai/qwen4-phone](https://github.com/off-grid-ai/qwen4-phone) 的 nord 与 nvqb 引擎、[IPADS-SAI/Mobiinfer-Android](https://github.com/IPADS-SAI/Mobiinfer-Android) 的端侧专家调度研究，以及 [MiniMax-AI/MFlashKV](https://github.com/MiniMax-AI/MFlashKV) 的 KV 存储研究。

[MIT](LICENSE) 仅覆盖 NFA 原创贡献。固定版上游未找到明确的通用引擎许可，补丁中有上游删行和改写片段，发布前须确认相应授权。详见 [NOTICE](NOTICE)。运行 `python3 tools/audit_privacy.py` 扫描发布白名单和 Git 索引。
