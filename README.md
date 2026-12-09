# Diffusion

Diffusion 0.4.0 is a work-in-progress C++20 delay and reverb VST3 for Windows x64. It has separate Delay and Reverb sections, three routes, one global dry/wet blend, and measured input and output peaks.

The compact editor labels the routes **Delay - Reverb**, **Reverb - Delay**, and **Parallel**. Each module has a power switch beside its name.

## Play the click test in Waveform Free

1. Add the project’s `test-plugins` folder under **Settings > File Locations > VST3 Plugins**. Under **Settings > Plugins**, scan for new or updated VST3 plug-ins.
2. Drag `test-audio/clicks-48k.wav` onto a track. In its inline mixer, right-click **Level Meter**, choose **Add new plugin**, and select **Diffusion**. Open its editor from the effect slot.
3. Use a fresh instance to check the reference echo. The defaults are **250 ms**, **Feedback 0%**, **Delay Amount 100%**, **Reverb Off**, and **Mix 50%**. Each click should become two equal hits a quarter-second apart. At **Mix 100%**, only the echo remains.
4. Set the project to **120 BPM**, choose **Sync**, and click the Division value to select **1/4**. At **Mix 50%**, each echo should land half a second after its click. Choose **1/8** to hear the echo a quarter-second after. Switch back to **ms** to recover the stored millisecond value.
5. On a stereo track, enable **Ping-Pong**, set **Feedback 50%**, and start with **Width 100%**. The first echo is on the left and the repeats alternate sides. Drag Width down to **0%** to center the echoes. The stereo strip beside Width follows the delay's wet signal. If the track uses a mono plug-in bus for the click file, audition it with a stereo clip. Headphones make this check easier.
6. Turn **Delay Off**, turn **Reverb On**, and set **Reverb Amount** and **Mix** to **100%**. Try **Diffuse**, **Room**, and **Hall** on the clicks. For **Shimmer**, use a held note or chord and listen for an octave-up layer in the tail. Raise Damping to darken the tail. With both modules off you should hear silence. Turn on **Bypass** to hear the input at unity.
7. In **Parallel**, turn both modules on and move **Balance** left and right to isolate each wet signal. Save the project with Sync, a division, a transition, a non-default Width and reverb type. Close and reopen it to check recall.

Drag a control or click its value for precise entry. Use Shift-drag for finer adjustments and double-click a knob or slider to reset it. **Repitch** glides the delay time and bends the pitch. **Fade** crossfades between the old and new times. **Jump** switches taps directly and can click if the signal is loud. To compare them, set Feedback around 50% and change Time while repeats are audible. Sync supports straight notes from 1/1 to 1/32 and dotted (**D**) and triplet (**T**) notes from 1/2 to 1/32. It uses the host's tempo within 30–360 BPM. It holds the latest valid tempo when the host omits it and starts at 120 BPM before the first valid tempo arrives.

Width scales the delay's stereo spread and leaves the dry channel positions intact. It keeps existing stereo placement at 100%. Ping-Pong combines the stereo input to start the first repeat on the left, so strongly out-of-phase material can cancel. On a true mono bus, the delay uses ordinary feedback. A centered source stays centered with Ping-Pong off. Module, reverb type, and route changes fade before discarding the old history. Bypass keeps the engines running so their current tails can resume after the transition.

Older sessions restore the 0.1.0 or 0.2.0 blend and delay automation. Changing the global Mix, module switches, Parallel Balance, or choosing the reverse serial order activates the new wet routing for that instance.

## Build and stage

Open this folder in VS Code and use PowerShell in its terminal. The Windows build uses Visual Studio Build Tools 2026 with **Desktop development with C++**, **MSVC x64/x86**, **C++ CMake tools for Windows**, and **Windows 11 SDK 10.0.26100**.

