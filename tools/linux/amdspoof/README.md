# AmdSpoofing.asi（Linux 重写版 · 普适化）

OptiScaler 的 GPU 伪装 ASI 插件：拦截 SetupAPI / D3DKMT / User32 的显卡查询，把 AMD 显卡报告为 NVIDIA 显卡，让只认 NVIDIA 适配器的游戏也暴露 DLSS 超分选项。本分支从 `2.3.4-rdna3-test` 起随包附带**普适化新版**（任意 AMD 显卡通用、可配置目标身份），替换早期只硬编码 RX 7600 XT（`DEV_7480 → DEV_2684`）的旧重写版。

## 来源、原作者与许可

- **原版上游插件**：`AmdSpoofing.asi`（Windows，面向旧版 OptiScaler），作者 **Overclockers**（GitHub：[github.com/Overclockers](https://github.com/Overclockers)），发布于 **[Overclockers/OptiScaler-Releases — amd_spoofing_enhance_0.0.2](https://github.com/Overclockers/OptiScaler-Releases/releases/tag/amd_spoofing_enhance_0.0.2)**（2026-11-15，原版二进制 288,256 字节，sha256 `aec35bc796d3cce36d6a77e6c2ee418394d87b3671f594d96918a8dd1f6b322f`）。原版在 Linux/Proton 下报 `inactive: no matching AMD display adapter` 而不生效，且无公开源码；**原版二进制不随包分发**。
- **本包插件**：同功能的独立 Linux/Proton 重写版（不是 Overclockers 源码的衍生品，原版创意与实现归功于 Overclockers），MIT 许可，Copyright (c) 2026 DLSS5-AMD Linux Toolkit contributors（见同目录 `AmdSpoofing_LICENSE.txt`）。源码：`amdspoof.c`（本目录为公开副本；构建以工具链仓库 `source/dlssnr-automatic/linux/package/optiscaler/amdspoof.c` 为准），本分支（mochuan-dev / DeepSeek Flash 1214）维护，使用 MinHook（BSD-2-Clause）静态编译。
- 包内 `optiscaler/asi/AmdSpoofing_SOURCE.txt` / `AmdSpoofing_LICENSE.txt` 会随启动器安装到游戏 `OptiScaler/Licenses/`。

## 新插件做了什么

相对早期 Linux 重写版（硬编码 `DEV_7480`、写死不读配置、6 个 hook）：

1. **任意 AMD 显卡通用**：`VEN_1002` + 任意 `DEV_xxxx` → `VEN_<vendor>` / `DEV_<device>`（默认 `VEN_10DE` / `DEV_2684`）；名称/厂商含 `AMD`、`Radeon`、`ATI`（词边界匹配，避免误伤 `COMPATIBILITY`）、`Advanced Micro Devices` → 目标 GPU 名 / `NVIDIA`；输入大小写不敏感，输出统一大写，原地等长替换。
2. **Hook 面补齐（共 8 个）**：`SetupDiGetDeviceRegistryPropertyW/A`、`SetupDiGetDevicePropertyW`（DeviceDesc / FriendlyName / Manufacturer / HardwareIDs / CompatibleIDs / BusReportedDeviceDesc）、`SetupDiGetDeviceInterfaceDetailW/A`、`D3DKMTQueryAdapterInfo`（`Type=1` → `nvwgf2umx.dll`）、`EnumDisplayDevicesW/A`。
3. **目标身份可配置**：沿用原版插件在 `OptiScaler.ini` 的 `[Spoofing]` 键 `SpoofedVendorId` / `SpoofedDeviceId` / `SpoofedGPUName`（`auto` 或缺省保持默认 `10DE:2684` / `NVIDIA GeForce RTX 5090` / `nvwgf2umx.dll`）；支持 `0x` 前缀、引号、行内 `;`/`#` 注释、UTF-8(BOM)/UTF-16LE；插件旁的 `AmdSpoofing.ini` 优先级最高。
4. **可确认的日志**：`OptiScaler/plugins/AmdSpoofing.log` 新增 `identity: <name> (VEN_xxxx DEV_xxxx, umd=nvwgf2umx.dll)` 与 8 条 `hook ... -> 0` 记录；`replacement AmdSpoofing loaded` + `identity:` 即表示加载的是新版。

## 配置示例

```ini
; OptiScaler.ini（或同目录 AmdSpoofing.ini 覆盖）
[Spoofing]
SpoofedVendorId=10de
SpoofedDeviceId=2684
SpoofedGPUName=NVIDIA GeForce RTX 5090
```

启动器安装 OptiScaler 路线时自动部署到 `OptiScaler/plugins/AmdSpoofing.asi`，无需手动配置；默认行为与原版可用组合一致。

## 文件

- `amdspoof.c`：插件源码（23,330 字节；公开副本，与工具链仓库同步）。
- `AmdSpoofing_LICENSE.txt`：MIT 许可。
- `AmdSpoofing_SOURCE.txt`：随包分发的中英文来源/改动说明（与包内一致）。
- 预编译产物在包的 `optiscaler/asi/AmdSpoofing.asi`（约 140 KB），由工具链 `linux/build/build_package.sh` 编译。

## 重新构建

```bash
# 在 dlssnr-automatic 工具链仓库内
x86_64-w64-mingw32-gcc -shared -O2 -DNDEBUG \
  -Iartifacts/ref/DLSS5-Feeder/external/minhook/include \
  -o AmdSpoofing.asi linux/package/optiscaler/amdspoof.c "$out"/mh_*.o \
  -static -static-libgcc
```

（正常打包直接跑 `NR_ARCH=x86_64 bash linux/build/build_package.sh <out>`，会按上述命令编译并复制说明/许可。）
