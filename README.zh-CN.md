# NFA's For Android

[English](README.md) | **简体中文**

Profile-driven Flash-MoE inference, long-context memory architecture, and on-device LoRA fine-tuning for ARM64 Android.

**12 GB · Dimensity 9300+ · Qwen4-35B-A3B NVQ2 · 每 token 完整选用 8 个专家。**
- **32K 线上无损 FP16（B2 + M5.2d）**：32,416 输入 + 119 输出，头/中/尾代码检索 **12/12**，最低可用 **3,660.46 MiB**，**VmSwap = 0**；接入 `M5.2d`（QSA39 + Sink64 + Recent256）后，32K 配对解码从 **4.830 → 5.334 token/s（+10.43%）**，扫描耗时降 **92.65%**，零接受率损失。
- **64K 全精度 FP16 实机上线（B5）**：单进程完成 `48K → 65,408 → 65,535 + 1` 完整 **65,536** 上下文验证，1K / 32K / 60K 三段远距检索 **12/12**（105/105 ID 一致），`M5.2d` 扫描仅占解码 **1.12%**，六段 `MLOCK_ONFAULT` 全锁页且 **VmSwap = 0**；满载仍保留 **2,855.15 MiB（约 2.79 GiB）** 可用内存，日常 32K 以内按需锁页不额外占用。可选的 **M5.3 历史 INT8 KV** 原型预计可再释放 **595.62 MiB**。
- **M6.1 精准预填加速上线**：去掉在大内存页缓存场景反而偏重的 `io_uring`，保留原版 `Linux AIO` 解码路径，仅对大批量预填（`N ≥ 16`）启用 `I8MM (SMMLA)` + 长 live 追加恢复并行预读（`NFA_LIVE_PAR_MIN=64`）。K70 实机 ABBA **544 token 逐位一致**，**`live +1,024` 长追加预填 +14.85%**，综合预填 **+5.67%**、解码 **+1.24%**。
- **M5.3 历史 INT8 KV（4K FP16 环形缓冲，面向 128K）**：最近 4,096 行保 FP16 环形缓冲、更早历史压 INT8 + FP16 scale。已前移合入现役 M6.2（[m53-on-m62.patch](patches/m53-on-m62.patch)）并在天玑 9300+ 真机实测：64K 实省 **593.01 MiB** 锁页（`4,704 → 4,111 MiB`），8K 跨窗三针检索 **3/3**、MTP 接受率不变（`15/17`）；128K 配 `--nvq-hot 32` 锁页仅 **4,924.5 MiB**（`MemAvailable ≥ 4,883 MiB`，`VmSwap = 0`；离线余弦 **0.99995**，Top-5 **100%**）。
- **网关自动折叠、纠错护栏与读图优化**：`nordchat` 支持 80% 阈值纯 C 确定性自动折叠（70K → 4.8K）、**M7-Guard 三重纠错护栏**（畸形工具 JSON 修复 106/106、连续报错自检引导 35/35、复读机止损 10/10）及 `CHAT` 档温度采样；读图 `nordvis` 实测 **4 核 A720（10.76 s，1.95× 提速，逐字节零损）** 优于 Mali-G720 Vulkan GPU（13.93 s）。
- **M7.5 12 GB 手机端 35B MoE 原地 LoRA 微调**：在天玑 9300+ 手机本地完成真实 Qwen4 第 39 层交叉熵反向传播训练（12 步，**4.36 s/步**，峰值 RSS **1.36 GiB**，电池 **32.6°C**，**VmSwap = 0**），挂载 13.13 MiB F16 适配器后，34 题黑盒评测总分由 `23/34 → 27/34`（**独立盲测留出集 `6/12 (50%) → 9/12 (75%)`**，零退化，零遗忘；详情见 [M7 端侧微调实证](docs/M7-ON-DEVICE-LORA.md)）。

这里的“无损”指保留既定 NVQ2 权重、路由数和 FP16 KV 精度，以单步参考、逐 ID 和逐字节对照验证计算。B1 双路径检查 8,205 行 KV 全部通过，三模式各 440 个输出 ID 一致。真机最远实测 65,536 位置（B5）。有限样本无法证明任意输入、硬件及编译器上的数学等价，也不能据此推断与未量化模型等价。

[完整基准](docs/BENCHMARKS.md) · [32K 内存账](docs/MEMORY-BUDGET-32K.md) · [Compact 网关设计](docs/GATEWAY-COMPACT-DESIGN.md) · [M7 端侧 35B LoRA 微调](docs/M7-ON-DEVICE-LORA.md)

