{
  description = "Cardputer ADV bring-up: host tools for the simulator, tests and docs";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixpkgs-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "aarch64-darwin" "x86_64-darwin" "x86_64-linux" "aarch64-linux" ];
      forAll = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in {
      devShells = forAll (pkgs: {
        default = pkgs.mkShell {
          packages = with pkgs; [
            cmake          # ESP-IDF 6 expects cmake and ninja on PATH
            ninja
            pkg-config     # finds SDL2 for Bazel on macOS (bazel/host.bzl)
            clang-tools    # clang-format, clang-tidy
            poppler-utils  # pdftotext, for resources/
            python3        # ESP-IDF's installer and scripts
            git
            # Bazel build (MODULE.bazel). bazelisk downloads the Bazel release pinned in
            # .bazelversion; the `bazel` wrapper lets people and CI type `bazel`.
            bazelisk
            (writeShellScriptBin "bazel" ''exec ${bazelisk}/bin/bazelisk "$@"'')
          ] ++ pkgs.lib.optionals pkgs.stdenv.hostPlatform.isDarwin [
            # M5GFX's macOS desktop backend (tests still draw headless into
            # M5Canvas). Linux uses M5GFX's framebuffer backend instead.
            SDL2
          ];
          # ESP-IDF itself is not from Nix: `make idf-setup` (scripts/setup-idf.sh) installs the
          # pinned version (see .idf-version) with Espressif's own installer.
          shellHook = ''
            export IDF_TOOLS_PATH="''${IDF_TOOLS_PATH:-$HOME/.espressif}"
          '';
        };
        # Sonar recording and analysis (scripts/sonar_*.py; `make sonar-record`).
        # Its own shell, so the default shell's python3 (which ESP-IDF builds
        # its environment from) stays plain.
        sonar = pkgs.mkShell {
          packages = [ (pkgs.python3.withPackages (p: [ p.numpy p.matplotlib p.pyserial ])) ];
        };
      });
    };
}
