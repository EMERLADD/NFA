# Snapdragon 778G · MiniCPM5-15B-A2.5B

已完成跨芯片与跨模型实机验证（Snapdragon 778G / SM7325，Linux 5.4.86，7.19 GiB RAM，MiniCPM5-15B-A2.5B Q3，温度 0，中文与 Python 各一组 96 token 贪心 ABBA）。

## 实测结论

- **无损移植与稳定性通过**：两题四对共 384 个输出 token 与文本 SHA-256 100% 一致；174,184 次 Linux Kernel AIO QD64 请求全部完成，`sync_fallback = 0`，正式轮引擎 `VmSwap = 0 KiB`，`aio-nr` 48 → 112 → 48 完整归位，CPU 峰值 72.1°C 无热暂停。
- **层内就绪计算 R 具备跨平台正收益**：在相同直读路径下单独开关 `R` 做四轮交叉对照，解码由 **3.852 → 4.099 token/s（+6.41%）**，输出逐字一致。
- **O_DIRECT 必须按 Profile 选配**：相比 35B 超内存模型，15B 模型在 ~4.8 GiB 空闲内存下系统页缓存命中极高；36 槽 `O_DIRECT` 绕开页缓存导致平均读盘量放大至原版 `mmap` 的 **3.84 倍**（4.07 → 15.64 GiB），合并解码从 **6.987 降至 3.959 token/s（−43.35%）**。

## 推荐 Profile 策略

- **生产默认**：保留 `mmap` 路径（`P4_MAX_SLOTS=0`）并优先复用可迁移的层内就绪计算 `R`；不建议在系统页缓存已高命中的 15B 级模型上强行开启小槽位 `O_DIRECT`。
- **通用适配指引**：迁移至其他 ARM64 SoC / MoE 模型时，先校验 `sysconf(_SC_PAGESIZE)`、对齐与系统 `io_setup` 支持，再以 ABBA 实测比较 `mmap` 与 `AIO QD64`，按真机读盘量与吞吐选择 Profile 后端。
