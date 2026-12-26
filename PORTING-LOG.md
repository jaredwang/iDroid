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
  - **[tools/fwprep/go-apfs.patch](tools/fwprep/go-apfs.patch)**：（2026-12-16 改为采用 tiann/iDroid#2456 的做法，删去本地 `apfs_patch/` 与 `go.mod` 的 `replace`）读取 `integrity_meta_o` 的 hash 类型，`0x106` 时按 SHA3-256 校验节点哈希，其余仍按 SHA-256，兼容 `iPhone19,4` 的 OS cryptex。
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
- **修复**：在 **[tools/fwprep/data.go](tools/fwprep/data.go)** 增加 `prunedPosterExtensions`，将 `MercuryPosterExtension.appex` 移出至 `/private/var/staged_system_apps/.pruned/`。（第 11 条已恢复。）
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

### 7. 2026-12-10：修复点击系统 App 弹出 `"<App>" Needs to Be Updated`
- **根因**：弹窗是 SpringBoard 的「32 位 App」提示。`installd`（`MIExecutableBundle compatibilityState`）靠 libdyld 的 `macho_best_slice` 判断架构；libdyld 用 sysctl `kern.grade_cputype` 问内核能否运行 `arm64e.x1` 切片，ikernel 没有实现它，于是所有 x1 程序都被判为 `EBADARCH`，该结论又被写进 LaunchServices 数据库。（`Preferences` 本身就是 x1，先前「部分 App 仍是 subtype 2」的猜测不成立；`hw.cpusubtype` 也没有错。）
- **修复**：**[kernel/bsd_sysctl.cpp](kernel/bsd_sysctl.cpp)** 实现 `kern.grade_cputype`。
- **已有安装须重新登记 App**：停机后把 `/private/var/mobile/Containers/Data/InternalDaemon/*/Library/Caches/*com.apple.LaunchServices-*.csstore` 移走，`lsd` 会在下次启动重建（约 2.5 分钟，期间停在开机画面）。全新安装不需要。
- **验证**：`tests/guest/bestslice.c`；设置、日历实测可打开。

### 8. 2026-12-10：系统弹窗/菜单/Dock 毛玻璃缺失
- **根因**：Mali 要求 Core Animation 模糊用的中间纹理使用独立显存（dedicated allocation），`metal2vulkan` 因此拒绝把它放进 `MTLHeap`（`Unsupported(HeapTexture)`），模糊所用的纹理就没有了。与 `CA_DISABLE_COMPUTE_BLUR=1` 无关（该项保留）。
- **修复**：**[gpu/patches/metal2vulkan.patch](gpu/patches/metal2vulkan.patch)**：这类纹理改为在堆外自行分配（`Source::HeapOwn`）。
- **验证**：长按菜单、确认弹窗、Dock 毛玻璃均正常，设置页卡片的黑角消失，`gpu-host.log` 无 `HeapTexture` 拒绝。

### 9. 2026-12-10：图标渲染慢、`iconservicesagent` 高 CPU
- **根因**：`FEAT_CSSC` 指令逐条 `SIGILL` 软模拟。
- **修复**：**[kernel/isa_compat.cpp](kernel/isa_compat.cpp)** / **[kernel/loader.cpp](kernel/loader.cpp)**：共享缓存中同一处陷入 32 次后，改写成跳到等价代码的 `b`（保持标志位、寄存器与红区不变）；代码区后预留 slab，子进程经 fork/exec 继承。`libcorecrypto` 除外：开机 FIPS 自检会校验它的代码，改写会让 launchd panic。
- **验证**：替换代码对拍 120 万次无差异；单次图标渲染 CPU 由 2 万余 tick 降到约 1200 tick。

### 10. 2026-12-10：`heard` 刷日志、小组件空白
- **[tools/fwprep/launchd.go](tools/fwprep/launchd.go)**：停用 `com.apple.accessibility.heard`（真实 label，不是 `com.apple.heard`）；恢复先前被停用的 WidgetKit 守护进程 `com.apple.chronod`。已有安装用 `IDROID_TARGET=app scripts/prepare-data.sh` 生效。
- 小组件已能渲染；天气没有定位/网络数据时停在占位样式。启用后首次启动各小组件扩展会占几分钟 CPU，随后归零。

