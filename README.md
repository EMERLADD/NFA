# NFA's For Android

**English** | [简体中文](README.zh-CN.md)

Profile-driven Flash-MoE inference, long-context memory architecture, and on-device LoRA fine-tuning for ARM64 Android.

**12 GB RAM · Dimensity 9300+ · Qwen4-35B-A3B NVQ2 · Full 8 active experts per token.**
- **32K Lossless FP16 KV (B2 + M5.2d)**: `32,416` input + `119` output tokens in a single process, head/mid/tail code retrieval **12/12**, minimum `MemAvailable` **3,660.46 MiB**, **`VmSwap = 0`**. Adding `M5.2d` (`QSA39 + Sink64 + Recent256`) lifts paired 32K decode from **4.830 → 5.334 token/s (+10.43%)** while cutting draft scan time by **92.65%** with zero draft acceptance loss.
- **64K Full-Precision FP16 KV On-Device (B5)**: Single-process `48K → 65,408 → 65,535 + 1` full **65,536**-token validation, 1K / 32K / 60K needle retrieval **12/12** (`105/105` exact IDs), `M5.2d` scan only **1.12%** of decode time, 6-segment `MLOCK_ONFAULT` locked, **`VmSwap = 0`**, retaining **2,855.15 MiB (~2.79 GiB)** `MemAvailable` at full 64K (on-demand locking adds zero overhead under 32K).
- **M6.1 Precision Prefill Acceleration**: Drops `io_uring` (which regressed sparse 1–3 expert decode misses under large OS page cache), keeps fast `Linux AIO` for decode, and enables ARMv9 `I8MM (SMMLA)` strictly for prefill (`N ≥ 16`) plus parallel prefetch on long live appends (`NFA_LIVE_PAR_MIN=64`). On-device ABBA verified **544/544 bit-exact tokens**, **`live +1,024` append prefill +14.85%**, overall prefill **+5.67%**, decode **+1.24%**.
- **M5.3 Historical INT8 KV (Toward 128K)**: Keeps the most recent 4,096 rows in an FP16 ring buffer and compresses older history to INT8 + FP16 scale. Forward-ported onto M6.2 ([m53-on-m62.patch](patches/m53-on-m62.patch)) and validated on Dimensity 9300+: saves **593.01 MiB** locked RAM at 64K (`4,704 → 4,111 MiB`), passes 8K cross-window needle retrieval **3/3** with identical MTP acceptance (`15/17`), and brings 128K `--nvq-hot 32` locked RAM to **4,924.5 MiB** (`MemAvailable ≥ 4,883 MiB`, `VmSwap = 0`; offline cosine **0.99995**, Top-5 **100%**).
- **Gateway Auto-Compact, M7-Guard & Vision Tuning**: `nordchat` adds deterministic C auto-compaction at 80% context (`70K → 4.8K`, 100% tool-call pair preservation), **M7-Guard** (malformed `<tool_call>` JSON recovery `106/106`, consecutive tool-error self-check nudge `35/35`, repetition loop cutoff `10/10`), and `CHAT`-mode temperature sampling. For vision (`nordvis`), **4-core A720 (10.76 s, 1.95× faster, byte-exact)** outperformed Mali-G720 Vulkan GPU (13.93 s including cold start).
- **M7.5 On-Device 35B MoE LoRA Fine-Tuning on 12 GB Android**: Real Qwen4 layer-39 cross-entropy backprop directly on Dimensity 9300+ (12 steps, **4.36 s/step**, peak RSS **1.36 GiB**, battery **32.6°C**, **`VmSwap = 0`**). Mounting the exported 13.13 MiB F16 adapter via M3 lifted 34-task black-box score from `23/34 → 27/34` (**blind holdout `6/12 (50%) → 9/12 (75%)`**, zero regressions, zero forgetting; see [M7 On-Device LoRA](docs/M7-ON-DEVICE-LORA.md)).

> *"Lossless"* here means preserving the given NVQ2 weights, active expert count (8), and FP16 KV precision, verified against single-step references by token ID and byte-exact KV checks (`8,205` KV rows in B1, `0` diffs; real-device validation up to `65,536` positions in B5). Finite samples do not prove mathematical equivalence across arbitrary inputs/compilers, nor equivalence to unquantized FP16 weights.

