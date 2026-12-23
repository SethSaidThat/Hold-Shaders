# Windows NG 1.1.2

Windows NG by Ckw25 is based on [Seamless Skyrim by OneManMonkeySquad](https://github.com/OneManMonkeySquad/SeamlessSkyrim/tree/bc5fa6865874480fcf64e0df714e66841369ba89). See COPYING and Notices for the license and credits. Installation and runtime versions are in Readme.txt.

WindowsNG.dll selects a rendering path at SKSE DataLoaded. The standalone renderer manages nearby window scenes. With Open World 0.15.0 (default bMerge=1 or legacy bMerge=0), Windows NG borrows attached scenes for the current frame. Open World retains responsibility for streaming, actors and physics. A single survey supplies both modes.

## Build

Use an x64 Visual Studio 2022 developer shell with MSVC 14.44, Windows SDK 10.0.26100, Ninja, CMake 3.25 or newer and vcpkg. Keep the checkout path short. Run these PowerShell commands from the directory containing this README with VCPKG_ROOT set. A preinstalled x64-windows-static-md dependency directory can replace the vcpkg install step. The pinned CommonLibVR revision is 786b514953853a9a75bd8fe990d1e6b977d7809d. The CMake files in Live describe a standalone build with automatic game deployment disabled.

~~~powershell
$root = (Get-Location).Path
$packages = "$root/out/packages"
& "$env:VCPKG_ROOT/vcpkg.exe" install "--x-manifest-root=$root/Live" "--x-install-root=$packages" --triplet=x64-windows-static-md
cmake -S Live -B out/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSEAMLESS_LOCAL_RELEASE=ON -DCOMMONLIB_ENABLE_IPO=OFF -DCOMMONLIB_PREBUILT=OFF -DSKYRIM_PLUGINS_DIR= -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL "-DCMAKE_PREFIX_PATH=$packages/x64-windows-static-md" "-DFETCHCONTENT_SOURCE_DIR_HDE64=$root/Live/extern/CommonLibSSE-NG/extern/hde64"
cmake --build out/build --target WindowsNG --parallel 2
~~~

## Packaging

Run Python 3.10 or newer from this directory. The archive validates the SKSE version, window placements, exposure maps and merged table order. The Generated tables are sufficient to package the DLL without a game installation.

~~~powershell
python -m pip install pefile
python -B Package.py out/build/WindowsNG.dll out/files
~~~

The patch format and example files are in Patcher. The index files under Generated/Order preserve the tested order when the original base and expansion tables are combined.
