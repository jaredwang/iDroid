# Xiaomi 18 Fold (XRing O3) & iPhone Duo (`iPhone19,4`) 适配与问题日志

本日志记录将 iDroid 适配到 **Xiaomi 18 Fold（HyperOS / 玄戒 O3 / Mali-G2-Ultra-NX MC16）** 并将 Guest 固件从 iPhone 14（`iPhone14,7` / `24B156`）切换为 **iPhone Duo（`iPhone19,4` / `V68AP` / iOS 27.2.1 `24B91034` / `arm64e_x1`）** 的主要改动、验证结果与当前现存问题。

---

## 一、目标环境

- **宿主机**：Xiaomi 18 Fold（`product:lhasa`, `model:2608BPX34C`），HyperOS `V816`，Android 17
  - **SoC**：XRing O3（`xring_o3_asic`，10 核 ARMv9.2，支持 `paca`/`pacg`/`lrcpc3`/`jscvt`/`sme`/`sme2`，不支持 `FEAT_PAuth_LR`/`FEAT_CPA`/`FEAT_CSSC`）
  - **GPU**：Mali-G2-Ultra-NX MC16（`ro.hardware.vulkan=mali`）
  - **双屏参数**：外屏 `1168×1712 @ 120Hz`（比例 `0.682`），内屏 `1672×2364 @ 120Hz`（比例 `0.707`）；SurfaceFlinger 额外暴露 `360Hz` vsync 模式
- **Guest 固件**：iPhone Duo（`iPhone19,4` / `V68AP` / A20 Pro / Borneo），iOS 27.2.1（`24B91034`），`dyld_shared_cache_arm64e_x1`
  - **外屏规格**：`1398×2034 @ 460 ppi`（`@3x`，比例 `0.687`，与小米 18 Fold 外屏近乎 1:1）
  - **内屏规格**：`1878×2670 @ 430 ppi`（`@3x`，比例 `0.703`，与小米 18 Fold 内屏近乎 1:1）

---

## 二、已完成适配与修复

### 1. Mali-G2-Ultra-NX MC16 Vulkan 硬件加速启用
- **[gpu/patches/metal2vulkan.patch](gpu/patches/metal2vulkan.patch)**：将 `shaderClipDistance`、`shaderTessellationAndGeometryPointSize`、`vertexPipelineStoresAndAtomics` 从 `REQUIRED` 调整至 `OPTIONAL_VERTEX_FEATURES`，使 Mali-G2-Ultra-NX MC16 通过设备准入检查。
- **[gpu/patches/reims-vgpu.patch](gpu/patches/reims-vgpu.patch)**：在 macOS 构建机缺少 Xcode `MetalToolchain` 时自动回退到仓库预编译 `metallibs/`。
- **验证**：`gpu-host` 启用 `surfaces: in place, cached`，`harness` 通过，`backboardd`/`SpringBoard`/`Spotlight`/`DockFolderViewS` 全程走 Mali GPU 硬件渲染。

### 2. Xiaomi 18 Fold (HyperOS) App 适配
- **[app/AndroidManifest.xml](app/AndroidManifest.xml)**：`MainActivity` 的 `configChanges` 补充 `smallestScreenSize|screenLayout|density`，避免折叠/展开状态切换重建 Activity。
- **[app/src/dev/idroid/panel/Gpu.java](app/src/dev/idroid/panel/Gpu.java)**：`--refresh` 上限钳位在 `120 Hz`，避免命中 HyperOS `360Hz` vsync 模式。
- **[app/src/dev/idroid/panel/PanelView.java](app/src/dev/idroid/panel/PanelView.java)**：`surfaceChanged` 中重申刷新率，`DEFAULT_ASPECT` 更新为 `1398f / 2034f`。

