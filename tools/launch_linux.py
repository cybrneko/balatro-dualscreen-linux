#!/usr/bin/env python3
"""Native Steam compatibility tool for Balatro (2379780)."""
# SPDX-License-Identifier: GPL-3.0-or-later
import fcntl
import hashlib
import os
from pathlib import Path
import shutil
import sys
import tempfile

from build import do_validate, inject
from extract_balatro import extract
from package_love import package

ROOT = Path(__file__).resolve().parent.parent
OVERLAY = ROOT / 'lua' / 'dualscreen'
APPID = '2379780'


def game_path(args, env):
    """Steam supplies the Windows executable and its installation directory."""
    override = env.get('BALATRO_DS_GAME')
    if override:
        path = Path(override).expanduser().resolve()
        if path.is_file():
            return path
        raise RuntimeError(f'Game file does not exist: {path}')
    for arg in args:
        path = Path(arg)
        if path.name.lower() == 'balatro.exe' and path.is_file():
            return path.resolve()
    for directory in (env.get('STEAM_COMPAT_INSTALL_PATH'), os.getcwd()):
        if directory and (Path(directory) / 'Balatro.exe').is_file():
            return (Path(directory) / 'Balatro.exe').resolve()
    raise RuntimeError('Balatro.exe not found. Install the Steam Windows game or set BALATRO_DS_GAME.')


def save_root(game, env):
    """Use the exact per-library Steam Auto-Cloud prefix as the fused data root."""
    compat = env.get('STEAM_COMPAT_DATA_PATH')
    if compat:
        prefix = Path(compat).expanduser().resolve()
    else:
        # .../steamapps/common/Balatro/Balatro.exe
        if game.parent.parent.name != 'common' or game.parent.parent.parent.name != 'steamapps':
            raise RuntimeError('Set STEAM_COMPAT_DATA_PATH for a game outside a Steam library.')
        prefix = game.parent.parent.parent / 'compatdata' / APPID
    roaming = prefix / 'pfx' / 'drive_c' / 'users' / 'steamuser' / 'AppData' / 'Roaming'
    roaming.mkdir(parents=True, exist_ok=True)
    # Steam resolves WinAppDataRoaming using Wine's legacy Application Data
    # path. Fresh prefixes created by this tool need that alias too.
    legacy = roaming.parent.parent / 'Application Data'
    if not legacy.exists() and not legacy.is_symlink():
        try:
            legacy.symlink_to('AppData/Roaming', target_is_directory=True)
        except FileExistsError:
            pass
    if legacy.resolve() != roaming.resolve():
        print(f'Balatro DS: using existing Auto-Cloud directory {legacy}', flush=True)
        roaming = legacy
    save = roaming / 'Balatro'
    save.mkdir(parents=True, exist_ok=True)
    return roaming


