# RedOtter — Linux

**原 OptiScalerNR（dlss-5-amd-project） / Previously OptiScalerNR (dlss-5-amd-project)**
AMD Radeon 水獭图形工具箱 / Graphics Toolkit for AMD Radeon GPUs

**本工具完全免费，如果你是付费购买的，请立即退款并举报。**
**This tool is free. If you paid for it, request a refund and report the seller.**

> **非官方分支 / Unofficial fork**：本包是 **[TheAutomatic/dlss-5-amd-project](https://github.com/TheAutomatic/dlss-5-amd-project)** 的非官方非商业合并修改版（[mochuan-dev/dlss-5-amd-project](https://github.com/mochuan-dev/dlss-5-amd-project)，分支 `rdna3-linux`）。**本人只是个搬运工**：修改/文档/打包/测试全程由 **WorkBuddy + DeepSeek Flash 1214** 完成，本人只是出于玩游戏的需要发起并测试。全部上游、插件链接与署名见包内 `licenses/FORK_NOTICE.md`（根目录亦有 `FORK_NOTICE.md`）及根目录 `NOTICE`；`LICENSE`、`NOTICE` 原样保留，仅限个人非商业使用。

## 中文

本包 = TheAutomatic / DLSSNR-AMD Linux 版（基于 Mochizuki 上游，`install.sh` 原样保留，为权威安装程序）+ 中日韩语言包 + **官方原版 OptiScaler + OtterRR（光线重建）+ 实验性 RTX Remix MC 补丁 + CameraFilters（相机滤镜）+ OptiPatcher + AmdSpoofing（GPU 伪装插件，随 OptiScaler 路线自动安装/卸载，均仅 x86_64）+ HelixSR 自定义超分提供者（官方 OptiScaler 的 `custom/` 机制：HLX DLSS Model E / Preset K、HLX FSR 4，需本机构建，仅 x86_64）** + RedOtter 图形启动器。
适用于 Linux + Proton，AMD RX 9000（RDNA4）显卡（DLSSNR-AMD 与 OtterRR 亦支持 RX 7000 / RDNA3、RDNA3.5，实验性），Mesa 26.2+（RADV；OtterRR 需 Mesa RADV ≥ 26.3）。DLSSNR-AMD 在 RDNA3 / RDNA3.5 上运行由 `linux/shaders/rdna3` 构建的 SPIR-V 着色器（无需 ACO 机器码）；默认按 PCI ID 自动识别，如未识别可在 `dlssnr-amd.ini` 的 `[GPU]` 节设 `Architecture = rdna3` 后重启游戏。

- **x86_64 包**：64 位游戏；支持 OptiScaler 路线（含 DLSSNR-AMD、OtterRR 光线重建、CameraFilters、OptiPatcher 与 AmdSpoofing 插件；AmdSpoofing 把 AMD 显卡报告为 NVIDIA 显卡，让游戏显示 DLSS 选项）、三条 ReShade Feeder 路线及实验性 RTX Remix MC 路线。
- **i686 包**：32 位游戏；只有 ReShade Feeder 路线（OptiScaler、OtterRR 与 CameraFilters 只有 64 位）。

**使用**

1. 解压到任意位置（例如 `~/Games/OptiScaler-NR`），运行 `./OptiScalerNR-Launcher.sh`。需要 `python3`（3.8+）。
   启动器会以应用窗口打开（优先 Chromium / Chrome / Edge / Brave，否则用默认浏览器），只监听 127.0.0.1，关闭窗口后自动退出。
2. 左侧选择游戏（自动扫描 Steam、Heroic、Lutris，也可点 `+` 手动添加），选择安装路线、ASI 插件（NR / OtterRR / OptiPatcher）、启动网络与处理风格。
3. 首次安装 NR 需要选择 NVIDIA 的 `nvngx_dlssnr.dll`（推荐 310.9.16，或 310.8.0）或包含它的 zip；模型会被提取并保存在本包中，之后无需再选。使用 OtterRR 光线重建时，可导入或自备 `nvngx_dlssd.dll`（310.9.1.0 或 310.9.16.0），同样会缓存在本包中。
4. 安装完成后，把显示的 **Steam 启动选项** 复制到：Steam › 游戏属性 › 通用 › 启动选项。
5. 在 ReShade Feeder 路线使用 INT4 档位（优化版超级性能）时，请复制安装完成界面给出的备用启动选项（包含 `VK_ADD_LAYER_PATH` 与 `VK_INSTANCE_LAYERS=VK_LAYER_DLSSNR_int4`）；OptiScaler 路线无需额外 Vulkan 层。
6. **统一 OptiScaler（HelixSR，x86_64）**：包内只有**一个** OptiScaler —— 官方上游 v10 nightly（GPL-3.0，原版菜单界面，Plugin API v3），与 NR、OtterRR 2.x（原生 `PLUGINS → OtterRR` 标签页，不再有独立 overlay 菜单）、CameraFilters、OptiPatcher、AmdSpoofing 插件共存。游戏内按 **Insert** 打开 OptiScaler 菜单：在 Upscaler 列表里切换 `HLX DLSS` / `HLX DLSS Preset K` / `HLX FSR 4` / `HLX FSR 4 Full` / AMD 原生 FSR（4.1.2 / 3.1.6 / 2.3.4，在 `FFX Upscaler` 子下拉里选）/ Intel XeSS，在 `PLUGINS → OtterRR` 设置光线重建，在 `Frame Generation` 选择 XeFG 等；按 **End** 打开 NR Control 调 NR 参数。
   - **HelixSR（HLX DLSS / HLX FSR 4）**：先自备并构建一次 HelixSR 运行时：下载官方 `HelixSR-3.4.1.zip` 解压到任意目录，运行一次 `./helixsr-setup.sh`（从 NVIDIA 官方下载 DLSS DLL 后本机构建 `HelixSR/helixsr.dll`；需要 Preset K 时加 `--preset-k`）。构建产物仅限本机使用，不随包分发。启动器会自动探测 `~/Downloads/HelixSR*`、`~/HelixSR*` 等位置（也可手动指定目录），安装时把运行时复制进游戏目录的 `OptiScaler/custom/`：`HLX DLSS/dlss/`（Model E，`helixsr.dll` + `helixsr.ini`）、`HLX DLSS Preset K/dlss/`（K 的 DLL + modelk 权重/内核 + ini）、`HLX FSR 4 Full/ffx/`（官方包的 HLX FSR 4 Full）、`HLX FSR 4/ffx/amd_fidelityfx_upscaler_dx12.dll`（HelixSR 的 HLX FSR 4 作为独立 custom FFX 提供者；**不覆盖** `OptiScaler/amd_fidelityfx_upscaler_dx12.dll`，所以 AMD 原生 FSR 4/3/2 保留在 Upscaler 的 FSR 条目里，在 `FFX Upscaler` 子下拉中选 `FSR 4.1.2` 等即为 AMD 原版；`HLX FSR 4` 与 AMD 原生 FSR 4 是两套不同实现，前者由 HelixSR 自研运行时驱动，后者是 AMD 原版）。启动器面板可设置 `[HelixSR]` 参数（Int8 / DeepReuse / WaveSize），安装时写入部署后的 `helixsr.ini`；`Dx12Upscaler` 默认设为 `HLX DLSS`，游戏内切换后重装会保留你上次的选择。
   - **光线重建（OtterRR 2.x）**：包内为 OtterRR 2.0.1（`OtterRR.asi` + `OtterRR/` + `OtterRR.ini`，OptiScaler Plugin API v3），启动器勾选 OtterRR 即安装，`nvngx_dlssd.dll`（310.9.1.0 或 310.9.16.0）自动缓存/复制到 `OtterRR/`；游戏内 Insert → `PLUGINS → OtterRR` 设置。
   - **多倍帧生成 — XeFG（内置解锁，2X–6X）**：包内附带 `XeFGUnlock.asi`（独立 ASI 插件，移植自上游 OptiScaler 的 XeFG 多倍解锁 + >2X 节奏补丁），运行时在内存里给 `OptiScaler/libxess_fg.dll`（1.3.1.78）打 5 处补丁并接管 present 节流，不修改磁盘文件。游戏内 Insert → Frame Generation，FG Output 选 XeFG 后，倍率滑条可在 2X / 3X / 4X / 5X / 6X 间自由选择（上限固定 6X，对应 `OptiScaler.ini` 的 `[XeFG] UnlockMFG=true`、`MaxInterpolatedFrames=5`、`ExtraPacing=true`；更高倍率刻意不开放：上游只验证到 6X，再高画质与帧节奏明显变差）。XeFG 不支持独占全屏（可在菜单打开 ForceBorderless）。把 `MaxInterpolatedFrames` 设为 1 或 `UnlockMFG=false` 可关闭解锁回到 2X。
   - **多倍帧生成 — DLSS Enabler（可选，备选路径）**：把 DLSS Enabler 4.x（NexusMods）的 `version.dll` 改名为 `dlss-enabler-headless.dll`，在启动器「多倍帧生成：DLSS Enabler DLL（可选）」中导入（会缓存到本包并部署到 `OptiScaler/`）。游戏内 Insert → Frame Generation：FG Input 选 `DLSSG via Nvngx`，FG Nvngx 选 `Artur's DLSSG` 或 `Combo`，倍率 2X–6X。

## English

This package = TheAutomatic / DLSSNR-AMD for Linux (derived from Mochizuki's upstream; its `install.sh` shipped unmodified — the authoritative installer)
+ the CJK language pack + **official OptiScaler + OtterRR (Ray Reconstruction) + experimental RTX Remix MC patch + CameraFilters + OptiPatcher + AmdSpoofing (GPU spoofing plugin, installed and removed automatically with the OptiScaler route; x86_64 only) + HelixSR custom upscaling providers (official OptiScaler `custom/` folders: HLX DLSS Model E / Preset K, HLX FSR 4; built locally on your PC; x86_64 only)**
+ the RedOtter graphical launcher. For Linux + Proton on AMD RX 9000 (RDNA4; DLSSNR-AMD & OtterRR also support RX 7000 / RDNA3, RDNA3.5, experimental), Mesa 26.2+ (RADV; OtterRR requires Mesa RADV >= 26.3). On RDNA3 / RDNA3.5, DLSSNR-AMD runs SPIR-V shaders built from `linux/shaders/rdna3` (no ACO machine code needed); it detects RDNA3 from PCI IDs automatically, and if detection fails, set `Architecture = rdna3` under `[GPU]` in `dlssnr-amd.ini` and restart the game.

- **x86_64 package**: 64-bit games; OptiScaler route (with DLSSNR-AMD, OtterRR Ray Reconstruction, CameraFilters, OptiPatcher, and AmdSpoofing, which reports the AMD GPU as an NVIDIA card so games offer their DLSS option), three ReShade Feeder routes, and experimental RTX Remix MC route.
- **i686 package**: 32-bit games; ReShade Feeder routes only (OptiScaler, OtterRR, and CameraFilters are 64-bit only).

**Usage**

1. Extract anywhere (e.g. `~/Games/OptiScaler-NR`) and run `./OptiScalerNR-Launcher.sh`. Needs `python3` (3.8+).
   It opens as an app window (Chromium / Chrome / Edge / Brave if present, else your default browser), listens on
   127.0.0.1 only and exits when the window is closed. `--no-browser` prints the address instead.
2. Pick a game on the left (Steam, Heroic and Lutris are scanned; `+` adds any folder), then choose the route, ASI plugins (NR / OtterRR / OptiPatcher), starting network and processing style.
3. The first NR install needs NVIDIA's `nvngx_dlssnr.dll` (310.9.16 recommended, or 310.8.0) or a zip containing it. The model is extracted and kept in this package, so later installs need nothing. For OtterRR Ray Reconstruction, import or supply `nvngx_dlssd.dll` (310.9.1.0 or 310.9.16.0), which is also cached in this package.
4. Copy the shown **Steam launch options** into Steam › game Properties › General › Launch options.
5. To use INT4 levels (Optimized Ultra Performance) on ReShade Feeder routes, copy the alternate launch options printed by the installer (they add `VK_ADD_LAYER_PATH` and `VK_INSTANCE_LAYERS=VK_LAYER_DLSSNR_int4`); the OptiScaler route needs no Vulkan layer.
6. **Unified OptiScaler (HelixSR, x86_64)**: the package has **one** OptiScaler — the official upstream v10 nightly (GPL-3.0, stock menu, Plugin API v3), sitting next to the NR, OtterRR 2.x (native `PLUGINS -> OtterRR` tab; no separate overlay menu), CameraFilters, OptiPatcher and AmdSpoofing plugins. In game press **Insert**: pick `HLX DLSS` / `HLX DLSS Preset K` / `HLX FSR 4` / `HLX FSR 4 Full` / stock AMD FSR (4.1.2 / 3.1.6 / 2.3.4, picked under `FFX Upscaler`) / Intel XeSS in the Upscaler list, configure ray reconstruction in the `PLUGINS -> OtterRR` tab and pick frame generation under `Frame Generation`; press **End** to open NR Control.
   - **HelixSR (HLX DLSS / HLX FSR 4)**: prepare once: download the official `HelixSR-3.4.1.zip`, extract it anywhere and run `./helixsr-setup.sh` once (downloads NVIDIA's DLSS DLL and builds `HelixSR/helixsr.dll` locally; add `--preset-k` for Preset K). Built files stay on this PC and are not bundled. The launcher auto-detects `~/Downloads/HelixSR*`, `~/HelixSR*` etc. (or pick the folder yourself) and at install time copies the runtime into the game's `OptiScaler/custom/`: `HLX DLSS/dlss/` (Model E, `helixsr.dll` + `helixsr.ini`), `HLX DLSS Preset K/dlss/` (K DLL + modelk weights/kernels + ini), `HLX FSR 4 Full/ffx/` (when present in the official folder), `HLX FSR 4/ffx/amd_fidelityfx_upscaler_dx12.dll` (HelixSR's HLX FSR 4 as its own custom FFX provider; `OptiScaler/amd_fidelityfx_upscaler_dx12.dll` is **not replaced**, so stock AMD FSR 4/3/2 stay in the Upscaler's FSR entry under the `FFX Upscaler` sub-dropdown, where `FSR 4.1.2` etc. is AMD's original; `HLX FSR 4` and stock FSR 4 are two different implementations — the former runs HelixSR's own runtime, the latter is AMD's). The launcher panel sets `[HelixSR]` options (Int8 / DeepReuse / WaveSize) in the deployed `helixsr.ini` files; `Dx12Upscaler` defaults to `HLX DLSS`, and an in-game choice of `HLX DLSS Preset K` is kept across reinstalls.
   - **Ray Reconstruction (OtterRR 2.x)**: the package ships OtterRR 2.0.1 (`OtterRR.asi` + `OtterRR/` + `OtterRR.ini`, OptiScaler Plugin API v3). Tick OtterRR in the launcher to install it; `nvngx_dlssd.dll` (310.9.1.0 or 310.9.16.0) is cached/copied into `OtterRR/`. In game: Insert > `PLUGINS -> OtterRR`.
   - **Multi-frame generation — XeFG (built-in unlock, 2X–6X)**: the package ships `XeFGUnlock.asi` (standalone ASI plugin ported from OptiScaler's XeFG MFG unlock + >2X pacing patches). At runtime it patches the mapped `OptiScaler/libxess_fg.dll` (1.3.1.78) at 5 sites and paces each generated frame; the file on disk is untouched. In game: Insert > Frame Generation, FG Output = XeFG; the XeFG multiplier slider then freely offers 2X / 3X / 4X / 5X / 6X (fixed 6X ceiling via `OptiScaler.ini` `[XeFG] UnlockMFG=true`, `MaxInterpolatedFrames=5`, `ExtraPacing=true`; higher multipliers are intentionally not exposed — upstream only validated up to 6X and quality/pacing degrade above it). XeFG does not support exclusive fullscreen (ForceBorderless in the menu helps). Set `MaxInterpolatedFrames=1` or `UnlockMFG=false` to disable the unlock (back to 2X).
   - **Multi-frame generation — DLSS Enabler (optional alternative)**: rename the `version.dll` of DLSS Enabler 4.x (NexusMods) to `dlss-enabler-headless.dll` and import it under "Multi-frame generation: DLSS Enabler DLL (optional)" (cached in this package, deployed to `OptiScaler/`). In game: Insert > Frame Generation, FG Input = `DLSSG via Nvngx`, FG Nvngx = `Artur's DLSSG` or `Combo`, multiplier 2X–6X.

Licences: `LICENSE`, `NOTICE`, `licenses/Mochizuki_MIT.txt`; third-party licences ship next to their components
(see `README.txt`). OptiScaler (`optiscaler/release/`, GPL-3.0) keeps its `Licenses/` and `optiscaler/OptiScaler_SOURCE.txt`;
`XeFGUnlock.asi` (GPL-3.0, ported from OptiScaler) is documented in `licenses/XeFGUnlock_SOURCE.txt`.
NVIDIA DLLs and model weights, and locally built HelixSR network data, are not included and must never be redistributed.