## 从专家读取到长上下文与端侧微调

|改动|做法与证据|
|---|---|
|P0 有序 GDN|四行状态块内按单步顺序重放，仅提交接受前缀。修复批量递推中的舍入分叉，1,632 组合成比较通过。|
|M4.7 Linux Kernel AIO|4 KiB 对齐、O_DIRECT、QD64。校验文件身份、完成事件和长度，完成前等待或处理已就绪任务，短读时回退原矩阵。|
|层内重叠 R|gate/up 就绪后立即派发对应下投影，最终混合仍沿用原始顺序。|
|动态零首猜暂停|10 轮累计额外接受少于 5 个，暂停草稿 12 步。探测首猜未中则再暂停。|
|M5.2a 环形 QSA|仅把原始索引缩到 32 行，保留池化历史和绝对位置。32K 节省 79.92 MiB。|
|M5.2b KV-only|无输出的 MTP 追赶只生成必要 KV。7,817 输入续写的首字后追赶 8.916 → 0.588 s（−93.4%），解码 3.869 → 5.968 token/s（+54.2%）。该次整轮反而多用 17.15 s。|
|M5.2d QSA39 稀疏草稿|普通 MTP 草稿仅看 `Sink64 + Recent256 + 主干末层 QSA39` 选块，零额外建表开销（0.65 ms）。32K ABBA 扫描降 **92.65%**，验证批次 **28 → 28（零增加）**，解码 **+10.43%**；64K 扫描仅占 **1.12%**，Dense 回退为 **0**。|
|64K 边界与内存护栏（B5）|`--ctx 65568`（对外承诺 65,536）、前后向严格越界拒绝、`p4 >32K → 0 槽` 与 `NFA_PS_MAX_POS=16384` 快照上限。12 GB 实机跑通 65,535 + 1 与 12/12 三段检索，VmSwap = 0。|
|Route C · I8MM (`SMMLA`)|`IQ4X4/Q4X4` 与 `NVQ2 (N≥4)` 寄存器内重排走 `SMMLA` + 长 live 追加恢复并行预读（`NFA_LIVE_PAR_MIN`）。全形状 `memcmp == 0`，探索补丁见 [route-c-i8mm.patch](patches/route-c-i8mm.patch)。|
|M6.1 精准预填加速|基于 B6 64K，保留原版 `Linux AIO` 解码路径，仅 `N ≥ 16` 预填启用 `SMMLA` + `NFA_LIVE_PAR_MIN=64`。K70 实机 `live +1024` 提速 **+14.85%**，综合预填 **+5.67%**、解码 **+1.24%**，补丁见 [m61-livepar-prefill-i8mm.patch](patches/m61-livepar-prefill-i8mm.patch)。|
|M5.3 历史 INT8 KV|近期 4,096 行保 FP16，历史压 INT8 + FP16 scale。64K 省 **593 MiB**，128K 省 **1,228 MiB**，余弦相似度 **0.99995**，`NFA_M53_INT8=0` 逐字节回退，补丁见 [m53-int8-kv-128k.patch](patches/m53-int8-kv-128k.patch)。|
|网关自动折叠（Compact）|输入超 80% 上下文自动折叠中间旧轮次，永久保留 system / 首轮目标 / 最近轮次及完整 `tool_calls`/`tool` 配对。70K → 4.8K（−93.1%），补丁见 [gateway-auto-compact.patch](patches/gateway-auto-compact.patch)。|
|网关 M7-Guard 护栏|畸形 `<tool_call>` JSON 宽容修复（106/106）+ 连续工具报错自检引导（35/35）+ 复读机死循环截断（10/10，正常列表零误杀），`NFA_M7GUARD=0` 一键回退，补丁见 [gateway-m7-guard.patch](patches/gateway-m7-guard.patch)。|
|M7.4 / M7.5 端侧 LoRA|纯 C 精确末层交叉熵反传（梯度误差 `6.6×10⁻⁸`），12 GB 手机原地 12 步训练（4.36 s/步，1.36 GiB RSS，VmSwap=0），独立留出盲测 `50% → 75%`，详见 [M7 实证](docs/M7-ON-DEVICE-LORA.md)。|

## 跨芯片与跨模型实测