### 3. iPhone Duo (`iPhone19,4` / `24B91034` / `arm64e_x1`) 固件适配
- **APFS Sealed Volume 哈希 `0x106` 支持**：
  - **[tools/fwprep/go.mod](tools/fwprep/go.mod)** + **[tools/fwprep/apfs_patch/](tools/fwprep/apfs_patch/)**：通过本地 `replace` 修补 `go-apfs` `reader.go`，读取 `integrity_meta_o` 的 `hashType`，仅在 `hashType == 0 || hashType == 1` 时强制按 SHA-256 校验，兼容 `iPhone19,4` 的 `hashType = 262 (0x106)`。
- **ARMv9.5 `arm64e_x1` 指令兼容**：
  - **[tools/fwprep/cache.go](tools/fwprep/cache.go)**：支持 `dyld_shared_cache_arm64e(_x1)?`；在 `plainPauth()` 中静态 1:1 重写 `FEAT_PAuth_LR`（`pac*sppc` / `aut*sppc*` / `{pac,aut}i{a,b}171615` → `nop`，`ret*sppc*` → `ret`）和 `FEAT_CPA`（`addpt`/`subpt`/`maddpt`/`msubpt` → 普通算术指令）；新增 `codePatchesX1`（`24B91034` QuartzCore 软件渲染器跳转、`CAMetalContextCreate` 及 `CASecureIndicatorLayer` 校验跳过）。
  - **[kernel/loader.cpp](kernel/loader.cpp)**：自动识别 `dyld_shared_cache_arm64e_x1`；更新 `restore_metal_compositor()` 适配 `24B91034`；加载独立可执行 `__TEXT` 段时静态重写 `FEAT_PAuth_LR` 与 `FEAT_CPA`。
  - **[kernel/isa_compat.cpp](kernel/isa_compat.cpp)**：在 `SIGILL` 中无条件软模拟 `FEAT_PAuth_LR`、`FEAT_CPA`、`FEAT_CSSC`（`abs`/`cnt`/`ctz`/`smax`/`umax`/`smin`/`umin` 寄存器与立即数形式）、Apple TPRO（`tchangeb`/`tchangef`）与 MTE `irg`（覆盖 FIPS 自检未静态改写的 `libcorecrypto.dylib` 及独立二进制）。
- **设备标识、注册表、显示与构建脚本**：
  - **[app/src/dev/idroid/panel/FirmwareDownload.java](app/src/dev/idroid/panel/FirmwareDownload.java)**、**[FirmwareInstall.java](app/src/dev/idroid/panel/FirmwareInstall.java)**、**[tools/fwprep/install.go](tools/fwprep/install.go)**：更新至 `iPhone19,4` / `27.2.1` / `24B91034`（`DeviceTree.v68ap.im4p`）。
  - **[kernel/bsd_sysctl.cpp](kernel/bsd_sysctl.cpp)**、**[kernel/mig.cpp](kernel/mig.cpp)**、**[kernel/codesign.cpp](kernel/codesign.cpp)**、**[tools/fwprep/registry.go](tools/fwprep/registry.go)**、**[tools/fwprep/data.go](tools/fwprep/data.go)**：切换至 `V68AP`/`iPhone19,4`/`24B91034`/`T8160`、`CPU_SUBTYPE_ARM64E_X1 (12)`、`CPUFAMILY_ARM_BORNEO (0x7db56df1)`；裁剪 `arm-io/eic` 与 `core-brightness/sil-enabled` 避免 `CASecureIndicatorLayerInvalidName` 崩溃。
  - **[kernel/iokit.cpp](kernel/iokit.cpp)**、**[gpu/host/gpu-host.cpp](gpu/host/gpu-host.cpp)**：主面板分辨率更新为外屏 `1398×2034 @ 460 ppi`。
  - **[scripts/build-apk.sh](scripts/build-apk.sh)**：修复 Homebrew Go 的 `LICENSE` 查找路径与本地 `replace` `(devel)` 依赖提示。

