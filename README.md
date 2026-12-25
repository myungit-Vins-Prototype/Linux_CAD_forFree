# ForgeCAD — Parametric 3D CAD for Linux, macOS and Windows

English · [Leggi in italiano](README.it.md)

[![CI Linux / macOS](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/workflows/ci.yml/badge.svg)](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/workflows/ci.yml)

ForgeCAD is a free, open-source parametric 3D CAD application with its own B-rep kernel. Build solids and surfaces from constrained sketches, edit the model history, generate meshes, and create technical drawings and renders. ForgeCAD supports STEP and IGES exchange and STL and OBJ export.

**[Download ForgeCAD 0.2.0 Alpha](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/releases/tag/v0.2.0-alpha)** · **[Wiki](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/wiki)** · [Report an issue](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/issues)

**Build** · [Linux](#installing-on-linux) · [macOS](#installing-on-macos) · [Windows](#building-on-windows)

[![A mouse model in ForgeCAD, with surfaces, its parametric storyboard, and the revision panel](docs/images/forgecad-3d.png)](docs/images/forgecad-3d.png)

ForgeCAD is under active development with the help of AI. The interface is in Italian.

## Requirements

| Component | Requirement |
|---|---|
| System | Linux with a graphical session, macOS or Windows x64 |
| Compiler | C++17, GCC or Clang (ClangCL on Windows), C++20 for bgfx; on macOS, Objective-C++ and AppKit are also required |
| CMake | 3.21 or newer |
| Qt | Qt 6 with Widgets, OpenGL, and OpenGLWidgets, including development files |
| Graphics | Drivers and a desktop OpenGL 3.3 Core context |
| OpenCASCADE / OCCT | Optional: only to build `forgekernel_tests`, which compares the kernel with OCCT; not needed for the application |
| CUDA | Optional, for tessellation on NVIDIA GPUs |

The application and the custom kernel never use OpenCASCADE: the `forgecad` executable does not link it and OCCT is not distributed with ForgeCAD. It serves only as an independent reference in the kernel comparison tests (`kernel/occt_tests`). If OCCT is not installed, CMake skips those tests with a warning; to exclude them explicitly, configure with `-DFORGECAD_BUILD_OCCT_TESTS=OFF`.

The instructions below describe building from source. Use a fresh build directory on each machine, avoiding CMake caches and binaries from another system.

## Getting the source

On GitHub, choose **Code → Download ZIP** and extract the project, or clone the repository. The commands below create a local directory named `Linux_CAD_forFree`:

```sh
git clone https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree.git Linux_CAD_forFree
cd Linux_CAD_forFree
```

## Installing on Linux

<details>
<summary>Ubuntu, Debian and Arch Linux</summary>

### 1. Dependencies

**Ubuntu / Debian**, with Qt 6 available in the package repositories:

```sh
sudo apt update
sudo apt install build-essential cmake git qt6-base-dev libqt6opengl6-dev zlib1g-dev libzstd-dev \
  libgl1-mesa-dev libwayland-dev libegl-dev libvulkan-dev
# Optional, only for the OCCT comparison tests (forgekernel_tests):
sudo apt install libocct-foundation-dev libocct-modeling-data-dev \
  libocct-modeling-algorithms-dev libocct-data-exchange-dev \
  libocct-visualization-dev
```

On Ubuntu, some packages are in the **Universe** repository. On Wayland, also install `qt6-wayland` if it is available for your distribution.

**Arch Linux / pacman-compatible distributions:**

```sh
sudo pacman -S --needed base-devel cmake git qt6-base mesa zlib zstd
# Optional, only for the OCCT comparison tests:
sudo pacman -S --needed opencascade
```

On Wayland, also install `qt6-wayland`. For other distributions, install the equivalent C++ compiler, CMake, Qt 6, OpenGL, zlib, and Zstandard packages with their development files (OCCT only for the comparison tests). zlib supports incremental document decompression with memory limits.

References: [Qt/OpenGL on Ubuntu](https://packages.ubuntu.com/jammy/libqt6opengl6-dev), [OCCT on Ubuntu](https://packages.ubuntu.com/search?keywords=libocct-data-exchange-dev&suite=noble), [Qt on Arch](https://archlinux.org/packages/extra/x86_64/qt6-base/), and [OCCT on Arch](https://archlinux.org/packages/extra/x86_64/opencascade/).

### 2. Build and run

From the source directory:

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --target forgecad --parallel 2
./build-linux/forgecad
```

`--parallel 2` limits memory use; increase the number on machines with sufficient resources.

</details>

<details>
<summary>Vulkan, bgfx and desktop integration</summary>

#### bgfx and Vulkan on Linux

In addition to the base dependencies, install a C++20 compiler, the GPU’s
Vulkan driver, and the development files for Vulkan, EGL and OpenGL.
Install the Qt platform plugin and the dependencies for Wayland or X11.

Extract the **bgfx.cmake v1.173.9671-623** Linux SDK for your architecture,
with Vulkan enabled and `bin/shaderc` available. bgfx owns the Vulkan
device. Qt composes the rendered frame in its widgets after texture
readback. [bgfx.cmake release](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).

From the ForgeCAD source directory, set the paths to the SDK and Qt.
Omit `CMAKE_PREFIX_PATH` if CMake already finds Qt.

```sh
BGFX_SDK="/path/to/extracted/bgfx-sdk"
QT_PREFIX="/path/to/qt"

cmake -S . -B build-linux-vulkan -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" -DFORGECAD_ENABLE_BGFX=ON \
  -Dbgfx_DIR="$BGFX_SDK/lib/cmake/bgfx"
cmake --build build-linux-vulkan --target forgecad --parallel 2
```

Launch `./build-linux-vulkan/forgecad` and look for **bgfx Vulkan** in the
status bar. Automatic startup requires a working NVIDIA Vulkan adapter.
On hybrid machines, ForgeCAD respects Vulkan driver choices already set in
the environment. The desktop integration can use `build-linux-vulkan/forgecad`.

Use the command for your session to request Vulkan explicitly. On a
Wayland desktop, `xcb` runs through XWayland.

```sh
QT_QPA_PLATFORM=wayland FORGECAD_RENDERER=bgfx-vulkan ./build-linux-vulkan/forgecad
QT_QPA_PLATFORM=xcb FORGECAD_RENDERER=bgfx-vulkan ./build-linux-vulkan/forgecad
```

To test the backend directly, run the following command in a graphical
session. It prints the backend and GPU on success. You can also set
`QT_QPA_PLATFORM=xcb` to test X11/XWayland. The probe uses your current
driver environment. To start the full application with the fallback,
use `FORGECAD_RENDERER=opengl ./build-linux-vulkan/forgecad`.

```sh
./build-linux-vulkan/forgecad --probe-bgfx-renderer bgfx-vulkan
```

### 3. Desktop integration or system installation

The included script adds a menu entry, icons, and ForgeCAD `.prt` document associations for the current user, without root privileges:

```sh
sh packaging/linux/install-desktop-integration.sh "$PWD/build-linux/forgecad"
```

The shortcut points to the compiled binary: after moving the directory, run the integration again with the new path. The `xdg-mime`, `update-mime-database`, and `update-desktop-database` utilities update associations; install the corresponding distribution packages if needed.

Alternatively, install the binary and desktop integration system-wide:

```sh
sudo cmake --install build-linux --prefix /usr/local
forgecad
```

To uninstall the current user's desktop integration:

```sh
sh packaging/linux/uninstall-desktop-integration.sh
```

To uninstall the system installation using the prefix above:

```sh
sudo sh packaging/linux/uninstall-desktop-integration.sh --system /usr/local
```

Additional details are in [packaging/linux/README.md](packaging/linux/README.md) (in Italian).

</details>

## Installing on macOS

<details>
<summary>Xcode and Homebrew</summary>

### 1. Tools and dependencies

Install Apple's command-line tools:

```sh
xcode-select --install
```

Install [Homebrew](https://brew.sh/) following its official instructions, then run:

```sh
brew install cmake qt zstd
# Optional, only for the OCCT comparison tests:
brew install opencascade
```

The official formulas are [Qt](https://formulae.brew.sh/formula/qt) and [OpenCASCADE](https://formulae.brew.sh/formula/opencascade). Use a compiler and libraries with the same architecture: arm64 on Apple Silicon or x86_64 on Intel.

CMake also requires zlib, which is provided by the SDK installed with the Xcode Command Line Tools.

### 2. Build and run

From the source directory:

```sh
cmake -S . -B build-macos \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix zstd)"
cmake --build build-macos --target forgecad --parallel 2
./build-macos/forgecad
```

Keep the Homebrew libraries installed to run the executable from Terminal.

If you installed OpenCASCADE for the comparison tests, you can append its
Homebrew prefix to `CMAKE_PREFIX_PATH` or set `OpenCASCADE_DIR`.

</details>

<details>
<summary>Metal and bgfx</summary>

#### bgfx and Metal on macOS

Use a C++20-capable Apple Clang and Qt 6. Extract the
**bgfx.cmake v1.173.9671-623** macOS SDK
matching the architecture of Qt, the compiler and your Homebrew libraries.
Use the upstream SDK directly for Metal. ForgeCAD copies `shaderc` into
the build directory, makes the copy executable and embeds the compiled Metal
shaders. [bgfx.cmake release](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).

From the source directory, set `BGFX_SDK` to the extracted SDK directory
containing `lib/cmake/bgfx` and `bin/shaderc`.

```sh
BGFX_SDK="/path/to/extracted/bgfx-sdk"

cmake -S . -B build-macos-metal -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix zstd)" \
  -DFORGECAD_ENABLE_BGFX=ON -Dbgfx_DIR="$BGFX_SDK/lib/cmake/bgfx"
