# Known issues

Read this before reporting. Please don't open a new issue for what is listed here; if you have
something new about one, add it with your logs to the issue named.

## First boot stuck (v0.1)

On v0.1, a boot that stays on the Apple logo or "Starting iOS for the first time" has three known
causes, all fixed in [v0.2](https://github.com/tiann/iDroid/releases/tag/v0.2):

- on Adreno GPUs, backboardd aborted with `Metal failed to build render pipeline` (`luma_boost_lph`,
  which needs `VK_EXT_attachment_feedback_loop_layout`): #2;
- the first boot of a new system waited for a daemon v0.1 had removed: #43;
- iconservicesagent crashed, so the Home Screen had no icons: #6.

**Uninstall v0.1 first**, then install the latest release and let it download and prepare the
firmware again: a system v0.1 prepared does not get the fixes.

## How long it takes

On the test phone (Adreno 840), preparing the firmware takes about two minutes after the download,
and the first boot reaches the Home Screen in about 40 seconds; later boots take under a minute. A
first boot still short of the Home Screen after several minutes is stuck, not loading: report it
with the logs.

## What a device needs

The first-run guide checks these; a device with a red item cannot run iDroid for now, and needs
no issue.

| Requirement | Notes |
| --- | --- |
| LSE atomics | Older cores such as Cortex-A73/A53 (the Snapdragon 685's) lack them and **will not be supported**: iOS has about a million of these instructions, and doing them in software would make it too slow (#17). |
| Linux 5.13 or later (5.10 where the processor has no PAuth) | Only a system update from the maker can bring a newer kernel; an app cannot (#33). |
| 8 GB of memory | |
| 50 GB of free storage | |

Processors without `paca`/`pacg` (such as the Dimensity 9500): #68 removed that requirement, and
it ships in the next release after v0.2 (#20).

## GPU

| GPU | State |
| --- | --- |
| Adreno | Mostly supported: the test phone has an Adreno 840, and the first-boot problem on the 750, 825, 829 and 830 is fixed in v0.2. Some models fail the GPU check (the Snapdragon 7 Gen 4's, #61). |
| Mali | Not yet: iOS draws on the processor (it works, slowly). Tracked in #28 (draft: #64). |
| PowerVR | Not yet, as above. Tracked in #16. |

That is the case when the guide's "Graphics" item says the GPU cannot draw for iOS. To ask for a
GPU, give its tracking issue a 👍 or write in
[Discussions](https://github.com/tiann/iDroid/discussions/categories/ideas), rather than opening
an issue.

## The signing key

The project's signing key stays private: any APK signed with it installs as an update over the
official app. Sign your own builds with your own key and package name
([TRADEMARKS.md](TRADEMARKS.md)); the official app's logs need no rebuild (#57).

## How to report

Long-press iDroid's icon → **Settings** → **Share logs**, after the problem and before opening the
app again (each boot overwrites the log), and attach the ZIP file to a
[bug report](https://github.com/tiann/iDroid/issues/new/choose). A report without logs is closed
after a week.

## Xiaomi 18 Fold (XRing O3 / Mali-G2-Ultra-NX) & iPhone Duo (`iPhone19,4` / `24B91034`) port

This fork adapts iDroid to Xiaomi 18 Fold (HyperOS, XRing O3, Mali-G2-Ultra-NX MC16) and switches
the guest firmware to iPhone Duo (`iPhone19,4` / `V68AP` / iOS 27.2.1 `24B91034`, `arm64e_x1`).
Full porting notes and verification results are recorded in [PORTING-LOG.md](PORTING-LOG.md).

Current open issues on this branch:

- **Launching system apps shows `"<App>" Needs to Be Updated`**: tapping Settings (and likely other
  system apps) pops up `"Settings" Needs to Be Updated — The developer of this app needs to update
  it to work with this version of iOS`. Suspected mismatch between `hw.cpusubtype` /
  `OSKernelCPUSubtype` (`CPU_SUBTYPE_ARM64E_X1 = 12`) and `LaunchServices` architecture checks.
- **Alert dialog backdrop / blur missing**: system alert sheets render transparent without frosted
  glass blur behind the text; `gpu-host.log` also records Mali `Unsupported(HeapTexture)` refusals
  for `RGBA16Float` and `BGRA8Unorm` (and `CA_DISABLE_COMPUTE_BLUR=1` is currently active).
- **Boot-time CPU spike in `iconservicesagent`**: during initial Home Screen icon generation under
  `RB_DISABLE_GPU=1`, unpatched `arm64e_x1` `FEAT_CSSC` instructions trap via `SIGILL` into
  `kernel/isa_compat.cpp` (`stime ≈ 2× utime`). Idle CPU drops to 0% once icons finish caching.
- **Background `heard` log spam**: `HearingCore.framework/heard` produces ~88.8% of `logd` volume
  (~58 MB / 3 min) and is the #2 background CPU consumer.
- **Weather / Calendar widgets render blank white** on the Home Screen.
- **Unfolded inner screen (`1878×2670`) not yet wired**: currently fixed to the `1398×2034` outer
  display, with `display1`, `dispsec`, and `aop-smart-cover` pruned in `tools/fwprep/registry.go`
  so touch input works on the single emulated panel.
- **No default wallpaper**: `MercuryPosterExtension.appex` is pruned because `V68::Sky::frag` uses
  `ProgramScopeResource` (not yet implemented in `metal2vulkan`), leaving a solid black background.