### 11. 2026-12-10：恢复默认壁纸（`MercuryPosterExtension`）
- **着色器**：**[gpu/patches/metal2vulkan.patch](gpu/patches/metal2vulkan.patch)** 支持程序作用域的纹理与采样器绑定，`V68::Sky::frag` 得以编译；**[tools/fwprep/data.go](tools/fwprep/data.go)** 把第 4 条移走的扩展放回原处。
- **天空一片纯白**：壁纸层会再叠画一次，alpha 只作前景（景深）蒙版，所以图层声明「alpha 未预乘」。Core Animation 用 IOSurface 的 bulk attachments 把这一声明传给 `backboardd`，ikernel 却丢弃了它，天空于是按预乘合成、亮度翻倍。**[kernel/iosurface.cpp](kernel/iosurface.cpp)** 现实现 selector 27 与 trap 9，存入客户端共享的状态页。
- **验证**：`tests/guest/surfacebulk.c`；真机主屏天空渐变正常。

### 12. 2026-12-13：打开 App / 返回桌面卡顿
- **定位**：打开「设置」期间宿主 CPU 合计约 1 核（共 10 核），不是 CPU 瓶颈；瓶颈在 `backboardd` 合成：`gpu-host.log` 中同步调用 `4/0x105` 每秒 65 次、合计 62.5 ms（`HEAP_TEXTURE_SIZE_AND_ALIGN`，类型 536，排在 ring 0 的提交之后），过渡期间每秒 478 ms GPU 时间、单个命令缓冲最长 44–50 ms。
- **修复**（移植上游未合并 PR 的思路，补丁保留原作者）：
  - tiann/iDroid#1375：**[gpu/host/gpu-host.cpp](gpu/host/gpu-host.cpp)** 未命中缓存的纹理尺寸查询直接问设备，不再进 ring 0；缓存键清零未初始化的 `reserved_2c`。配套 `gpu/patches/reims-vgpu/0024`。
  - tiann/iDroid#1276：render pass 的 `renderArea` 按各 draw 的 scissor 包围盒收窄（只在全部 LOAD 时，语义不变），整幅 CLEAR 的颜色附件从 `UNDEFINED` 迁移，减少 Mali 分块渲染的片上读写。`gpu/patches/reims-vgpu/0025`、`gpu/patches/metal2vulkan/0045`、`0046`。
  - 顺带：`scripts/gpu-sources.sh save` 把合并留下的重号补丁（两个 0041、两个 0042）重排为连续编号，内容不变。
- **验证**（真机）：
  - 稳态下 `4/0x105` 降到每秒 1–3 ms；
  - 竖屏布局下打开「设置」约 35 fps、返回桌面 53–57 fps，最长一帧约 21–27 ms。更换 GPU 库后第一次打开会编译流水线（类型 525）、卡几百毫秒，之后有缓存，重启后仍有效。
- **试过未采用**：
  - #1374 的 `0045`（非 Adreno 不在 fetch 拆分前重启 render pass）：同一布局下 A/B 对比，GPU 时间 912–926 ms 对 926–970 ms，无可测收益，且有画面正确性风险；
  - `0049`（去掉命令缓冲之间的 barrier）：无法确认安全。

