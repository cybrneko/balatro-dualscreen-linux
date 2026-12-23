# Native Linux port

This port builds on [rosbean/balatro-dualscreen](https://github.com/rosbean/balatro-dualscreen), upstream revision `2729e5e`. The original GPL-3.0 Lua overlay and Android build are retained. The Linux additions use LÖVE 11.5 and the user's Steam Windows game archive. No game files ship in the compatibility tool.

The upstream repository exposed one main branch, and the public fork listing on 2026-12-22 contained three Android derivatives (Soulphraser, OscarCampohermoso and hung-eggie-do-covergo). The eight open issues covered Android input, transfers, mods and layout. No existing native Linux backend was identified.

## Build and install

The pinned Nix flake supplies LÖVE 11.5, Python 3, a C compiler, Wayland client headers, protocol definitions and the protocol generator. On an x86_64 NixOS development machine, the ARM64 panel library is cross-compiled using the pinned AArch64 dependencies. The engine comes from the same pinned Nixpkgs ARM64 build. Both commands also work from AArch64 Linux with Nix installed.

```sh
nix develop
python3 tools/test_linux.py
python3 tools/check_guards.py
exit
nix build .#armada-archive -o result-armada
```

The result is a gzip archive containing the native LÖVE executable, its engine library, the Wayland presentation library, the two Theora libraries required by LÖVE, the native Steamworks API redistributable, tool manifests, the original overlay, and extraction scripts. The game and its saves are excluded. The package uses the host's AArch64 glibc, SDL2 compatibility library, LuaJIT, OpenAL, Wayland, graphics drivers, and remaining codecs. It targets ArmadaOS/Fedora 44 and needs a comparable host ABI. No Nix installation is needed on the Thor.

Copy the package to the Thor and extract it into Steam's per-user tool directory while the game is closed:

```sh
mkdir -p ~/.local/share/Steam/compatibilitytools.d
tar -xzf balatro-dualscreen-armada.tar.gz -C ~/.local/share/Steam/compatibilitytools.d
```

For a different Steam installation, choose its corresponding `compatibilitytools.d` directory. Restart Steam. Install the normal Windows Steam version of Balatro if necessary. Select **Balatro Dual Screen (Native Linux)** under Balatro's Properties → Compatibility → Force the use of a specific Steam Play compatibility tool. Launch from the normal library entry. The tool accepts only Balatro (AppID `2379780`). Keep the standard Armada launch wrapper in place. The launcher acknowledges Steam's Windows first-run redistributable evaluator immediately because the native engine does not require those Windows libraries.

Updates can be extracted over the installed tool while Balatro is closed. Restart Steam if the manifests change. To uninstall, close Balatro, select a standard compatibility tool in Balatro's Properties, then remove the `balatro-dualscreen-linux` directory from `compatibilitytools.d`. Restart Steam. Keep `steamapps/compatdata/2379780` and the Steam game files to retain your cloud saves. The generated game archive cache under `$XDG_CACHE_HOME/balatro-dualscreen` (default `~/.cache/balatro-dualscreen`) can be deleted after the game exits to reclaim space.

### Desktop development

```sh
nix build .#default -o result-x86
nix develop
export BALATRO_DS_GAME=/path/to/steamapps/common/Balatro/Balatro.exe
export STEAM_COMPAT_DATA_PATH="$PWD/build/test-prefix"
./result-x86/proton run "$BALATRO_DS_GAME"
```

The development package uses native Nix libraries and requires Nix on the machine running it. It can also be installed as a Steam tool on the same Nix machine by copying `result-x86/` into `compatibilitytools.d/balatro-dualscreen-linux/`, retaining its executable permissions and symlinks. Retain the Nix build result as a garbage-collection root.

`linux/Makefile` can build just the native presenter on an ordinary Linux development system with `make`, `pkg-config`, `wayland-devel` and `wayland-protocols-devel`. Point `BALATRO_DS_PANEL` at the resulting library for a manually injected LÖVE archive. The supported engine is LÖVE 11.5. The installed Steam game's version file reports `1.0.1o`, build `PROD_PC_Console`, consistent with the upstream overlay. The game archive contains no native Steam libraries. Native launch works with stock LÖVE and the compatibility package includes the native Steamworks redistributable for achievements.

## Display architecture

Armada Gaming Mode has two independent Gamescope instances. The primary owns the physical output and shares the secondary DRM connector/CRTC/plane with Armada's second Gamescope. The OS forwards lower-screen input to the second compositor. The stable socket `$XDG_RUNTIME_DIR/gamescope-secondary` is the appropriate interface to the lower screen. This was confirmed on Ariadne running Armada `20261220.afe1d7a`, with a landscape 1240×1080, scale-1, approximately 60 Hz output and a touch-capable Wayland seat. The upper output is 1920×1080.

The Linux presenter (`linux/panel.c`) opens a private connection to the secondary compositor. It discovers the output and dimensions over Wayland, creates a fullscreen xdg-shell surface, and uses a three-slot shared-memory pool. `wl_surface.frame` and buffer release notifications bound submissions. Each submission uses a new `wl_buffer` identity because Gamescope can cache the imported texture by identity. The underlying memory is reused only after release. The main game keeps its existing SDL window, graphics context and controller handling.

Upstream Lua wraps the game's draw functions and renders the selected UI into a LÖVE Canvas. A native LuaJIT FFI adapter (`lua/dualscreen/linux_bridge.lua`) hands the Canvas's ImageData pointer directly to the presenter. The presenter copies RGBA8 pixels into reusable Wayland buffers, or swaps red/blue channels if the compositor lacks the matching buffer format. The game uses the GPU for rendering. The CPU readback and one copy remain; the upstream bridge's string allocation is avoided whenever native submission is ready. The presenter skips readback while awaiting a frame callback or buffer release. The display surface itself uses the native size, so contacts are already in the same coordinate space as the upstream hit-testing routines. Hover, tap, drag and release follow the Android adapter's one-contact gesture model, including cancellation and a bounded event queue. SDL's primary controller mappings are unaltered.

On normal exit, the Wayland connection and buffers close, returning the lower compositor to BottomDash. If the process crashes the server cleans up its client resources. If the secondary socket is missing, the game runs with the original single-screen layout. The presenter retries connection periodically; it also accommodates changes to the configured surface size. It does not claim a second DRM lease or manipulate services. This design follows the private Wayland connection and buffer-release approach already used in the author's Starship and SchismTracker Divisi ports, including the latter's findings about cached `wl_buffer` identities.

The default backend targets Armada. General desktop dual-monitor integration using an arbitrary multi-output compositor is pending. A standalone display compositor can be selected by socket name or an absolute socket path. Single-screen desktop operation is supported.

| Launch environment | Purpose |
| --- | --- |
| `BALATRO_DS_SOCKET=gamescope-secondary` | Override the private Wayland socket name or path |
| `BALATRO_DS_DISABLE=1` | Force single-screen mode |
| `BALATRO_DS_PACING=1` | Log frame-rate and frame interval statistics every five seconds |
| `BALATRO_DS_VANILLA=1` | Run the original game directly with native LÖVE for diagnosis |
| `BALATRO_DS_LOVE=/path/to/love` | Use another native LÖVE 11.5 executable |
| `BALATRO_DS_GAME=/path/to/Balatro.exe` | Override the game executable location for local testing |
| `BALATRO_DS_DISABLE_STEAMWORKS=1` | Use Balatro's local-only achievements for diagnosis |

On Armada, if the launch options already contain `/usr/libexec/armada/armada-game-launch`, keep the wrapper and insert `/usr/bin/env` before any assignments. For example:

```sh
/usr/libexec/armada/armada-game-launch /usr/bin/env BALATRO_DS_PACING=1 %command%
```

RGB stick control is skipped on Linux. The other original Dual Screen settings, controls and gameplay layout are retained.

## Steam achievements

The native Linux game uses the same achievement conditions, stat names, and upload cadence as the Steam PC build. `lua/dualscreen/steamworks.lua` implements the small subset of LuaSteam methods that the installed Balatro version calls through `G.STEAM`. It wraps the base game's `love.load`, initializes Steam's flat API once the game has started, checks that the client reports AppID 2379780, and reads the achievement list before installing the interface. The main update loop pumps Steam callbacks. The existing game code decides when achievements are earned and queues stat uploads. The adapter flushes pending stats at normal exit.

The flake fetches the unmodified architecture-specific Steamworks SDK 1.65 redistributable from the pinned [Steamworks.NET 2025.165.0 release](https://github.com/rlabrecque/Steamworks.NET/releases/tag/2025.165.0), with its exact SHA-256. Valve's native Steam client supplies the interfaces. The bindings follow the [Steamworks API documentation](https://partner.steamgames.com/doc/sdk/api) and [user stats API](https://partner.steamgames.com/doc/api/ISteamUserStats). The port uses LuaJIT FFI, so neither Lovely nor Steamodded is required.

Steam achievements are enabled automatically when the official Steam entry is launched. If Steam initialization or access to the achievement list fails, the game uses its original local achievement behavior. Direct development runs use local achievements. Existing earned achievement data is read from Steam, and the port does not bulk-grant achievements from earlier local play. Steam's notification overlay remains outside the scope of this adapter.

Look for `Steamworks: connected to AppID 2379780` in the native launcher log. When a new achievement is earned by normal gameplay, the log reports `setAchievement` and the result of `storeStats`. Steam's own achievement status and `stats_log.txt` provide independent confirmation of a successful unlock.

## Steam Auto-Cloud

Balatro's Auto-Cloud rule synchronizes `*.jkr` recursively under `WinAppDataRoaming/Balatro`. See [SteamDB's published rule](https://steamdb.info/app/2379780/ufs/) and the [Steamworks Auto-Cloud documentation](https://partner.steamgames.com/doc/features/cloud).

Steam currently recognizes Windows Auto-Cloud paths for compatibility tools whose **internal identifier contains `proton`**. This is an observed client behavior, also described in [ValveSoftware/steam-for-linux#14021](https://github.com/ValveSoftware/steam-for-linux/issues/14021). The internal identifier `balatro-dualscreen-proton` and manifest layer `proton` keep this path mapping intact. The process still runs the native LÖVE ELF executable with host libraries. The compatibility tool has no Wine, Proton, FEX or Android runtime.

The launcher uses `STEAM_COMPAT_DATA_PATH` from Steam, or derives the prefix from the actual game library for direct development launches. It sets `XDG_DATA_HOME` for LÖVE to the roaming directory and passes `--fused`. LÖVE derives the default save identity from the archive basename, so the cached game is always named `Balatro.love` in a content-addressed parent directory. The effective path on the tested system is:

```
<library>/steamapps/compatdata/2379780/pfx/drive_c/users/steamuser/AppData/Roaming/Balatro
```

Steam accesses it via the equivalent `steamuser/Application Data/Balatro` alias. The launcher prepares that alias for new prefixes and respects an existing alternate directory or symlink. It leaves existing standard Linux LÖVE save directories in place. The game writes the same original `.jkr` format to the directory Steam monitors, with no separate synchronization script or second managed copy. Steam starts Cloud synchronization before its normal game launch and scans the same directory after the native game exits. `execve` preserves the process lifetime for Steam's tracking.

The tool reads the Steam executable, validates its build, extracts into a temporary private directory and calls the original Python injection and packaging pipeline. The resulting archive is atomically renamed into the SHA-256-keyed cache after a successful build. The key includes game archive content and overlay/pipeline files. A file lock prevents simultaneous assembly. Steam's installed executable remains untouched.

### Verify synchronization

Launch from the official Steam app, and inspect `<Steam root>/logs/gameprocess_log.txt` and `<Steam root>/logs/cloud_log.txt` for `2379780`. The native launcher log is `~/.local/state/balatro-dualscreen/last-launch.log` (or under `$XDG_STATE_HOME`). On launch verify the log shows Steam watching the Windows-compatible `.jkr` paths. Change a game setting or play a hand and exit through the game's menu. Check Cloud logs for the updated files, successful upload and the new sync change number. Steam should report Cloud up to date.

To test across computers, quit Balatro on the Thor, wait for Steam Cloud to report up to date, then launch the normal Steam game on another device. Check the setting or continue the same run, change a setting or play another hand, quit and wait for sync. Launch Balatro on the Thor again and check the new value or run state. If Steam presents a Cloud conflict, use the desired device's save and review the timestamps before selecting it. No cross-device synchronization is claimed solely by a correct local file path.

For the recorded target hardware results, including the actual Steam Cloud upload, see [Native Linux verification](linux-testing.md).
