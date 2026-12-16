# XeFGUnlock.asi

独立 ASI 插件，运行时在内存中给 OptiScaler 自带的 `libxess_fg.dll`（1.3.1.78）打补丁并接管 >2X 帧节流，把 A 卡上的 XeFG 倍率从 2X 上限解锁到 **2X–6X**（上限固定在 6X）。磁盘上的 Intel DLL 不会被修改；若补丁原字节不匹配，插件会整体回滚并保持原版 2X 行为。

## 来源与许可

- **GPL-3.0**（完整许可文本见同目录 `LICENSE`）。
- 移植自 **[optiscaler/OptiScaler](https://github.com/optiscaler/OptiScaler)** commit [`bb1619ec`](https://github.com/optiscaler/OptiScaler/commit/bb1619ec)（“XeFG: unlock multi frame generation and fix >2X pacing”）的 `OptiScaler/proxies/XeFGUnlock.h` 与 `XeFGPacing.h`；本目录为适配独立 ASI 插件（不依赖 OptiScaler 源码树、无 MSVC 重编 OptiScaler 本体）的改写版本。
- 本分支对应源码：`https://github.com/mochuan-dev/dlss-5-amd-project` 的 `tools/linux/xefg-unlock/`。

## 文件

- `XeFGUnlock.cpp`：读取 `OptiScaler.ini` 的 `[XeFG] UnlockMFG / MaxInterpolatedFrames / ExtraPacing`；导出 `InitializeASI`（同步补丁）并在 DllMain 提供回退线程；日志写到游戏根目录 `XeFGUnlock.log`。
- `XeFGUnlockPatches.h`：5 条按 RVA 的字节补丁（U1–U5）与逐条校验/回滚。
- `XeFGPacing.h`：present / 调度 / 时间戳 thunk 的 >2X 帧节流，`g_maxCount` 上限为 5（6X）。
- `XeFGStub.h`：独立构建用的日志与最小 `{}` 格式化。
- `build.sh`：使用 `x86_64-w64-mingw32-g++` 交叉编译 `XeFGUnlock.asi`（x86_64，静态链接，仅依赖 KERNEL32 + UCRT API set）。
- `XeFGUnlock.asi`：预编译产物（1,019,392 字节，sha256 `00a6c0159cabd4c3e04e473ea0bddcf8d86296742bb5bd2bb9ce630a075923f1`），打包脚本直接复制它到 `optiscaler/asi/`。

## 配置（`OptiScaler.ini`）

```ini
[XeFG]
UnlockMFG=true
MaxInterpolatedFrames=5   ; 1 = 关闭解锁(2X)，5 = 6X 上限（>5 会被钳到 5）
ExtraPacing=true

[Plugins]
LoadAsiPlugins=true
```

启动器会自动部署本插件并写入以上键，把上限固定为 6X；游戏内 `Insert > Frame Generation > FG Output = XeFG` 即可在 2X / 3X / 4X / 5X / 6X 间自由选择。校验日志见游戏根目录 `XeFGUnlock.log`（成功时含 `5 of 5 patches applied ... MFG enabled up to 6X`）。

## 重新构建

```bash
cd tools/linux/xefg-unlock
./build.sh
```

依赖 `x86_64-w64-mingw32-g++`（mingw-w64）。打包脚本在 `tools/release/package-linux.sh` 中会校验包内 `optiscaler/release/OptiScaler/libxess_fg.dll` 仍匹配 U1–U5 原字节；若上游更新了该 DLL，需要按新版本重新定位补丁 RVA。