|SoC|Model|配置|实测位置|检索|解码 token/s|最低可用 MiB|
|---|---|---|---:|---:|---:|---:|
|Dimensity 9300+|Qwen4-35B-A3B NVQ2|[B2 (32K) / B5 (64K)](profiles/dimensity-9300-qwen4-35b/README.md)|32,535 / 65,536|12/12|5.827 (32K) / 3.900 (64K 控频)|3,660.46 / 2,855.15|
|Snapdragon 778G|MiniCPM5-15B-A2.5B Q3|[实机验证](profiles/snapdragon-778g-minicpm5-15b/README.md)|96 tok ABBA|100% SHA 一致|6.987 (`mmap`) / 3.959 (`QD64+R`, 单独 `R +6.41%`)|3,596|

[Snapdragon 778G + MiniCPM5-15B-A2.5B](profiles/snapdragon-778g-minicpm5-15b/README.md) 已完成跨芯片/跨模型实测：174,184 次 Linux Kernel AIO QD64 请求全部完成、0 同步补读、VmSwap=0、384 个输出位置逐 token 一致；其中**层内就绪计算 R 单独带来 +6.41% 提速（3.852 → 4.099 token/s）**，但因 15B 模型较小、系统页缓存命中高，36 槽 `O_DIRECT` 绕开页缓存导致读盘放大 3.84 倍，验证了 NFA 必须按设备/模型 Profile 选择 `mmap` 或 `AIO QD64`。[通用模板](profiles/generic-android/profile.env) 定义容量、槽数、绑核和监管阈值。当前开箱即用的构建补丁对应 nord52 + Qwen4 NVQ2，其他模型可复用相同的调度思路并接入各自后端。

## 构建与测试