```powershell
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$cmake = & $vswhere -latest -products '*' -version '[18.0,19.0)' -find 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' | Select-Object -First 1
if (-not $cmake) { throw 'Visual Studio 2026 CMake was not found.' }

& $cmake -S . -B build/diffusion-vs2026 -G 'Visual Studio 18 2026' -A x64
if ($LASTEXITCODE -ne 0) { throw 'Configure failed.' }
& $cmake --build build/diffusion-vs2026 --config Release --target Diffusion-vst3 --parallel
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }
& $cmake -E copy_directory build/diffusion-vs2026/out/Diffusion.vst3 test-plugins/Diffusion.vst3
if ($LASTEXITCODE -ne 0) { throw 'Close your DAW before replacing a loaded plugin.' }
```

The complete bundle is `test-plugins/Diffusion.vst3/`. Keep its `Contents/` folder intact. Save and quit Waveform before replacing the bundle, then reopen and rescan. If the build is already complete, set `$cmake` as shown above and run only the `copy_directory` command. If your host cannot scan a custom folder, copy the complete bundle to `%LOCALAPPDATA%\Programs\Common\VST3` and use one scan location.

From the same terminal, run the deterministic delay and reverb checks with `& $cmake --build build/diffusion-vs2026 --config Release --target DelayModes ReverbModes --parallel` followed by `& (Join-Path (Split-Path $cmake) 'ctest.exe') --test-dir build/diffusion-vs2026 -C Release --output-on-failure`.

## Restore the pinned sources

The installed VST3 works offline. A fresh checkout needs Git 2.49 or newer to put these source revisions under the ignored `.deps/` folder. Run the lines for the checkouts you need.

```powershell
New-Item -ItemType Directory -Force .deps | Out-Null
git clone --depth 1 --revision 7e8c8b90e7cc4f28aa7bf525703ee905760f93f0 https://github.com/iPlug2/iPlug2.git .deps/iPlug2
$sdk = '.deps/iPlug2/Dependencies/IPlug/VST3_SDK'
git clone --depth 1 --revision fcf9da0bd27a16f7f03773a3a39822f28f5c8477 https://github.com/steinbergmedia/vst3_base.git "$sdk/base"
git clone --depth 1 --revision 4f547e8e102b47de4a8b8aaf343c73b700786372 https://github.com/steinbergmedia/vst3_pluginterfaces.git "$sdk/pluginterfaces"
git clone --depth 1 --revision 586dc5e6c8012c3e4b01c79389375cbe96bdb1da https://github.com/steinbergmedia/vst3_public_sdk.git "$sdk/public.sdk"
```

The editor embeds IBM Plex Sans 3.005 Regular and Medium from a pinned IBM Plex revision. Restore both fonts and the license from the project root. [IBM Plex source](https://github.com/IBM/plex/tree/bf260093582f04622aacc1e9f9ca604d7ccd0c42/packages/plex-sans)

```powershell
$fontDir = '.deps/ibm-plex-sans'
New-Item -ItemType Directory -Force $fontDir | Out-Null
$plex = 'https://raw.githubusercontent.com/IBM/plex/bf260093582f04622aacc1e9f9ca604d7ccd0c42'
foreach ($font in 'IBMPlexSans-Regular.ttf', 'IBMPlexSans-Medium.ttf') {
    curl.exe --fail --location --output "$fontDir/$font" "$plex/packages/plex-sans/fonts/complete/ttf/$font"
    if ($LASTEXITCODE -ne 0) { throw "Could not download $font." }
}
curl.exe --fail --location --output "$fontDir/LICENSE.txt" "$plex/LICENSE.txt"
if ($LASTEXITCODE -ne 0) { throw 'Could not download the IBM Plex license.' }
```

The IBM Plex Sans notice is packaged as `Contents/Resources/IBM-Plex-Sans-OFL.txt`. iPlug2’s root `LICENSE.txt` and its bundled graphics notices cover the framework and renderer. Each Steinberg checkout includes its MIT `LICENSE.txt` and comes from [VST3 SDK 3.8.1 build 84](https://github.com/steinbergmedia/vst3sdk/tree/3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96).