cmake --build build-macos-metal --target forgecad --parallel 2
./build-macos-metal/forgecad
```

Look for **bgfx Metal** in the status bar. Use the probe to confirm that the
backend can render a frame. Set `FORGECAD_RENDERER=bgfx-metal` for an
explicit request or `FORGECAD_RENDERER=opengl` for the OpenGL fallback.

```sh
./build-macos-metal/forgecad --probe-bgfx-renderer bgfx-metal
```

If a Dock shortcut points to an existing `MacOsCad.app`, it launches the
executable inside that bundle. Open the new build from the terminal to
test it before updating the copy in the bundle. Keep the Qt and optional
OIDN runtime libraries available on that Mac.
[Apple Silicon and Dock tests](docs/viewport-performance.md#avvio-di-macoscad-dal-dock).

</details>

## Building on Windows

<details>
<summary>Build for x64 with PowerShell and ClangCL</summary>

These commands build the base configuration without CUDA. To reproduce the CUDA and OIDN packages, see the [packaging workflow](.github/workflows/packages.yml) and [pinned SDKs](.github/package_sdks.py).

Install Visual Studio 2022 with **Desktop development with C++**, Windows SDK, C++ Clang tools for Windows and MSBuild support for LLVM (ClangCL). Install CMake 3.21 or later, Qt 6.8.3 **MSVC 2022 x64** and [vcpkg](https://github.com/microsoft/vcpkg). Run `bootstrap-vcpkg.bat` in the vcpkg folder first.

Open PowerShell in the ForgeCAD source directory. Adjust the first two paths. These commands download and verify the bgfx SDK and build the x64 application with Direct3D 11 and OpenGL.

```powershell
$qt = 'C:\Qt\6.8.3\msvc2022_64'
$vcpkg = 'C:\src\vcpkg'
$env:Path = "$qt\bin;$vcpkg\installed\x64-windows\bin;$env:Path"
& "$vcpkg\vcpkg.exe" install zlib:x64-windows zstd:x64-windows
$version = 'v1.173.9671-623'
$url = "https://github.com/bkaradzic/bgfx.cmake/releases/download/$version"
New-Item -ItemType Directory -Force build-windows | Out-Null
Invoke-WebRequest "$url/bgfx.cmake.binary.windows.$version.tar.gz" -OutFile build-windows\sdk.tar.gz
if ((Get-FileHash build-windows\sdk.tar.gz).Hash -ne '1ea6fe848be2abb10f67b1010b54e5e05c57d20328902be676233af2acd960a5') {
    throw 'bgfx SHA-256'
}
tar -xzf build-windows\sdk.tar.gz -C build-windows
cmake -S . -B build-windows -G "Visual Studio 17 2022" -A x64 -T ClangCL `
  "-DCMAKE_TOOLCHAIN_FILE=$vcpkg/scripts/buildsystems/vcpkg.cmake" `
  "-DCMAKE_PREFIX_PATH=$qt" "-Dbgfx_DIR=$PWD/build-windows/bgfx.cmake/lib/cmake/bgfx" `
  -DFORGECAD_ENABLE_BGFX=ON -DFORGECAD_ENABLE_CUDA=OFF -DFORGECAD_BUILD_OCCT_TESTS=OFF
cmake --build build-windows --config Release --target forgecad --parallel 3
.\build-windows\Release\forgecad.exe
```

