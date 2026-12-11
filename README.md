# Diffusion

Simple delay and reverb VST3 for Windows x64, built with C++20 and iPlug2. Run the effects in either order or in parallel.

The delay supports milliseconds or tempo sync, Repitch, Fade, Jump, Ping-Pong and stereo width. The reverb has Diffuse, Room, Hall and Shimmer modes.

This repository is for source transparency. Maintenance is limited.

## Build

Use Visual Studio Build Tools 2026 with Desktop development with C++, MSVC x64/x86, C++ CMake tools for Windows and a Windows SDK. The build was tested with SDK 10.0.26100.0. Use Git 2.49 or newer. [Visual Studio downloads](https://visualstudio.microsoft.com/downloads/)

Run these commands once in PowerShell from the repository root to download the pinned sources.

```powershell
New-Item -ItemType Directory -Force .deps | Out-Null
git clone --depth 1 --revision 7e8c8b90e7cc4f28aa7bf525703ee905760f93f0 https://github.com/iPlug2/iPlug2.git .deps/iPlug2

$sdk = '.deps/iPlug2/Dependencies/IPlug/VST3_SDK'
git clone --depth 1 --revision fcf9da0bd27a16f7f03773a3a39822f28f5c8477 https://github.com/steinbergmedia/vst3_base.git "$sdk/base"
git clone --depth 1 --revision 4f547e8e102b47de4a8b8aaf343c73b700786372 https://github.com/steinbergmedia/vst3_pluginterfaces.git "$sdk/pluginterfaces"
git clone --depth 1 --revision 586dc5e6c8012c3e4b01c79389375cbe96bdb1da https://github.com/steinbergmedia/vst3_public_sdk.git "$sdk/public.sdk"

$font = '.deps/ibm-plex-sans'
$plex = 'https://raw.githubusercontent.com/IBM/plex/bf260093582f04622aacc1e9f9ca604d7ccd0c42'
New-Item -ItemType Directory -Force $font | Out-Null
curl.exe --fail --location --output "$font/IBMPlexSans-Regular.ttf" "$plex/packages/plex-sans/fonts/complete/ttf/IBMPlexSans-Regular.ttf"
curl.exe --fail --location --output "$font/LICENSE.txt" "$plex/LICENSE.txt"
```

Build the Release plugin and copy the complete bundle to `test-plugins`.

```powershell
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$cmake = & $vswhere -latest -products '*' -version '[18.0,19.0)' -find 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' | Select-Object -First 1
if (-not $cmake) { throw 'Visual Studio 2026 CMake was not found.' }

& $cmake -S . -B build/release -G 'Visual Studio 18 2026' -A x64
if ($LASTEXITCODE -ne 0) { throw 'Configure failed.' }
& $cmake --build build/release --config Release --target Diffusion-vst3 --parallel
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }
& $cmake -E copy_directory build/release/out/Diffusion.vst3 test-plugins/Diffusion.vst3
if ($LASTEXITCODE -ne 0) { throw 'Could not copy the VST3 bundle. Check whether it is open in the host.' }
```

## Use

Add `test-plugins` to the VST3 search paths in your host and rescan for Diffusion. In Waveform Free, add the folder under Settings, File Locations, VST3 Plugins, then scan under Settings, Plugins. If the host uses standard folders, copy the complete `Diffusion.vst3` folder to `%LOCALAPPDATA%\Programs\Common\VST3`. Save and quit the host before replacing a loaded build. [VST3 plug-in locations](https://steinbergmedia.github.io/vst3_dev_portal/pages/Technical%2BDocumentation/Locations%2BFormat/Plugin%2BLocations.html)

For a quick check, put `clicks-48k.wav` on a track and add a fresh instance. At the default settings, each click is followed by one echo 250 ms later. The plugin works offline after building. [Click file](test-audio/clicks-48k.wav)

## Tests

Run from the same PowerShell session after configuring the build.

```powershell
& $cmake --build build/release --config Release --target DelayModes ReverbModes --parallel
& (Join-Path (Split-Path $cmake) 'ctest.exe') --test-dir build/release -C Release --output-on-failure
```

## Dependencies

The build uses iPlug2, the VST3 SDK and IBM Plex Sans. The bundle's `Contents/Resources` folder includes their notices and the renderer notices. [iPlug2 license](https://github.com/iPlug2/iPlug2/blob/7e8c8b90e7cc4f28aa7bf525703ee905760f93f0/LICENSE.txt) [VST3 SDK license](https://github.com/steinbergmedia/vst3_public_sdk/blob/586dc5e6c8012c3e4b01c79389375cbe96bdb1da/LICENSE.txt) [IBM Plex Sans license](https://github.com/IBM/plex/blob/bf260093582f04622aacc1e9f9ca604d7ccd0c42/LICENSE.txt)