### 4. `MercuryPosterExtension` 后台崩溃重启修复
- **根因**：`V68::Sky::frag` 着色器使用了上游 `metal2vulkan` 尚未实现的 `ProgramScopeResource`，导致 `MercuryPosterExtension.appex` 在后台持续崩溃重启。
- **修复**：在 **[tools/fwprep/data.go](tools/fwprep/data.go)** 增加 `prunedPosterExtensions`，将 `MercuryPosterExtension.appex` 移出至 `/private/var/staged_system_apps/.pruned/`。
- **验证**：重启进桌面后 `ikernel.log` 崩溃数降至 **0**。

### 5. 主帧缓冲从 10-bit `RGB10A8_2P_XR10` 降为 8-bit `BGRA8`
- **根因**：`iPhone19,4`（`24B91034`）中 `QuartzCore` 的 `CA::WindowServer::IOMFBDisplay` 像素格式选择函数（`0x1842d7f68`）会按 `Display+0x2b0` bit 3 直接进入 `'b3a8'`（10-bit 双平面 `RGB10A8_2P_XR10`），绕过了 `CAEnableDeepFramebuffer=false`。
- **修复**：在 **[tools/fwprep/cache.go](tools/fwprep/cache.go)** 的 `codePatchesX1` 新增两条 4 字节补丁：
  - `0x184393754`：`bl MGGetBoolAnswer("HasExtendedColorDisplay")` → `mov w0, #0`（消除 `CADeviceUseCIF10` 与 `cfprefsd` 的启动竞态）；
  - `0x1842D8058`：`ldr x16, [x20]` → `b 0x1842D80A0`（跳过 `'b3a8'` 分支，走 8-bit `'BGRA'`）。
- **验证**：
  - `surface 1/2` 显存由 `14000 KiB` 降至 **`11200 KiB`**（省 25%）；
  - 合成格式由 `550`/`554` 切换为 **`80` (`BGRA8Unorm`)**，`extended-range` 精度降级告警清零；
  - 进桌面一批 GPU 耗时由 `91.0 ms`（最长 `18.6 ms`）降至 **`50.1 ms`（最长 `4.2 ms`）**。

### 6. 无法滑动和点击修复
- **根因**：`DeviceTree.v68ap.im4p` 带有未模拟的折叠合盖传感器 `aop-smart-cover`（状态未知时 `backboardd` 默认报 `BKSHIDEventSmartCoverClosed`），以及 `dispsec`/`display1` 与 `surface-type`（使 `backboardd` 把触控抑制权转交给 `SpringBoard` 折叠外壳逻辑）。
- **修复**：在 **[tools/fwprep/registry.go](tools/fwprep/registry.go)** 裁剪 `aop-smart-cover`、`dispsec`、`display1` 并移除 `disp0`/`display0` 的 `surface-type`。
- **验证**：滑屏可 0 丢帧流畅滑入 **App Library**，点击主屏图标精准命中。

---

## 三、现存问题清单（Known / Open Issues）

### 1. 点击系统 App 弹出 `"<App>" Needs to Be Updated` 无法打开（高优先级）
- **现象**：点击桌面 **Settings（设置）** 等应用时，弹出系统提示：`"Settings" Needs to Be Updated — The developer of this app needs to update it to work with this version of iOS`。
- **初步定位**：高度怀疑与 `hw.cpusubtype` / `OSKernelCPUSubtype`（当前上报 `12` = `CPU_SUBTYPE_ARM64E_X1`）、`LaunchServices`（`lsd`）或 `MobileInstallation` 对系统 App 切片架构兼容性判定不匹配有关（部分系统 App 二进制仍为 `arm64e` subtype 2 或 `LSApplicationRecord` 校验了某项 sysctl/DeviceTree 属性）。
- **后续方向**：检查 `Preferences.app` 的 Mach-O `cpusubtype` 与 `lsd` / `SpringBoard` 触发 `Needs to Be Updated` 的具体条件并修复。