### 13. 2026-12-14：真实铰链角传感器 (`Sensor.TYPE_HINGE_ANGLE`) 与 `V68` 相机配置泛化
- **真实铰链与姿态 HID 链路**：
  - **[app/src/dev/idroid/panel/FoldSensor.java](app/src/dev/idroid/panel/FoldSensor.java)**：接入标准 Android API 30+ `Sensor.TYPE_HINGE_ANGLE`（小米 18 Fold 400Hz 铰链传感器），上限 60Hz、`0.5°` 抖动死区、`135°/115°` 平展/半折迟滞、角速度估算与 `150 ms` 静止收敛；外屏/反折态下仅记录最新角度不误切内屏，无铰链传感器设备自动回退原离散开关。
  - **[kernel/hostlink.h](kernel/hostlink.h)** / **[kernel/hostlink.cpp](kernel/hostlink.cpp)** / **[app/src/dev/idroid/panel/PanelLink.java](app/src/dev/idroid/panel/PanelLink.java)**：向后兼容扩展 20 字节 `IDFD` 尾部的角速度（`f32`）与状态标志（`kFoldLive` / `kFoldMoving`）并关联 `IDTM` 单调时钟；高优状态跳变走输入队列、连续角度微调走传感器队列。
  - **[kernel/iokit.cpp](kernel/iokit.cpp)**：实时铰链流直推 `kHingeBegan` / `kHingeChanged` / `kHingeEnded` 与真实角速度（大跨度切换保留 `hinge_sweep` 平滑过渡，步进提速至 `15°/8ms`），并让 `Device Pose`（`0xFF00/0x23`）随实际设备方向更新；引入 `g_panel_ready` 就绪面板原子交接与熄屏 `clear_panel` 清理，避免折叠切换时重提旧屏失效 Surface 造成黑屏；在 `fold_from_host` 与方向传感器输入处提前同步目标面板硬件旋转 `panel.turns`（`sync_panel_orientation`），确保内屏首帧直接以横屏正向渲染，消除首次展开时由竖屏闪动到横屏的问题。
  - **[app/src/dev/idroid/panel/PanelView.java](app/src/dev/idroid/panel/PanelView.java)**、**[PanelLink.java](app/src/dev/idroid/panel/PanelLink.java)**、**[MotionSensors.java](app/src/dev/idroid/panel/MotionSensors.java)**：移除端侧重复叠加 `panelTurns` 的偏移，并在开机即处于折叠内屏旋转态时触发强制方向重同步脉冲。
- **`iPhone19,4` (`V68`) 相机配置准备与 ISP 加载修复**：
  - **[tools/fwprep/camera.go](tools/fwprep/camera.go)**：由硬编码 `D27`/`J310` 泛化为自动扫描 `CMCapture.framework/*/AVCaptureSession.plist`（命中 `V68`），将折叠双前置（`Outer Wide Camera` / `Inner Wide Camera`）映射为 `Front Camera` 并继承 `Back Camera` 预设，同时剥离 `deviceInfoBase`、补齐 `mediaType: "vide"` 并关闭未支持的 Apple ISP / Depth / MBNR / SmartStyle 管线选项，消除启动日志 `Camera preparation failed`。
  - **[kernel/loader.cpp](kernel/loader.cpp)**：`24B91034` 的 `dyld_shared_cache_arm64e_x1` 缓存内置了苹果原版 `/System/Library/MediaCapture/ISP.mediacapture`（及 `H16ISP.mediacapture`），导致 `cameracaptured` 在 `dlopen` 时绕过磁盘文件；现于 `map_shared_cache()` 通过 `hide_disk_overridden_cache_dylib()` 在进程私有映射的 `dylibsTrie` 与 `dyld_cache_image_info` 中就地屏蔽磁盘已覆盖的条目，不改动磁盘共享缓存文件。
  - **[guest/camera/provider.m](guest/camera/provider.m)**：`24B91034` 的 `CMCapture` 解析 `SupportedFormatsArray` 时强校验 `VideoFieldOfView` 字典键（缺失会抛出 `NSInvalidArgumentException` 导致 `cameracaptured` `abort`）；现结合镜头 `PixelSize` / `FocalLength` 计算并补齐 `VideoFieldOfView`（已实测 `cameracaptured` 成功映射磁盘 `ISP.mediacapture` 且常驻无崩溃）。

---