[Benchmarks](docs/BENCHMARKS.md) · [32K Memory Budget](docs/MEMORY-BUDGET-32K.md) · [Gateway Compact Design](docs/GATEWAY-COMPACT-DESIGN.md) · [M7 On-Device 35B LoRA](docs/M7-ON-DEVICE-LORA.md)

## Architecture & Key Changes

| Component | Method & Verified Evidence |
|---|---|
| P0 Ordered GDN | Replays 4-row state chunks in strict single-step order and commits only the accepted prefix. Fixes batched recurrence rounding divergence (`1,632` synthetic comparisons passed). |
| M4.7 Linux Kernel AIO | 4 KiB-aligned `O_DIRECT` QD64 reads with file identity, completion, and length checks; processes ready experts while waiting and falls back to `mmap` on short reads. |
| Intra-layer Overlap `R` | Dispatches down-projection as soon as `gate/up` finishes per expert, preserving original reduction order. |
| Dynamic Zero-First-Hit Pause | Pauses MTP drafting for 12 steps if 10 rounds yield `< 5` extra accepted tokens; re-pauses if probe misses. |
| M5.2a Ring QSA | Shrinks raw QSA index to a 32-row ring while preserving pooled history and absolute positions (`-79.92 MiB` @ 32K). |
| M5.2b KV-Only Catch-Up | Generates only required KV during non-emitting MTP catch-up. Cuts post-TTFT catch-up on 7,817-token append `8.916 → 0.588 s (-93.4%)` and lifts decode `3.869 → 5.968 token/s (+54.2%)`. |
| M5.2d QSA39 Sparse Draft | Feeds `Sink64 + Recent256 + layer-39 QSA` block table into MTP draft (`0.65 ms` build). 32K ABBA scan **−92.65%**, verify passes **28 → 28 (0% increase)**, decode **+10.43%**; 64K scan only **1.12%**, Dense fallback **0**. |
| 64K Bounds & Guardrails (B5) | `--ctx 65568` (65,536 external budget), strict forward/MTP bounds rejection, `p4 >32K → 0` slots, `NFA_PS_MAX_POS=16384`. Verified `65,535 + 1` and `12/12` retrieval on 12 GB Android with `VmSwap = 0`. |
| Route C · I8MM (`SMMLA`) | In-register `SMMLA` for `IQ4X4/Q4X4` and `NVQ2 (N ≥ 4)` + parallel prefetch on long live appends (`NFA_LIVE_PAR_MIN`), `memcmp == 0`. Patch: [route-c-i8mm.patch](patches/route-c-i8mm.patch). |
| M6.1 Precision Prefill | Built on B6 64K: keeps original `Linux AIO` decode path, enables `SMMLA` only for `N ≥ 16` prefill + `NFA_LIVE_PAR_MIN=64`. On-device `live +1,024` **+14.85%**, overall prefill **+5.67%**, decode **+1.24%**. Patch: [m61-livepar-prefill-i8mm.patch](patches/m61-livepar-prefill-i8mm.patch). |
| M5.3 Historical INT8 KV | Recent 4,096 rows in FP16, older history in INT8 + FP16 scale. Saves **593 MiB @ 64K** and **1,228 MiB @ 128K** (cosine **0.99995**); `NFA_M53_INT8=0` byte-exact fallback. Patch: [m53-int8-kv-128k.patch](patches/m53-int8-kv-128k.patch). |
| Gateway Auto-Compact | Automatically folds old middle turns above 80% context while preserving system prompt, initial goal, recent turns, and intact `tool_calls`/`tool` pairs (`70K → 4.8K`, `−93.1%`). Patch: [gateway-auto-compact.patch](patches/gateway-auto-compact.patch). |
| Gateway M7-Guard | Malformed `<tool_call>` JSON recovery (`106/106`) + consecutive tool-error self-check nudge (`35/35`) + repetition loop cutoff (`10/10`, zero false positives on code/tables); `NFA_M7GUARD=0` instant rollback. Patch: [gateway-m7-guard.patch](patches/gateway-m7-guard.patch). |
| M7.4 / M7.5 On-Device LoRA | Pure-C exact layer-39 cross-entropy backprop (`6.6×10⁻⁸` grad error); 12 steps on 12 GB Android (`4.36 s/step`, `1.36 GiB` RSS, `VmSwap = 0`) lifted blind holdout `50% → 75%`. See [M7-ON-DEVICE-LORA.md](docs/M7-ON-DEVICE-LORA.md). |