### 2. 系统弹窗毛玻璃背景透明/缺失与部分 HeapTexture 拒绝（中优先级）
- **现象**：`"Settings" Needs to Be Updated` 弹窗文字与按钮背后的半透明背景/模糊材质缺失，文字直接叠在桌面图标上；`gpu-host.log` 中出现：
  - `Unsupported(HeapTexture { pixel_format: RGBA16Float })`
  - `Unsupported(HeapTexture { pixel_format: BGRA8Unorm })`
- **初步定位**：可能与 `reims-vgpu` / `metal2vulkan` 拒绝 Mali 上的部分 HeapTexture 分配，或启动参数里的 `CA_DISABLE_COMPUTE_BLUR=1` 有关。
- **后续方向**：在 Mali 上排查 `metal2vulkan` 的 HeapTexture 限制与 `CA_DISABLE_COMPUTE_BLUR=1` 对 Liquid Glass / 系统弹窗背景材质的影响。

### 3. 开机首次渲染图标期间 `iconservicesagent` 瞬时高 CPU（中优先级）
- **现象**：开机后生成桌面 20 个图标缓存期间，`iconservicesagent` 会有 3-4 个线程满载约数十秒（且内核态 `stime` 约为用户态 `utime` 的 2 倍）；**图标缓存完成后空闲 CPU 归零（0%）**。
- **根因**：由于启用了 `RB_DISABLE_GPU=1`，图标由 CPU 渲染；`arm64e_x1` 固件中的 `FEAT_CSSC` 指令（`smax`/`smin`/`umax`/`umin`/`abs`/`cnt`/`ctz`）在玄戒 O3 上未静态重写，像素热循环里高频触发 `SIGILL` 进出 `kernel/isa_compat.cpp` 软模拟。
- **后续方向**：评估对高频 `FEAT_CSSC` 路径增加静态重写/跳板优化，或评估在 Mali 上安全恢复部分 GPU 图标渲染。

### 4. 后台进程 `heard` 持续高频刷日志（中优先级）
- **现象**：`logdata.statistics.0.txt` 显示 `/System/Library/PrivateFrameworks/HearingCore.framework/heard` 占全系统 `logd` 日志量的 **88.8%**（约每 3 分钟写入 ~58 MB），同时是后台第二高 CPU 消耗进程。
- **后续方向**：确认无依赖副作用后，将 `com.apple.heard` 加入 `tools/fwprep/data.go` 的 `launchdDisabledLabels`（并排查 `SpringBoard` 占 ~10% 日志的原因）。

### 5. 桌面小组件（Weather / Calendar）显示空白（低优先级）
- **现象**：主屏顶部的 Weather 和 Calendar 小组件显示为纯白圆角卡片。
- **初步定位**：可能受无网络/定位服务、缺少相关后台 daemon 或 `WidgetRenderer_Default` 在 `RB_DISABLE_GPU=1` 下的渲染路径影响。

### 6. 小米 18 Fold 展开态内屏（`1878×2670`）与动态折叠切换尚未适配（待开发）
- **现状**：目前固定按 iPhone Duo 外屏 `1398×2034 @ 460 ppi` 启动，且为了保证单屏触控正常，已在 `registry.go` 临时裁剪 `display1` / `dispsec` / `aop-smart-cover`。
- **后续方向**：适配展开态内屏 `1878×2670`（比例 `0.703` 与小米 18 Fold 内屏 `1672×2364` 比例 `0.707` 高度一致），并研究折叠/展开状态联动切换。

### 7. 默认壁纸为空黑背景（已知权衡）
- **现状**：为解决 `MercuryPosterExtension.appex` 在 `metal2vulkan` 下因 `ProgramScopeResource` 未实现导致的无限崩溃重启，已将其移至 `.pruned/`，因此桌面默认显示纯黑背景。
- **后续方向**：待上游 `metal2vulkan` 支持 `ProgramScopeResource` 后可恢复动态壁纸，或预置静态壁纸。