### 14. 2026-12-16：双屏 @2x 渲染（画质「2×」）
- **起因**：iOS 按 iPhone Duo 原生分辨率出图（外屏 1398×2034、内屏 2007×2853，@3x），小米 18 Fold 的屏幕只有 1168×1712 / 1672×2364，每帧多画约 45% 的像素再缩小显示；第三章第 4 条的 GPU 耗时与像素面积成正比。
- **修复**：
  - **[kernel/identity.cpp](kernel/identity.cpp)**：`--phone-display` 接受根目录自身面板的 @2 版本（`932x1356@2`，点数不变）及原样的 @3；**[kernel/iokit.cpp](kernel/iokit.cpp)** `panel_at()` 让内屏按同一 scale 缩小（1338×1902 @287 ppi）。
  - **[kernel/iokit.cpp](kernel/iokit.cpp)**：V68 的 MobileGestalt 从 `/product/display0`、`display1` 读 `display-scale`（`/chosen` 的不起作用），现在凡带 `display-scale` 的节点都改写，并把同节点的 `special-region-*-frame`（灵动岛、折痕，像素坐标）按 2/3 缩放。只改 `/chosen` 时 iOS 仍按 scale 3 把 932 像素当 310 点排版，主屏被放大裁切。
  - **[kernel/iokit.cpp](kernel/iokit.cpp)**：内屏的 `dispsec` 带 `canvas-width/height`（2007×2853），iOS 按它定内屏尺寸，同样按 2/3 改写；不改时内屏仍出 2007×2853 的帧、布局错乱。
  - **[app/src/dev/idroid/panel/PhoneDisplay.java](app/src/dev/idroid/panel/PhoneDisplay.java)**：`PhoneDisplay.of(home, …)`：根目录面板不是 iPhone 14 Plus（1170×2532）时按自身面板处理，只选 2×/3×（设置里隐藏「点数」项）；gpu-host 的 `--mode` 取两块屏中较大的（`largest()`，@2 时 1338×1902）。`tests/android/PhoneDisplayTest.java` 覆盖。
- **用法**：设置 →「画质」选 2×（或「自动」：省电模式下 2×），下次启动生效；`files/ikernel.args` 写 `--phone-display` / `932x1356@2` 亦可。
- **验证**（真机外屏，`--log frames`，打开「设置」+ 返回桌面 3 轮，`tools/panel.py` 注入点击，系统负载与温度相近时各测两次）：

  | 画质 | 忙碌时帧率 | 最长一帧 |
  | --- | --- | --- |
  | 3×（1398×2034） | 46.9 / 49.7 fps | 58 / 39 ms |
  | 2×（932×1356） | 67.9 / 72.3 fps | 26 / 29 ms |

  主屏、状态栏、小组件、灵动岛位置正常，触摸命中正确；App 端在 scale 变化时自动清 MobileGestalt 缓存，切换后直接正确。内屏用 `tools/panel.py fold flat` 模拟展开：出 1338×1902 的帧，横屏主屏与控制中心正常（真机展开尚未实测；左侧小组件列刚展开时只有标签，待确认是否只是首次重新渲染）。第三章第 4 条的 2624×3840 离屏在 @2 下按像素同比缩到约 4/9。

- **更正（2026-12-16）：内屏不再缩到 @2**。内屏 1338×1902@2 时，UIKit 的 `_UIScreenTypeForScreen` 在已知屏幕表里找不到它（精确匹配要求像素与 scale 都一致，退而求其次的匹配也要求 scale 相同，iPhone 条目都是 3），屏幕类型为未知：状态栏按普通手机排在折痕右侧、主屏翻页与 App 内滑动全部失效、点按落到控制中心。现在 2× 只作用于外屏：**[kernel/iokit.cpp](kernel/iokit.cpp)** `panel_at()` 不再缩放内屏，注册表只改写 `/chosen` 与 `/product/display0`（`display1` 与 `dispsec` 的 canvas 保持原样）；**[PhoneDisplay.java](app/src/dev/idroid/panel/PhoneDisplay.java)** 内屏尺寸保持 2007×2853（gpu-host `--mode` 随之）。真机验证：2× 展开开机后内屏状态栏为侧边样式，主屏翻页、点开「天气」正常。代价是内屏没有 2× 的性能收益。
- **更正（2026-12-16，续）：折叠屏外屏也不再缩到 @2**。外屏 932×1356@2 同样是 UIKit 不认识的屏幕：时间落在屏幕正上方压住图标（上游 #1555 记的“2× 状态栏不显示时间”），SpringBoard 把触摸转了 90°（内核收到的归一化坐标正确，左滑却被当成从顶部下拉，打开控制中心）。**[PhoneDisplay.java](app/src/dev/idroid/panel/PhoneDisplay.java)** `of()` 对有内屏的根（iPhone19,4）一律按 3× 处理，设置页隐藏“渲染质量”一行；手动 `--phone-display 932x1356@2` 仍可用于实验。真机验证（偏好仍为 2×）：折叠状态外屏时间在右上角，左右翻页、点开「设置」正常。

