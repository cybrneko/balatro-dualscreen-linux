# Native Linux verification

Test date 2026-12-22. Development host Artemis (x86_64 NixOS), target Ariadne (AArch64 AYN Thor Max, Armada `20261220.afe1d7a`, Linux `7.2.6`, Fedora 44 base). Gamescope exposes the stable primary and secondary sockets, with the 1920×1080 upper panel and a normal-transform, scale-1 1240×1080 lower touch panel. The installed Steam game reports version `1.0.1o`, build `PROD_PC_Console` (Steam build 17459173). LÖVE reports `11.5 (Mysterious Mysteries)`.

## Executed tests

| Test | Result and evidence |
| --- | --- |
| Native ARM64 build | Passed. The `love`, engine library, presenter and Theora libraries are AArch64 ELF64. `ldd` resolves host SDL2, LuaJIT, OpenAL, codecs and Wayland. Engine `--version` returns 11.5. |
| Native game data before overlay | Passed. Native ARM64 LÖVE ran the official Steam executable for an 18-second isolated probe and wrote three real `.jkr` files into the probe prefix. |
| Extraction and injection | Passed against the installed Windows archive. The upstream validator reports 47 Lua files and zero `love.platform` references. The native tool creates a private cached archive with the original overlay and a single appended require. |
| x86_64 single-screen startup | Passed. Real game and overlay started under native LÖVE using isolated data/cache directories and SDL's offscreen driver. The expected `.jkr` files were created. No audio device was available in the first test. |
| x86_64 secondary-output startup | Passed. Native LÖVE and an isolated Weston headless 800×600 compositor produced a secondary menu frame. Reported game rate 61–62 FPS. |
| Physical ARM64 secondary presentation | Passed. Lower compositor received a frame at 1240×1080. Captures show the actual dual-screen menu and playfield. The game process maps Mesa `libgallium-26.3.1.so` and `/dev/dri/renderD128`. |
| Steam compatibility tool registration | Passed. Steam registered `balatro-dualscreen-proton` and mapped AppID 2379780 to it. The gameprocess log tracks the native LÖVE PID under that app ID. |
| Steam physical gamepad | Passed after correcting first-run handling. LÖVE enumerated one mapped Microsoft X-Box 360 pad, and the user's controller selected, played and discarded cards. |
| Lower touch | Passed. Log shows actual hover, click, card-drag coordinate sequences and drag end events during hands-on play. |
| Gameplay | Passed. User continued a run, played a blind, bought and opened a Buffoon pack at the shop, changed settings and quit. Overlay logs observed `MENU`, `RUN`, `ROUND_EVAL`, `SHOP`, `BLIND_SELECT` and menu transitions. |
| Frame pacing | Passed at the default 60 FPS cap. 28 reports over 8,245 sampled frames had a weighted mean interval of 16.80 ms, all reporting 60 FPS. The largest sampled interval was 39.8 ms. This measures game frame intervals with secondary rendering enabled, rather than a compositor scanout-rate trace. |
| Steam Cloud download before development | Passed using the original Steam installation. Steam downloaded the user's existing `settings.jkr`, `1/profile.jkr` and `1/meta.jkr`, sync change number 1. |
| Native Steam Cloud upload | Passed. Steam resolved the Windows prefix through its `Application Data` alias, watched three files on launch, and discovered four on exit. See detailed log evidence below. |
| Native game exit | Passed. Steam removed the app from its running list. Lower compositor and BottomDash remained running. The user confirmed normal BottomDash operation returned after quitting. |
| Relaunch with normal launch options | Passed. The installed final archive launched via AppID 2379780 without any test environment settings and continued the saved run. Steam recognized Cloud change number 2 and watched all four `.jkr` files. |
| Suspend and resume | Passed. The system journal records suspension at 18:42:22 and resume at 18:42:27 during the native game session. The user confirmed that gameplay and both displays worked after resume, and quit normally. |
| Packaging regression checks | Passed on both hosts. Four Python tests exercise cache invalidation, fused archive identity, nondefault Steam libraries, explicit compatibility prefix, an existing save symlink, and first-run evaluator handling. Upstream repository guards passed. |

## Actual Steam Cloud upload

At 18:38:46 local time, Steam's AppID 2379780 process exited and Steam discovered the updated settings, profile, meta and run save files. The cloud client initiated an upload at change number 2. The log at 18:38:47 contains these success lines (timestamps shortened for readability):

```text
[AppID 2379780] Upload OK for file Balatro/1/save.jkr
[AppID 2379780] Upload OK for file Balatro/settings.jkr
[AppID 2379780] Upload OK for file Balatro/1/profile.jkr
[AppID 2379780] Upload OK for file Balatro/1/meta.jkr
[AppID 2379780] Upload complete, result OK
```

The final no-override launch at 18:41:49 continued the same run. After the suspend/resume check and normal exit, Steam successfully uploaded the subsequently changed `1/profile.jkr`, `1/save.jkr` and `settings.jkr` at 18:42:45, advancing to change number 3.

An early trial did reveal a Steam bug: the initial identifier lacked `proton`, and Steam's Cloud resolver skipped its Windows root. Steam's platform migration moved the prior saves into its `userdata/.../ac/WinAppDataRoaming` staging directory. Private backups of both the migrated and newly created native saves were taken on Ariadne. The corrected tool identifier restored Auto-Cloud path resolution. An unrelated issue in the same early trial was that Steam's Windows install-script evaluator invoked the game launcher before Steam Input and process tracking were active. The launcher now treats that invocation as an immediate successful no-op and requires the actual Balatro executable for a game launch.

## Evidence files

The following files are local, gitignored development evidence because captures depict the user's game and logs contain machine-specific paths:

- `build/test-results/armada-gameplay.log`
- `build/test-results/armada-relaunch-suspend.log`
- `build/test-results/steam-process.log`
- `build/test-results/steam-cloud.log`
- `build/captures/balatro-run-upper.png`
- `build/captures/balatro-run-lower.png`
- `build/captures/balatro-after-exit-wait.png`
- `build/wayland-test/game.log`
- `build/linux-tests.log`

A separate cross-device launch using the uploaded save has not been performed. Instructions for verifying that synchronization direction are in [Native Linux port](linux.md). A general desktop dual-monitor backend, Steam overlay, RGB stick lights, longer-duration performance/power measurements, and a fresh Steam library installation without an existing Windows-style prefix remain unverified or unsupported.

## Steamworks achievement follow-up

The SDK 1.65 AArch64 redistributable initialized against Ariadne's native ARM64 Steam client in a read-only diagnostic, resolving AppID 2379780 and 31 published achievements. On the official Steam launch at 19:00, the new LuaJIT adapter connected to the same native Steam client, successfully read every achievement and reported six already earned. `/proc` mappings confirmed both `libsteam_api.so` and `linuxarm64/steamclient.so` were loaded into the AArch64 game process. The mapped controller and 1240×1080 secondary display continued working during play.

After the achievement-enabled gameplay session exited normally at 19:13:20, Steam uploaded all four modified `.jkr` files successfully at 19:13:22 (Cloud change number 9). Steamworks integration therefore preserved the existing Cloud synchronization behavior.

A separate x86_64 test started the real game with isolated data directories and local-only achievements. A synthetic native API fixture verified the adapter's achievement/stat writes, upload call, callback pumping, exact 64-bit user ID handling, shutdown flush, and fallback when the API reports the wrong AppID. The fixture used a local fake library and made no Steam calls. The original game's achievement conditions remain responsible for any real unlocks. A naturally earned new achievement is the remaining live write-path verification.
