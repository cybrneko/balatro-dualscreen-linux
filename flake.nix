{
  description = "Balatro Dual Screen native Linux compatibility tool";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/95ca1e203c0750115fd4a6f17d5a245dfe6b1edd";
  outputs = { self, nixpkgs }:
    let
      inherit (nixpkgs) lib;
      systems = lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];
      arm = nixpkgs.legacyPackages.aarch64-linux;
      # Steamworks SDK 1.65 flat API redistributables from the published
      # Steamworks.NET 2025.165.0 release commit. Keep Valve's binary unmodified.
      steamApi = pkgs: platform: pkgs.fetchurl {
        url = "https://raw.githubusercontent.com/rlabrecque/Steamworks.NET/ea51b029a5dbcb47a99d3c1fac930b811672ed32/com.rlabrecque.steamworks.net/Plugins/${if platform.isAarch64 then "linuxarm64/" else ""}libsteam_api.so";
        sha256 = if platform.isAarch64 then
          "6010ff5049f0154a270092cb93729f1fc691d28e3b8a6f5fc6f8fcccfbd1e508"
          else "eb2dd015b84177cf4f4326fe578aab375fd8931bbbd719c7492420d9777007fe";
      };
      panel = pkgs: wayland: pkgs.stdenv.mkDerivation {
        pname = "balatro-ds-panel";
        version = "0.1";
        src = ./linux;
        nativeBuildInputs = [ pkgs.buildPackages.pkg-config pkgs.buildPackages.wayland-scanner ];
        buildInputs = [ wayland ];
        makeFlags = [ "BUILD=build" "XDG_SHELL_XML=${pkgs.buildPackages.wayland-protocols}/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml" ];
        installPhase = ''
          install -Dm755 build/libds-panel.so "$out/lib/libds-panel.so"
        '';
      };
      tool = pkgs: panelPkg: runtime: portable: pkgs.runCommand "balatro-dualscreen-linux-${if portable then "armada" else pkgs.stdenv.hostPlatform.system}" {
        nativeBuildInputs = [ pkgs.patchelf ];
      } ''
        mkdir -p "$out/runtime" "$out/lua" "$out/tools" "$out/licenses"
        cp ${./linux}/compatibilitytool.vdf ${./linux}/toolmanifest.vdf "$out/"
        cp ${./linux}/proton "$out/"
        cp -r ${./lua}/dualscreen "$out/lua/"
        cp ${./tools}/*.py "$out/tools/"
        cp ${./COPYING} "$out/COPYING"
        cp ${./NOTICE.md} "$out/NOTICE.md"
        cp ${pkgs.wayland-protocols}/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml "$out/licenses/xdg-shell.xml"
        # Ship the corresponding port source and exact build recipe with the binary.
        cp -r ${./linux} "$out/linux"
        cp ${./flake.nix} "$out/flake.nix"
        cp ${./flake.lock} "$out/flake.lock"
        mkdir -p "$out/docs"
        cp ${./docs/linux.md} "$out/docs/linux.md"
        cp ${./docs/linux-testing.md} "$out/docs/linux-testing.md"
        install -m755 ${panelPkg}/lib/libds-panel.so "$out/runtime/libds-panel.so"
        ${if portable then ''
          install -m755 ${runtime.love}/bin/love "$out/runtime/love"
          install -m755 ${runtime.love}/lib/libliblove.so "$out/runtime/libliblove.so"
          # Armada provides the graphics stack, SDL2, audio, C/C++ and the
          # other engine dependencies. Fedora uses older Theora SONAMEs.
          install -m755 ${runtime.libtheora}/lib/libtheora.so.1 "$out/runtime/"
          install -m755 ${runtime.libtheora}/lib/libtheoradec.so.2 "$out/runtime/"
          patchelf --set-interpreter /lib/ld-linux-aarch64.so.1 "$out/runtime/love"
          for elf in "$out/runtime/"*; do
            patchelf --set-rpath '$ORIGIN' "$elf"
          done
          cp ${runtime.love.src}/license.txt "$out/licenses/love.txt"
          cp ${runtime.libtheora.src}/COPYING "$out/licenses/libtheora.txt"
        '' else ''
          ln -s ${runtime.love}/bin/love "$out/runtime/love"
          substituteInPlace "$out/proton" --replace-fail 'exec python3' 'exec ${pkgs.python3}/bin/python3'
        ''}
        install -m755 ${steamApi pkgs runtime.stdenv.hostPlatform} "$out/runtime/libsteam_api.so"
        chmod +x "$out/proton"
      '';
    in {
      packages = systems (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          nativePanel = panel pkgs pkgs.wayland;
          armPanel = if system == "aarch64-linux" then nativePanel
                     else panel pkgs.pkgsCross.aarch64-multiplatform arm.wayland;
        in {
          default = tool pkgs nativePanel pkgs false;
          panel = nativePanel;
          armada = tool pkgs armPanel arm true;
          armada-archive = pkgs.runCommand "balatro-dualscreen-armada.tar.gz" {} ''
            tar --sort=name --mtime=@1 --owner=0 --group=0 --numeric-owner \
              --mode='u+rwX,go+rX,go-w' --transform='s,^\.,balatro-dualscreen-linux,' \
              -C ${self.packages.${system}.armada} -czf "$out" .
          '';
        });
      devShells = systems (system:
        let pkgs = nixpkgs.legacyPackages.${system}; in {
          default = pkgs.mkShell {
            packages = with pkgs; [ love python3 gcc gnumake pkg-config wayland wayland-protocols wayland-scanner patchelf ];
          };
        });
    };
}