### 15. 2026-12-16：气压计、距离、环境光 HID 服务（AOP 环境传感器）
- **[tools/fwprep/registry.go](tools/fwprep/registry.go)**：按 DeviceTree `aop/iop-aop-nub` 的 usage 新增 `pressure`（page 0x14 / usage 0x31）、`prox`（0xFF00 / 0x08）、`als`（无 usage，用 Apple vendor 0xFF00 / 0x04）三个 `IOHIDEventService`；`registryVersion` 7 → 8（iPad 2 → 3）。
- **[kernel/iokit.cpp](kernel/iokit.cpp)**：类型 31（气压，kPa 16.16）、14（距离）、12（环境光，lux/色温为 double）事件，布局与固件 `IOHIDEventCreate*` 逐字节一致（**[tests/guest/hidenv.c](tests/guest/hidenv.c)**）；`ReportInterval` 照旧开关宿主传感器。
- **[kernel/hostlink.h](kernel/hostlink.h)** / **[MotionSensors.java](app/src/dev/idroid/panel/MotionSensors.java)**：`IDSR`/`IDSN` 新增 6 气压（Android hPa → kPa）、7 距离（近 = 1，走输入队列不丢）、8 环境光（lux）。
- **验证**：iOS 内 HID 客户端订阅后收到环境光 56.3 lux、距离 0、气压 102.66 kPa（≈ 1026.6 hPa），随真机传感器变化。
- **未打通（见第三章第 5 条）**：iPhone19,4 的 locationd / 自动亮度 / 距离检测不读这些 HID 服务。

### 16. 2026-12-26：显示缓冲跟随当前面板；大内存手机不再过早清理扩展
- **显示缓冲**：
  - **起因**：gpu-host 的窗口始终是较大的内屏尺寸 2007×2853。外屏的 1398×2034 先被放大画进去，再由系统合成器缩到 1168×1712，缩放了两次。
  - **修复**：**[gpu/host/gpu-host.cpp](gpu/host/gpu-host.cpp)** 新增 `--other-mode`，每次呈现前按 surface 的行数与行字节数判断是哪块面板；**[gpu/host/display_out.hpp](gpu/host/display_out.hpp)** `fit()` 在链路不断开的情况下换成同尺寸的图像队列；**[app/jni/display.c](app/jni/display.c)** 收到新尺寸的缓冲时释放旧尺寸的。只对双面板 iPhone 生效（**[PhoneDisplay.java](app/src/dev/idroid/panel/PhoneDisplay.java)** `hostModes()`）。
  - **验证**（先只向 iOS 注入折叠角度，Android 仍为展开）：反复切换近 20 次无失败，每次 3–34 ms；外屏时 App 持有的画面缓冲由 10×22.4 MB 变为 10×11.2 MB；内屏滑动约 110 fps、0 丢帧。真机合上、展开两轮：4 次切换 4–20 ms、无失败，用户确认外屏画面正常。
- **jetsam**：
  - **起因**：`shed_budget()` 按整机 swap 用量收紧扩展上限，而 HyperOS 的其他应用常年占 7 GB 左右，于是可用内存还有 3.2–3.6 GB 时，每次开机都清掉 16 个小组件/海报扩展（含壁纸的 `MercuryPosterExtension`），并让 iOS 一直处于内存警告。
  - **修复**：**[kernel/proc.cpp](kernel/proc.cpp)** 可用内存不少于 2.5 GB 时视为充足，只在扩展超过 48 个时清理，报给 iOS 的等级不低于 25；真要清理时小组件先于海报/壁纸。低于 2.5 GB 时的阈值不变。
  - **验证**：`locktest` 通过；重启 iDroid 后约 7 分钟清理 0 次（此前开机即 16 次）。