## Cross-SoC & Cross-Model Validation

| SoC | Model | Profile | Tested Pos | Retrieval | Decode token/s | Min MemAvailable |
|---|---|---|---:|---:|---:|---:|
| Dimensity 9300+ | Qwen4-35B-A3B NVQ2 | [B2 (32K) / B5 (64K)](profiles/dimensity-9300-qwen4-35b/README.md) | 32,535 / 65,536 | 12/12 | 5.827 (32K) / 3.900 (64K capped) | 3,660.46 / 2,855.15 MiB |
| Snapdragon 778G | MiniCPM5-15B-A2.5B Q3 | [Device Report](profiles/snapdragon-778g-minicpm5-15b/README.md) | 96 tok ABBA | 100% SHA match | 6.987 (`mmap`) / 3.959 (`QD64+R`, `R` alone `+6.41%`) | 3,596 MiB |

On [Snapdragon 778G + MiniCPM5-15B-A2.5B](profiles/snapdragon-778g-minicpm5-15b/README.md), all 174,184 Linux Kernel AIO QD64 requests completed with 0 sync fallbacks, `VmSwap = 0`, and 384/384 exact token matches. Intra-layer overlap `R` alone delivered **+6.41%** (`3.852 → 4.099 token/s`), while 36-slot `O_DIRECT` bypassed OS page cache and amplified reads 3.84× on the smaller 15B model—confirming why NFA selects `mmap` vs `AIO QD64` via device/model profiles ([generic-android/profile.env](profiles/generic-android/profile.env)).

## Build & Test