def cached_game(game, cache):
    """Hash the exact game and overlay; publish fully built archives atomically."""
    cache.mkdir(parents=True, exist_ok=True, mode=0o700)
    digest = hashlib.sha256()
    with game.open('rb') as source:
        digest.update(hashlib.file_digest(source, 'sha256').digest())
    pipeline = [ROOT / 'tools' / name for name in (
        'build.py', 'check_balatro_source.py', 'extract_balatro.py', 'package_love.py', 'launch_linux.py')]
    for path in sorted(p for p in OVERLAY.rglob('*') if p.is_file()) + pipeline:
        digest.update(str(path.relative_to(ROOT)).encode() + b'\0')
        digest.update(path.read_bytes())
    key = digest.hexdigest()
    # LÖVE derives its default filesystem identity from the archive basename.
    # Keep Balatro.love even when the cache key changes across updates.
    destination = cache / key / 'Balatro.love'
    with (cache / 'build.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if not destination.is_file():
            destination.parent.mkdir(exist_ok=True)
            do_validate(str(game))
            with tempfile.TemporaryDirectory(prefix='assemble-', dir=cache) as tmp:
                source = Path(tmp) / 'game'
                extract(str(game), str(source))
                inject(source, OVERLAY)
                archive = Path(tmp) / 'Game.love'
                package(str(source), str(archive))
                os.replace(archive, destination)
    return destination


def main(argv):
    if not argv:
        raise RuntimeError('Expected Steam compatibility verb (run or waitforexitandrun).')
    verb, *args = argv
    if args and args[0] == '--':
        args.pop(0)
    # Steam asks tools for translated paths as well as process launches.
    if verb in ('getnativepath', 'getcompatpath'):
        print(args[0] if args else '')
        return
    if verb not in ('run', 'waitforexitandrun'):
        raise RuntimeError(f'Unsupported Steam compatibility verb {verb!r}')
    # Steam uses the compatibility tool to run its Windows install-script
    # evaluator before the actual game. The native runtime needs none of the
    # Windows redistributables or registry changes that evaluator performs.
    # Returning immediately lets Steam finish installation and track gameplay.
    if args and Path(args[0]).name.lower() == 'iscriptevaluator.exe':
        if os.environ.get('STEAM_COMPAT_DATA_PATH'):
            save_root(Path(args[0]), os.environ)
        print('Balatro DS: Windows install script complete (native runtime).', flush=True)
        return
    if args and Path(args[0]).suffix.lower() == '.exe' and Path(args[0]).name.lower() != 'balatro.exe':
        raise RuntimeError(f'Unsupported Windows executable: {args[0]}')
    env = os.environ.copy()
    appid = env.get('SteamAppId') or env.get('STEAM_COMPAT_APP_ID')
    if appid and appid not in (APPID, '0'):
        raise RuntimeError(f'This tool only supports Steam AppID {APPID} (got {appid})')
    if appid == APPID:
        state = Path(env.get('XDG_STATE_HOME') or Path.home() / '.local' / 'state') / 'balatro-dualscreen'
        state.mkdir(mode=0o700, parents=True, exist_ok=True)
        with (state / 'last-launch.log').open('w') as log:
            os.dup2(log.fileno(), sys.stdout.fileno())
            os.dup2(log.fileno(), sys.stderr.fileno())
    game = game_path(args, env)
    cache = Path(env.get('XDG_CACHE_HOME') or Path.home() / '.cache') / 'balatro-dualscreen'
    if env.get('BALATRO_DS_VANILLA') == '1':
        archive = game
    else:
        archive = cached_game(game, cache)
    roaming = save_root(game, env)
    # LÖVE --fused resolves identity Balatro directly below XDG_DATA_HOME.
    # This also avoids replacing existing native saves or symlinks.
    env['XDG_DATA_HOME'] = str(roaming)
    env['BALATRO_DS_PANEL'] = str(ROOT / 'runtime' / 'libds-panel.so')
    # Only connect the achievement adapter during an actual Steam game launch.
    # Direct development probes retain their local-only achievement behavior.
    env.pop('BALATRO_DS_STEAM_API', None)
    steam_api = ROOT / 'runtime' / 'libsteam_api.so'
    if (env.get('SteamAppId') == APPID and env.get('SteamGameId') == APPID
            and env.get('BALATRO_DS_DISABLE_STEAMWORKS') != '1' and steam_api.is_file()):
        env['BALATRO_DS_STEAM_API'] = str(steam_api)
    love = env.get('BALATRO_DS_LOVE') or str(ROOT / 'runtime' / 'love')
    if not os.path.isfile(love):
        love = shutil.which(love) or shutil.which('love')
    if not love:
        raise RuntimeError('Native LÖVE 11.5 missing.')
    # Steam's client library paths and overlay may contain foreign ELF files.
    # Retain the host graphics driver and Steam controller environment.
    env.pop('LD_PRELOAD', None)
    env.pop('LD_LIBRARY_PATH', None)
    # Runtime is linked against host-compatible libraries, kept beside it.
    env['LD_LIBRARY_PATH'] = str(ROOT / 'runtime')
    print(f'Balatro DS: game={game}, runtime={love}, save={roaming / "Balatro"}', flush=True)
    os.chdir(game.parent)
    # Replace the launcher process so Steam observes the game's true lifetime.
    os.execve(love, [love, '--fused', str(archive)], env)


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except (OSError, RuntimeError) as exc:
        print(f'Balatro DS: {exc}', file=sys.stderr)
        sys.exit(1)