### 17. 2026-12-26：合并上游 main（ae40c0d2）；动态渲染耗尽 gpu-host 的内存映射
- **合并**：上游 319 个提交。传感器编号沿用上游的 8 = 定位，距离改为 14、气压计改为 15；jetsam 采用上游的 swap/闲置回收策略，内存充足（≥ 2.5 GB）时仍不因 swap 清理小组件和守护进程。
- **gpu-host 崩溃**：
  - **起因**：上游允许没有 attachment feedback loop 的设备使用 tile image 读取，本机因此从 render pass 对象改走动态渲染。本机驱动（r56p0）会留住 `vkCmdBeginRendering` 分配的 72 KiB 内存块：开关两次相机后达 1.8 万块；一次运行中 gpu-host 在 100 秒后因映射数用尽（`mmap` ENOMEM）退出，画面全黑。
  - **修复**：`gpu/patches/metal2vulkan` 新增一行 `DriverBug::TileImageColorRead`，只匹配这个驱动构建，退回 render pass 对象。独立的小程序未能复现，触发条件仍不清楚。
  - **验证**：同样操作后为 409 块；滑动 96 fps（合并前 94），开关 App 62 fps（合并前 67），各测一次。
- **注意**：上游另有一行针对同一驱动构建关闭 AFBC 压缩（`OptimalColorAfbc`，为 macOS 窗口的黑条），本机同样生效。

## 三、现存问题清单（Known / Open Issues）

### 1. 小米 18 Fold 展开态内屏（`1878×2670`）与动态折叠切换（已实现基础双屏 + 实时铰链，持续调优中）
- **现状**：已完成 `disp0`/`dispsec` 双屏切换、触摸屏旋转映射、以及基于 `Sensor.TYPE_HINGE_ANGLE` 的连续铰链角与 `Device Pose` HID 上报；展开后内屏过渡性能问题见第 4 条。

### 2. `tests/guest/bootfixes` 在本机失败
- 未改动的 `9d15185` 上同样失败，尚未排查。

### 3. 启用小组件后的零星崩溃（低优先级）
- 每次开机 `WorldClockWidget` 崩溃约 3 次后停止；未见持续重启，桌面小组件照常显示。`PassbookWidgetsExtension` / `ScreenTimeWidgetExtension` 会被系统以 signal 9 结束。
- `chronod` 每次开机崩溃 1 次：已修复（2026-12-23）。QuartzCore `query_displays()` 在显示服务就绪前只重试 5 秒就 `abort`；上游 #1964 把期限放宽到 40 秒，但只覆盖 iPhone14,7 / iPad 的缓存，现在 `codePatchesX1` 也补上。

### 4. 展开横屏时打开 App 仍卡（GPU 负载）
- iOS 横屏铺满展开内屏时，过渡期间 `backboardd` 每秒约 1800 个 render pass、600–800 ms GPU 时间，打开 App 15–28 fps、返回桌面约 45 fps。
- **2026-12-14 `--trace-draws` 分析**（竖屏，打开「设置」+ 返回桌面两轮，445 个命令缓冲共 1765 ms GPU）：
  - **主要开销**：78% 的 GPU 时间（1384 ms）在含 2624×3840 离屏纹理的帧里。这张纹理约 1000 万像素，是屏幕的 3.5 倍；这类帧平均每帧附件面积 57 Mpx，其余帧仅 5 Mpx。
  - **离屏内容**：是正在打开/关闭的 App。Core Animation 把它画在离屏中间（偏移 588,882），整幅 Clear+Store（scissor 2575×3799），再做毛玻璃模糊、合成到屏幕。
  - **耗时规律**：拟合约 0.057 ms/Mpx + 0.16–0.19 ms/pass，耗时随像素面积走。
  - **大纹理的创建参数**：`B8G8R8A8_UNORM`，usage `0x97`（transfer/sampled/colour/input attachment），flags `MUTABLE_FORMAT`（2 个视图格式），无 `STORAGE`。`MUTABLE_FORMAT` 是否关掉了 Mali 的 AFBC 压缩，尚未确认。
