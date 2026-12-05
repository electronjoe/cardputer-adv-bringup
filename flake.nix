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
            cmake
            ninja
            pkg-config
            SDL2           # M5GFX's desktop backend; tests draw headless into M5Canvas
            clang-tools    # clang-format, clang-tidy
            poppler-utils  # pdftotext, for resources/
            python3        # ESP-IDF's installer and scripts
            git
          ];
          # ESP-IDF itself is not from Nix: scripts/setup-idf.sh installs the
          # pinned version (see .idf-version) with Espressif's own installer.
          shellHook = ''
            export IDF_TOOLS_PATH="''${IDF_TOOLS_PATH:-$HOME/.espressif}"
          '';
        };
      });
    };
}