ARM64 Android / Termux，安装 Git、Python 3、Clang。先取得[固定版本上游](https://github.com/off-grid-ai/qwen4-phone/tree/1dab7b50e9cab87e40d03f0a99d724f884309c66)并阅读 [NOTICE](NOTICE)。以下命令从 NFA 根目录运行，为每次构建选择新的仓库外输出目录。

```sh
git clone https://github.com/off-grid-ai/qwen4-phone.git ../qwen4-phone
git -C ../qwen4-phone checkout --detach 1dab7b50e9cab87e40d03f0a99d724f884309c66
python3 tools/build.py ../qwen4-phone ../nfa-server --server64 --test
python3 tools/profile.py profiles/dimensity-9300-qwen4-64k/profile.env
python3 tests/launch.py
```

**64K 服务构建** 生成配套的 `nord` 和 `nordchat`。构建链包含 M5.2d、B6、M6.1、M6.2 采样、Auto-Compact 和 M7-Guard。启动器固定为 8 专家。模型和分词器另备。参见 [64K 构建与启动](docs/SERVER64.md) 和 [M8 优化清单](docs/M8.md)。

原有 32K 单引擎构建仍可使用。

```sh
python3 tools/build.py ../qwen4-phone ../nfa-build --test
python3 tools/profile.py profiles/dimensity-9300-qwen4-35b/profile.env
```

已有固定源码时可用上面的 32K 命令离线构建并运行 GDN、环形索引、快照与滑窗单测。构建器仅读取指定源文件，按 M4.4 基线 → M4.7 → M5.2 顺序应用零上下文补丁，每步核验 SHA-256。手工审阅可用 `git apply --stat patches/m47-aio-overlap.patch`。实际应用须用 `--unidiff-zero` 和匹配的源树。产物 `nord52` 按本机 CPU 编译，模型另备。

可选探针在目标文件系统的独立可写目录运行 `(cd ../nfa-build && ./probe_aio)`。它生成约 27 MiB 临时数据，执行 64 波 QD64 读取并检查非对齐与短尾。系统策略可能拒绝调用，请先在独立进程验证。

## 真机取舍

- **Mali-G720 Vulkan 预填**。矩阵误差很小，五组完整输出全部分叉。同频目标下 512 和 2,048 输入的首字耗时分别增加 16.70% 和 25.17%。保留 CPU。
- **M5.2c 固定滑窗**。保留最早 64 和最近 2,048 行使扫描减少 94.18%，主干验证由 28 批增至 58 批，吞吐下降 10.04%。稠密草稿胜出。
- **全精度 FP16 KV 与可选 INT8 KV**。12 GB 设备上 32K 与 64K 全精度 FP16 均已通过无损验证且零交换（最低可用分别为 3,660.46 MiB 与 2,855.15 MiB），因采用 `MLOCK_ONFAULT` 按需锁页，日常短/中对话无额外常驻开销，默认保留全精度 FP16；**M5.3（近期 4K 保 FP16、历史压 INT8 KV，原型预计再省 595.62 MiB）** 作为可选进阶减负方向保留。
- **ARMv9 I8MM (`SMMLA`) 实机取舍**。单核纯算子提速 +45%～72%，但解码小批（`N ≤ 11`）切 `SMMLA` 反而小幅掉速。最终在 **M6.1** 中改为仅对预填（`N ≥ 16`）启用 `SMMLA` + 长追加并行预读，成功实现 `live +1024` 提速 **+14.85%** 且解码无回退。
- **Root 域 `io_uring` vs `Linux AIO`**。独立 O_DIRECT 探针在 QD=8～32 上 `io_uring` 比 `Linux AIO` 快 +9.7%～12.9%（峰值 3,416 MiB/s）；但在充裕空闲内存（~6 GiB）的真实解码下，大多数波次仅缺页 1～3 个专家（95%+ 已在页缓存），`io_uring` 反而拖慢解码 10%～20%。线上保留 `Linux AIO`。
- **视觉编码器（`nordvis`）GPU vs 4 核 CPU**。在 Mali-G720 上跑通完整 Vulkan 视觉编码（112 个矩阵乘全上 GPU，零 NaN/Inf），但含冷启动墙钟 13.69～13.93 s 仍慢于直接放宽至 **4 核 A720（10.76～10.80 s，比原 2 核快 1.95× 且逐字节零损）**。线上采用 4 核 A720。
- **静态热专家常驻（`--nvq-hot 1` vs `16` vs `32`）与采样跳过 MTP**。在精简定制 Android 14（常驻后仍有 ~5.6 GiB 可用内存）上，将 `--nvq-hot` 从 `1` 升至 `32` 多锁页 **+998 MiB**（`VmLck 3,707 → 4,704 MiB`，`VmSwap = 0`，`MemAvailable ≥ 5,008 MiB`），中文贪心解码 **+18.4%**（`5.80 → 6.87 t/s`）、中文温度采样 CHAT 解码 **+28.8%**（`6.73 → 8.67 t/s`，热态可达 `11.38 t/s`），Python 贪心仅微降 `-5.8%`（`15.94 → 15.02 t/s`）；中间档 `16` 三题均慢（`5.30 / 12.92 / 6.57 t/s`）。此外，在 `temperature > 0` 采样模式关闭贪心 MTP 草稿，消除了 16.3% 低命中拖累（冷态 `5.40 → 6.66 t/s`，**+23.3%**）。内存紧张设备建议保持 `--nvq-hot 1`，空闲内存 >5 GiB 时可启用 `--nvq-hot 32`。
- **Android 15 与 seccomp**。[Android 应用过滤策略](https://security.googleblog.com/2023/06/learnings-from-kctf-vrps-42-linux.html)限制 io_uring。目标执行环境实测传统 Linux AIO 可用，QD64 首次轮询仍有在途请求。不同进程域和文件系统要各自验证。

## 运行、回滚与电源

[设备配置说明](profiles/dimensity-9300-qwen4-35b/README.md)列出模型参数和温控要求。Profile 工具输出供外部监管程序使用的 JSON。调用方负责执行阈值与总长度限制。32K 版本停止引擎后以 `--rollback` 生成旧调度、全索引和完整追赶配置，或切回保留的原引擎。固定滑窗只在测试中编译。

可选 `sh tools/bypass-charging-mt6375.sh status` 查询驱动。仅适用于确认具备独立供电能力且暴露 [charge_behaviour](https://docs.kernel.org/admin-guide/abi-testing.html) 的 MT6375 设备。需节点读写权限。使用 `run` 前台监控，外接电源在线且电量高于 20% 才允许暂停充电。掉电、降至 20%、读数失效或常规退出时恢复 auto。强杀后用 `restore` 并检查读回值。驱动暂停充电不保证物理旁路，保持系统电池与热保护。此工具仅做过模拟节点测试。

## 归属与发布审查

感谢 [off-grid-ai/qwen4-phone](https://github.com/off-grid-ai/qwen4-phone) 的 nord 与 nvqb 引擎、[IPADS-SAI/Mobiinfer-Android](https://github.com/IPADS-SAI/Mobiinfer-Android) 的端侧专家调度研究，以及 [MiniMax-AI/MFlashKV](https://github.com/MiniMax-AI/MFlashKV) 的 KV 存储研究。

[MIT + No Capture License (MITNC-1.1)](LICENSE)（源可用协议，`LicenseRef-MITNC-1.1`）仅覆盖 NFA 原创贡献。固定版上游未找到明确的通用引擎许可，补丁中有上游删行和改写片段，发布前须确认相应授权。详见 [NOTICE](NOTICE)。运行 `python3 tools/audit_privacy.py` 扫描发布白名单和 Git 索引。