- **已排除**：
  - **现象**：`metal2vulkan` 的 `ops()` 把所有 `DontCare` store 都转成 `STORE`，因为一个 Metal 编码器可能被拆成多段 Vulkan rendering，而 store op 在 rendering 开始时就定了；memoryless 附件（RGBA16F + R32F，12 B/px）因此每个 pass 都写回内存。
  - **#1067 不生效**：上游 #1067 把它们标成 transient，但 Core Animation 给这些附件带了 `ShaderRead`，补丁的 `!plan.read` 条件把它们排除了。
  - **实验**：强制 memoryless 的 `DontCare` 用 `DONT_CARE`，GPU 时间只降 11%（1765 → 1564 ms），画面正常。
  - **结论**：编码器被拆分时有丢内容的风险，未采用。
- **离屏尺寸的来源，内屏已优化（2026-12-26）**：
  - **来源**：打开/关闭 App 的变形动画 `SBSwitcherGenieEffectView`。它的图层带 `CAMeshTransform`，只要网格有一部分可见，`CA::Render::MeshTransform::unapply_rect` 就要求画出整个图层；`-[SBSwitcherGenieAttributes meshContainerOutset]` 又在 App 四周加了 392×588 pt（每边 196/294 pt = 588/882 px）的透明边。内屏 2853×2007 因此变成 4029×3771，取整到 64 后是 4032×3776，62% 是空白。
  - **内屏为什么也有**：iOS 只打算给外屏加这圈边，内屏为 0；但它用 `__sb__mainScreenReferenceBounds` 判断是不是外屏，这个值只在 SpringBoard 启动时取一次，在这里总是外屏的 466×678。真机上是否也这样没有核对。
  - **修复**：缓存补丁（`codePatchesX1`，`phone-11-islands-8`）改用当前窗口的尺寸判断。内屏留 8×8 pt 而不是 0：完全没有透明边时，App 倾斜的侧边会出现锯齿。离屏现在是 2878×2032（竖屏 2032×2878）。
  - **效果**（内屏横屏，「设置」，改前 18 次、改后 12 次）：每次打开的 GPU 工作量 404 → 342 M 周期（-15%），返回 504 → 468（-7%）；超过 8.3 ms 的 GPU 任务，打开 28.8 → 22.7 个，返回 15.6 → 10.8 个；单个任务的像素峰值 201 → 98 Mpx。打开时间隔超过 12.5 ms 的帧约 20 → 16 个，各次之间波动大，**掉帧减少但没有消除**。
  - **没有动外屏**：外屏仍是 2624×3840，那是 iOS 自己的选择；合上手机试过，打开和关闭 App 正常。
- **后续方向**：
  1. 打开过程中 App 的实时内容（多出约 130 次绘制和毛玻璃）让同一张离屏被反复载入、写回约 5 次，是剩下的主要开销；
  2. 只对确定不会被拆分的编码器安全地用 `DONT_CARE` store，上限约 11%。

### 5. CMAltimeter、自动亮度、`UIDevice` 距离检测仍不可用（AOP2 端点）
- iPhone19,4 的 locationd 经 AOP2 的 AFK 端点取运动/气压数据：开机时反复 `IOKit match AFKEndpointInterface IONameMatch com.apple.aop2.motion-com.apple.aop2.motion.ap.client-fwd -> 0`，`[Altimeter] Device presence error: 1`，`CMAltimeter` 的回调从不触发；backboardd 也没有为第二章第 15 条的距离、环境光服务设 `ReportInterval`。
- HID 通道已就绪（直接订阅可收到数据），要让系统功能用上需要模拟 AOP2 `com.apple.aop2.motion` 端点，或查明 backboardd / CoreBrightness 在 V68 上的环境光与距离来源。