For OpenGL, run `$env:FORGECAD_RENDERER = 'opengl'` before restarting. The changes to `Path` apply to this shell session. To run outside PowerShell, use `windeployqt --release build-windows\Release\forgecad.exe` and check that the zlib and zstd DLLs are next to the executable.

</details>

## Viewport backends

With `-DFORGECAD_ENABLE_BGFX=AUTO` (the default), CMake enables bgfx when it
finds SDK version **1.173.9671**, its shader compiler **shaderc**, and the
required Qt modules. `ON` requires those dependencies and `OFF` builds
without bgfx. [Linux build](#bgfx-and-vulkan-on-linux) · [macOS build](#bgfx-and-metal-on-macos).

### Installing Open Image Denoise

Install or extract an **Open Image Denoise 2.x SDK** for the target system
and architecture. During the bgfx build, CMake looks for OIDN automatically.
If the SDK is outside the standard search paths, add
`-DOpenImageDenoise_DIR="/path/to/directory/containing/OpenImageDenoiseConfig.cmake"`
to the platform’s CMake configure command and rebuild the `forgecad` target.
[OIDN SDK releases](https://github.com/RenderKit/oidn/releases).

Check for `Open Image Denoise: enabled for the bgfx final render` in CMake’s
output. Keep the SDK runtime libraries available when running a build linked
to shared OIDN libraries. Without the SDK, or with
`-DFORGECAD_ENABLE_OIDN=OFF`, **bgfx (GPU)** remains available.
[Licenses and distribution notes](LICENSES/README.md#open-image-denoise).

## Optional CUDA support

On Linux, CMake automatically searches for a CUDA compiler and also checks `/opt/cuda/bin/nvcc`. If found, CUDA support is compiled; otherwise, the CPU path is used.

A toolkit compatible with the C++ compiler, an NVIDIA driver, and a supported GPU are required. The option is under **Opzioni → Tassellazione con CUDA** (Options → CUDA tessellation). CUDA accelerates surface evaluation/tessellation without replacing all CPU geometry modeling.

On a machine without a CUDA compiler, the regular build commands automatically produce a CPU build. To explicitly build without CUDA even when the toolkit is installed, configure with `-DFORGECAD_ENABLE_CUDA=OFF`. The default is `ON`, which discovers the toolkit automatically; disabling CUDA in the interface only changes the runtime path. On macOS, the Metal backend remains available independently of CUDA.

## Limitations and license

Geometry operations and STEP/IGES exchange depend on the entities supported by the custom kernel; compatibility with every file or geometric configuration is not guaranteed. Installation instructions are based on the project configuration and do not certify operation on every Linux or macOS version.

The project is distributed under the **GNU General Public License v3 (GPLv3)**. The full text is in [LICENSE](LICENSE), identical to the copy on the `main` branch. Dependencies retain their respective licenses. OpenCASCADE Technology (OCCT), used only by the kernel comparison tests and not linked to or distributed with the application, is licensed under the GNU LGPL 2.1 with the Open CASCADE Exception.

The viewport and path tracer use **bgfx (BSD-2-Clause)**. The optional final-render
filter uses **Intel Open Image Denoise (Apache-2.0)**. See the upstream license
texts and the notices to include when distributing binaries.
[bgfx license](LICENSES/README.md#bgfx) · [OIDN license](LICENSES/README.md#open-image-denoise).
