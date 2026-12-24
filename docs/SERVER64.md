# 64K server build · 64K 服务构建

The paired build runs on ARM64 Android with Termux, Python 3, Git and Clang. The profile targets Dimensity 9300+ with the Qwen4-35B-A3B NVQ2 pack. See [NOTICE](../NOTICE) before redistribution. Build outside this repository and use a fresh output directory.

在 ARM64 Android 的 Termux 中编译。下列配置面向天玑 9300+ 的 Qwen4-35B-A3B NVQ2 模型包。每次构建使用新的仓库外目录。引擎和网关共用采样协议，升级或回退时一起切换。

```sh
git clone https://github.com/off-grid-ai/qwen4-phone.git ../qwen4-phone
git -C ../qwen4-phone checkout --detach 1dab7b50e9cab87e40d03f0a99d724f884309c66
python3 tools/build.py ../qwen4-phone ../nfa-server --server64 --test
(cd ../nfa-server && sha256sum -c SHA256SUMS)
python3 tests/launch.py
python3 tools/profile.py profiles/dimensity-9300-qwen4-64k/profile.env
```

## Build contract · 构建约定

- The engine applies M4.4, M4.7, M5.2, M5.2d, 64K FP16, B6 serve, M6.1 and M6.2 in order. B6 supplies the missing budget and cancellation headers. M5.3 INT8 KV and the experimental Route C branch stay separate.
- The gateway starts at upstream `engine/chat/nordchat.c`, then applies B6, compact, temperature, M7-Guard and M6.2. Source digests are checked at each step. `tools/focus.h` provides general routing keywords. Private domain keywords and rules stay local.
- `--test` runs synthetic CPU and gateway tests. Add `--tokenizer DIR` to exercise nudge capacity and the real encoder. `--cpu cortex-x4` selects the engine target used for the reference build. Tests run on the build CPU. The default is `native`.
- 当前构建覆盖推理引擎和 OpenAI 兼容网关。视觉编码器、模型、分词器、可选规则、设备级守护程序及独立 LoRA 训练实验均由使用方另备。公开版使用通用 Focus 词表。维护者可用 `--focus-header FILE` 指定哈希匹配的本地原始头文件来复核部署版本。该选项不会上传文件。
- To roll back, stop the pair and restore a previously verified build and profile. The 32K `nord52` has its own [profile](../profiles/dimensity-9300-qwen4-35b/README.md) and protocol. Do not pair it with this gateway.

## Local assets · 本地文件

| Location | Files |
|---|---|
| `PACK` | `trunk-slim.gguf`, `nvq-rank-chat.bin`, `nord-mtp-h4s300.gguf`, `mtp2-exp-q2r.gguf`, `nord-draft-vocab.bin` |
| `PACK` dense | `router-e256.gguf`, `d4-hc.gguf`, `d-qkv-iq4.gguf`, `dense-qkv.gguf` |
| `EXPERTS` | Path to the compatible NVQ2 expert file for this pack |
| `FILES` | `vocab.txt`, `merges.txt`. Defaults to `PACK` |
| `FILES` with `--vision` | Executable `nordvis`, `mmproj-qwen4.gguf`, `vocab-qwen4.gguf` |
| `FILES` with `--web` | Trusted `index.html`, `screen.html`, `tok.js` and matching `vocab.json.gz` |
| `FILES` with `--agent` | Optional `agent_rules.txt` |

Set `PACK`, `FILES` and `EXPERTS` to your local paths. Run the preflight before starting the service. It verifies the built pair, readable paths and the reference token IDs for `NFA` (45, 3505). It does not read weight contents, check RAM, bind a port or run generation.

```sh
python3 tools/serve.py ../nfa-server "$PACK" --files "$FILES" --experts "$EXPERTS" --check
```

## Foreground service · 前台服务

The gateway requires an **empty, dedicated tmpfs directory** owned by the service UID, mode 0700. Its maintenance thread removes expired files. The default path is `/dev/shm/qwen4-private`. If unavailable in your Android environment, provision an accessible tmpfs directory ending in `nfa-private` or `qwen4-private` and pass its absolute path via `--private-dir` **at build time**. The launcher never mounts filesystems. Use one instance per private directory.

网关启动需要一个专用的空 tmpfs 子目录，权限 0700，归运行用户所有。先确认该目录可访问。若默认路径不可用，在编译时指定 `--private-dir`。网关会清理过期文件，请勿把共享目录用作缓存。仅运行编译、单测和 `--check` 时无需挂载。正式运行前核对设备的内存与温控条件。

```sh
python3 tools/serve.py ../nfa-server "$PACK" --files "$FILES" --experts "$EXPERTS"
```

- Loopback only, port 8080 by default. Use `--port` to change it. The gateway loads the model on the first inference request. Query `/health` and `/v1/models` separately from generation. Keep the service local.
- `--agent` selects greedy Agent mode. Chat accepts temperature, top-p, sampling top-k, repeat and presence penalties. The launcher sets both `NFA_CHAT_TOPK=8` and `NORD_TOPK=8`. Running the raw gateway without the former defaults to four experts in Chat. Sampling `top_k` controls token candidates independently.
- `--snapshots` enables three lazy slots in a temporary subdirectory of the private tmpfs. Ensure enough space for images and snapshots. The public launcher leaves snapshots off by default. Live prefix reuse remains enabled.
- `--vision` uses four CPU threads. The launcher leaves device frequency policy, firewall rules and power settings alone. Profile thresholds are data for an external supervisor. The launcher does not enforce them.
- 对外预算为 65,536，内部长度为 65,568。专家缓存由引擎根据上下文位置和可用内存调节。超过 32K 后默认槽数上限为零，正数覆盖值会改变此行为。配置中的 `auto` 表示省略 `NFA_P4_MAX_SLOTS`。提示快照默认上限为 16,384。

## Verification · 验证结果

Termux Clang 21.1.8, `--cpu cortex-x4`, default private directory, pinned upstream. Different toolchains and flags can change these hashes.

| Artifact | SHA-256 |
|---|---|
| Engine, both builds | `c3372811063f09e1508007d2ac6504fd42ea28cf21c9b1a60a385acae3cfdec7` |
| Gateway, public Focus | `1e4f528805dd98882a83863f7048b21a558ef52878a5430ad89a1c6a67d99d1e` |
| Gateway, local reference Focus | `67d95cbbbe7c5daec648e137cfa62e3e15e19c56d377e71daf9bef85d8691b87` |

本轮核验包括 32K 兼容构建、64K 边界、快照、稀疏草稿、采样、M7、6,816 组计算结果对照和目标设备的分词器预检。公开版引擎与设备部署文件一致。网关使用原始 Focus 词表时也一致。本轮没有运行新的整模型性能测试。
