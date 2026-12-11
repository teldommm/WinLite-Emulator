<p align="center">
  <img src="logo.png" alt="WinLite" width="600">
</p>

# WinLite

WinLite is ludashi fork, runs Windows games and apps on ARM64 Android devices using Wine and Proton. Choose between x86_64 containers powered by Box86/Box64 and Arm64EC containers with FEXCore or optional WowBox64.

## Features

- **Vulkan graphics and frame generation.** The ludashi++ server feeds frames directly to the Vulkan renderer. LSFG Native offers 2×, 3×, 4× and adjustable target-FPS modes with four motion quality presets. Import your Lossless.dll from the row below Components in Settings, then enable LSFG Native in the in-game Graphics sidebar. Choose from FSR, SGSR, SGSR HQ and Lanczos 2 for upscaling, and set an FPS limit from the in-game sidebar.
- **In-game controls and monitoring.** Adjust rendering, display and input from the Compose sidebar, and check FPS, CPU and GPU load, memory usage and temperature in the HUD.
- **Touch and gamepad support.** The Dynamic Stick appears under your finger, with adjustable zone size and follow speed. WinLite also supports gamepad modes, haptics and relative mouse input.
- **Built-in Steam client.** Sign in with Steam Guard, sync your library, download games and access Steam Cloud, achievements and friends.
- **Save profiles and backups.** Keep saves in Android storage and use them across containers. Choose a dedicated or shared profile per shortcut, and back up saves manually or automatically on exit.
- **Configurable components.** Install Wine and Proton builds, GPU drivers, CPU translators, DXVK and VKD3D from the in-app catalog, with support for custom download mirrors.

## Installation

Requires an ARM64 device running Android 9 or later.

1. Download the latest APK from [Releases](https://github.com/teldommm/WinLite/releases).
2. Install and open WinLite, then wait for the initial setup to finish.
3. Create a container, select Wine or Proton, and add your game or app.

## Tips

- If a game fails to launch with the Vulkan renderer, try switching the surface format to **BGRA**.
- When using the system Vulkan driver on an Adreno GPU, select **RGBA** and enable **UBWC compression (Adreno)**.
- When using FEXCore, set `FEX_DISKCACHE=1` in the container’s environment variables to enable FEX’s disk cache.
- When using the system Vulkan driver, set `WRAPPER_PIPELINE_CACHE=1` in the container’s environment variables to enable the Vulkan pipeline cache.
- **DXVK 2.4.1** is the recommended version when using the system Vulkan driver.

## Building
JDK 17, Android SDK (compileSdk 35), NDK, Rust with the `aarch64-linux-android` target, `glslang-tools`, `ninja`, `zstd`. Exact steps are in `.github/workflows/build.yml`.

The build also packages the WinLite Direct XInput DLLs for x86, x64, and ARM64X. Their build script uses Rustup and downloads a pinned, checksum-verified llvm-mingw toolchain. Enable **Direct XInput** under **Input** in a container or shortcut.

```bash
chmod +x gradlew
./gradlew assembleRelease
```

## Credits

- **Project base:** [Winlator-Ludashi](https://github.com/StevenMXZ/Winlator-Ludashi) by StevenMXZ, built on [Winlator Bionic](https://github.com/Pipetto-crypto/winlator) and [Winlator](https://github.com/brunodev85/winlator). Thanks also to the [coffincolors fork](https://github.com/coffincolors/winlator).
- **Steam integration:** Winlator-Ludashi, [WinNative](https://github.com/WinNative-Emu/WinNative) and Goldberg Steam Emulator.
- **Direct XInput:** The original DLL implementation is copyright The412Banner and licensed GPL-3.0-or-later. WinLite adapts it to its controller slots and vibration. [Original source](https://github.com/The412Banner/Bannerlator/tree/0b57791a371ab679747a50c3d443a411c2b7ebe1/app/src/main/cpp/bannerin/xinput).
- **Rendering and audio:** LSFG Native from [Winlator-Ludashi](https://github.com/StevenMXZ/Winlator-Ludashi), with code from the Eden Emulator Project and lsfg-vk. SGSR by Qualcomm, [DirectAudio](https://github.com/The412Banner/directaudio) by The412Banner, and the Force SSBS approach by Sonicadvance1 and Wine MR 12262.
- **Runtime and graphics components:** [Wine](https://www.winehq.org/) · [Box86/Box64](https://github.com/ptitSeb) · [FEX-Emu](https://github.com/FEX-Emu/FEX) · [Mesa](https://www.mesa3d.org) · [DXVK](https://github.com/doitsujin/dxvk) · [VKD3D](https://gitlab.winehq.org/wine/vkd3d) · [D8VK](https://github.com/AlpyneDreams/d8vk) · [CNC DDraw](https://github.com/FunkyFr3sh/cnc-ddraw).

## License
See [LICENSE](LICENSE). The LSFG source files retain their upstream copyright and license notices.
