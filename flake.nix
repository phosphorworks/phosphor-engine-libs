# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later

{
  description = "LGPL Qt 6 window-placement engines: snap and tile engines, engine contracts, zones, workspaces and the engine runtime";

  # The same nixpkgs as the flake.lock of the apps, so all build against one Qt.
  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs =
    { self, nixpkgs }:
    let
      inherit (nixpkgs) lib;
      supportedSystems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = f: lib.genAttrs supportedSystems (system: f nixpkgs.legacyPackages.${system});

      # project(PhosphorEngineLibs VERSION x.y.z) in CMakeLists.txt is the one
      # source of the version.
      version =
        let
          m = builtins.match ".*project\\(PhosphorEngineLibs VERSION ([0-9.]+).*" (builtins.readFile ./CMakeLists.txt);
        in
        if m == null then throw "no project(PhosphorEngineLibs VERSION ...) in CMakeLists.txt" else builtins.head m;

      package =
        pkgs:
        pkgs.callPackage ./nix/package.nix {
          inherit version;
          src = self;
        };
    in
    {
      packages = forAllSystems (pkgs: {
        phosphor-engine-libs = package pkgs;
        default = package pkgs;
      });

      # `nix flake check` builds every library, phosphor-libs' included, and
      # runs the whole test suite.
      # The check is the package: the package runs the tests when it builds.
      # Then `nix build` installs the build that passed them, and CI builds
      # it once, not twice.
      checks = forAllSystems (pkgs: {
        tests = package pkgs;
      });

      devShells = forAllSystems (
        pkgs:
        let
          pkg = package pkgs;
        in
        {
          default = pkgs.mkShell {
            # Include phosphorLibs so configuring with PHOSPHOR_LIBS_INSTALLED=OFF
            # finds libpipewire-0.3 and the other phosphor-libs build inputs.
            inputsFrom = [
              pkg
              pkg.passthru.phosphorLibs
            ];
            packages = [
              pkgs.ccache
              pkgs.clang-tools
            ];
          };
        }
      );

      formatter = forAllSystems (pkgs: pkgs.nixfmt-rfc-style);
    };
}