Requires ARM64 Android / Termux with `git`, `python3`, and `clang`. Fetch the [pinned upstream revision](https://github.com/off-grid-ai/qwen4-phone/tree/1dab7b50e9cab87e40d03f0a99d724f884309c66) and read [NOTICE](NOTICE) first:

```sh
git clone https://github.com/off-grid-ai/qwen4-phone.git ../qwen4-phone
git -C ../qwen4-phone checkout --detach 1dab7b50e9cab87e40d03f0a99d724f884309c66
python3 tools/build.py ../qwen4-phone ../nfa-server --server64 --test
python3 tools/profile.py profiles/dimensity-9300-qwen4-64k/profile.env
python3 tests/launch.py
```

**64K server build** produces a matched `nord` and `nordchat` pair with M5.2d, B6, M6.1, M6.2 sampling, Auto-Compact and M7-Guard. The launcher selects eight experts. Supply the weights and tokenizer separately. See [64K setup](docs/SERVER64.md) and the [M8 roadmap](docs/M8.md).

The original 32K engine-only build remains available.

```sh
python3 tools/build.py ../qwen4-phone ../nfa-build --test
python3 tools/profile.py profiles/dimensity-9300-qwen4-35b/profile.env
```

`tools/build.py` applies zero-context patches (`M4.4 → M4.7 → M5.2`) with SHA-256 verification at each step and runs GDN, ring-index, snapshot, and sliding-window unit tests offline. Manual inspection: `git apply --stat patches/m47-aio-overlap.patch` (apply with `--unidiff-zero`).

Optional I/O probe: `(cd ../nfa-build && ./probe_aio)` writes ~27 MiB of temp data and runs 64 waves of QD64 reads to verify alignment and short-tail handling.

## Empirical Trade-offs (What We Rejected & Why)

- **Mali-G720 Vulkan Prefill**: Tiny matmul error (`1.19×10⁻⁶`) caused all 5 full-model outputs to diverge; iso-frequency TTFT regressed `+16.70%` (512) and `+25.17%` (2048). Kept CPU.
- **M5.2c Static Sliding Window (`64 + 2048`)**: Cut draft scan by `94.18%` but blinded MTP to distant needles, doubling verify passes (`28 → 58`) and slowing decode by `−10.04%`. Replaced by `M5.2d` (`QSA39`).
- **Full FP16 KV vs Optional INT8 KV**: Both 32K and 64K full FP16 pass with `VmSwap = 0` (`3,660.46` / `2,855.15 MiB` min available); `MLOCK_ONFAULT` keeps daily `<32K` overhead at zero. `M5.3` (recent 4K FP16 + historical INT8, saving `593–1,228 MiB`) is provided as an optional patch for tighter RAM or 128K.
- **ARMv9 I8MM (`SMMLA`) Scope**: Single-core kernels jumped `+45%–72%`, but small decode batches (`N ≤ 11`) slightly regressed. **M6.1** restricts `SMMLA` to `N ≥ 16` prefill + long-live parallel prefetch, gaining **+14.85%** on `live +1,024` with zero decode regression.
- **Root `io_uring` vs `Linux AIO`**: Standalone `O_DIRECT` micro-benchmarks favored `io_uring` by `+9.7%–12.9%` at QD 8–32 (`3,416 MiB/s`), but under ~6 GiB free RAM where 95%+ of experts sit in page cache, real decode mostly submits 1–3 missing experts/wave—causing `io_uring` to slow decode by `10%–20%`. Kept `Linux AIO`.
- **Vision Encoder (`nordvis`) GPU vs 4-Core CPU**: Full Mali-G720 Vulkan vision (`112` matmuls on GPU, zero NaN/Inf) took `13.69–13.93 s` cold-start wall-clock, slower than simply widening CPU `nordvis` to **4× A720 (`10.76–10.80 s`, 1.95× over 2-core, byte-exact)**. Kept 4-core A720.
- **Static Hot-Expert Pinning (`--nvq-hot 1` vs `16` vs `32`) & Sampling MTP Skip**: On a lean custom Android 14 ROM (~5.6 GiB free RAM), bumping `--nvq-hot` from `1` to `32` locked `+998 MiB` (`VmLck 3,707 → 4,704 MiB`, `VmSwap = 0`, `MemAvailable ≥ 5,008 MiB`), lifting Chinese greedy decode `+18.4%` (`5.80 → 6.87 t/s`) and sampled `CHAT` decode `+28.8%` (`6.73 → 8.67 t/s`, up to `11.38 t/s` warm) while Python greedy stayed fast (`15.94 → 15.02 t/s`, `-5.8%`). `--nvq-hot 16` regressed all three (`5.30 / 12.92 / 6.57 t/s`). Separately, disabling greedy MTP when `temperature > 0` eliminated a 16.3% draft-hit drag (`5.40 → 6.66 t/s`, `+23.3%` cold). Use `--nvq-hot 1` on tight-RAM devices and `--nvq-hot 32` when >5 GiB RAM is free.
- **Android 15 & seccomp**: [Android app seccomp policy](https://security.googleblog.com/2023/06/learnings-from-kctf-vrps-42-linux.html) restricts `io_uring` in app domains; traditional Linux AIO worked in target execution domains. Always verify per process domain and filesystem.

## Operations, Rollback & Power

See [Dimensity 9300+ Profile](profiles/dimensity-9300-qwen4-35b/README.md) for model parameters and thermal limits. `tools/profile.py --rollback` generates legacy configs for the 32K profile. Optional `sh tools/bypass-charging-mt6375.sh status` inspects MT6375 [charge_behaviour](https://docs.kernel.org/admin-guide/abi-testing.html) (keep system thermal/battery protections enabled).

## Attribution & Release Audit

Built with gratitude to [off-grid-ai/qwen4-phone](https://github.com/off-grid-ai/qwen4-phone) (`nord` & `nvqb`), [IPADS-SAI/Mobiinfer-Android](https://github.com/IPADS-SAI/Mobiinfer-Android), and [MiniMax-AI/MFlashKV](https://github.com/MiniMax-AI/MFlashKV).

[MIT + No Capture License (MITNC-1.1)](LICENSE) (source-available, `LicenseRef-MITNC-1.1`) covers original NFA contributions only; see [NOTICE](NOTICE) regarding upstream patch hunks. Run `python3 tools/audit_privacy.py` to audit the release whitelist and Git index.
