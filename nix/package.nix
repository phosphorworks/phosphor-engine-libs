# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The phosphor-engine-libs package: every engine library, its headers and its
# CMake package files. It links the phosphor-libs commit that
# cmake/PhosphorEngineLibsDependencies.cmake pins, which nix/phosphor-libs.nix
# builds as a derivation of its own (passthru.phosphorLibs), and propagates it,
# so that a consumer of the CMake packages finds the libraries that they need.
# The package builds and runs the test suite in the sandbox, and the flake's
# `checks.<system>.tests` is the same derivation. `withTests = false` builds it
# with no tests.
#
# passthru.dependencies holds every derivation that the package builds from
# pinned sources: phosphor-libs and the archives. The Nix job of the shared CI
# caches it, so a run that changes only this repository builds only its
# libraries.
{
  lib,
  stdenv,
  callPackage,
  fetchurl,
  linkFarm,
  cmake,
  ninja,
  pkg-config,
  qt6,
  kdePackages,
  wayland,
  wayland-scanner,
  vulkan-headers,
  dbus,
  glslang,
  src,
  version,
  withTests ? true,
}:

let
  # The pinned phosphor-libs commit (cmake/PhosphorEngineLibsDependencies.cmake)
  # and the Luau and jsoncons archives that commit pins in its
  # cmake/PhosphorDependencies.cmake, with the shader packs and the components
  # that the tests read when the tests are built. The sandbox has no network,
  # so they are fetched here as fixed-output derivations and handed to CMake as one
  # directory (PHOSPHOR_DEPS_ARCHIVES), each under the FILE name its pin gives
  # it. CMake checks each against the pin's hash again before unpacking it.
  # fetchurl, not fetchFromGitHub: the pin hashes the archive file itself.
  phosphorLibsArchive = {
    name = "phosphor-libs-be9ff531eaa8705efded676f540898ac8cc5ca28.tar.gz";
    path = fetchurl {
      url = "https://github.com/phosphorworks/phosphor-libs/archive/be9ff531eaa8705efded676f540898ac8cc5ca28.tar.gz";
      # sha256 752ace4b9f80950ab58faef3522be760bec4d9c5fc5ed9b3a7068d30e50bf0e1
      hash = "sha256-dSrOS5+AlQq1j67zUivnYL7E2cX8XtmzpwaNMOUL8OE=";
    };
  };
  # The Luau and jsoncons archives of the pinned phosphor-libs commit, which
  # the phosphor-libs derivation builds.
  phosphorLibsArchives = linkFarm "phosphor-libs-deps-archives" [
    {
      name = "luau-0.745.tar.gz";
      path = fetchurl {
        url = "https://github.com/luau-lang/luau/archive/refs/tags/0.745.tar.gz";
        # sha256 53c22773bace6cabbabaead576fbc08d11a0317fce11a3dbf9d027dda6849248
        hash = "sha256-U8Inc7rObKu6uurVdvvAjRGgMX/OEaPb+dAn3aaEkkg=";
      };
    }
    {
      name = "jsoncons-1.10.0.tar.gz";
      path = fetchurl {
        url = "https://github.com/danielaparker/jsoncons/archive/refs/tags/v1.10.0.tar.gz";
        # sha256 c829350a2eece662beb378143e2ab1c1cbb07d703687bf168626665a8a7d8bc1
        hash = "sha256-yCk1Ci7s5mK+s3gUPiqxwcuwfXA2h78WhiZmWop9i8E=";
      };
    }
  ];
  # The phosphor-libs archive, whose CMake modules (the install functions and
  # the test helpers) this tree reads, and the shader packs and the components
  # of the tests.
  depsArchives = linkFarm "phosphor-engine-libs-deps-archives" (
    [ phosphorLibsArchive ]
    ++ lib.optionals withTests [
      {
        name = "phosphor-shader-packs-aac7535629ba3ec84e72a2261c3ba374c84d4d21.tar.gz";
        path = fetchurl {
          url = "https://github.com/phosphorworks/phosphor-shader-packs/archive/aac7535629ba3ec84e72a2261c3ba374c84d4d21.tar.gz";
          # sha256 d5fe216ff0fc36aea67097337416ba656d0133bebc9095dfea377b1ea68af4df
          hash = "sha256-1f4hb/D8Nq6mcJczdBa6ZW0BM768kJXf6jd7HqaK9N8=";
        };
      }
      {
        name = "phosphor-components-2d11fc05d53911a2f2e8c9b3153da8e49211f264.tar.gz";
        path = fetchurl {
          url = "https://github.com/phosphorworks/phosphor-components/archive/2d11fc05d53911a2f2e8c9b3153da8e49211f264.tar.gz";
          # sha256 34ca2476d29aa00c0b38934a1ce76aec70cfc0f555ed2fd5b17c9264a4ecf90b
          hash = "sha256-NMokdtKaoAwLOJNKHOdq7HDPwPVV7S/VsXySZKTs+Qs=";
        };
      }
    ]
  );

  # phosphor-libs at the pinned commit, with the optional parts that the tree
  # built here: KGlobalAccel (phosphor-shortcuts).
  phosphorLibs = callPackage ./phosphor-libs.nix {
    src = phosphorLibsArchive.path;
    # The pinned commit.
    version = lib.removeSuffix ".tar.gz" (lib.removePrefix "phosphor-libs-" phosphorLibsArchive.name);
    archives = phosphorLibsArchives;
  };
in
stdenv.mkDerivation {
  pname = "phosphor-engine-libs";
  inherit version src;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    kdePackages.extra-cmake-modules
    wayland-scanner
    # Its environment hook collects every Qt input's plugin and QML directories
    # (QtQuick, Controls, Kirigami, each in its own store path) into
    # qtWrapperArgs, which preCheck turns into the test environment.
    qt6.wrapQtAppsHook
  ];

  # Libraries and their QML modules, no applications to wrap.
  dontWrapQtApps = true;

  buildInputs = [
    qt6.qtbase
    qt6.qtdeclarative
    qt6.qtshadertools
    qt6.qtsvg
    qt6.qtwayland
    wayland
    # Qt declares QVulkanInstance only with the Vulkan headers present, and
    # phosphor-surfaces uses it when Qt has Vulkan, as nixpkgs' Qt does.
    vulkan-headers
    # Optional lookups, so the package builds the code they switch on:
    # PlasmaActivities (phosphor-workspaces).
    kdePackages.plasma-activities
    # The QML of the placement settings pages imports Kirigami, and its combo
    # box test runs under the org.kde.desktop style.
    kdePackages.kirigami
    kdePackages.qqc2-desktop-style
  ];

  # The CMake packages of the engine libraries find those of phosphor-libs.
  propagatedBuildInputs = [ phosphorLibs ];

  # dbus-run-session gives each test a private session bus
  # (cmake/PhosphorTestIsolation.cmake). glslang compiles the compositor's
  # stages in the phosphor-pack-validate tests, which skip them without it.
  nativeCheckInputs = [
    dbus
    glslang
  ];

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DBUILD_TESTING=${if withTests then "ON" else "OFF"}"
    "-DPHOSPHOR_DEPS_ARCHIVES=${depsArchives}"
    "-DPHOSPHOR_LIBS_INSTALLED=ON"
    "-DKDE_INSTALL_QTPLUGINDIR=${placeholder "out"}/${qt6.qtbase.qtPluginPrefix}"
    "-DKDE_INSTALL_QMLDIR=${placeholder "out"}/${qt6.qtbase.qtQmlPrefix}"
  ];

  doCheck = withTests;
  # The tests run uninstalled, from the build tree, so nothing wraps them.
  # nixpkgs' Qt finds QML modules through NIXPKGS_QT6_QML_IMPORT_PATH and
  # plugins through QT_PLUGIN_PATH, and wrapQtAppsHook puts both only into the
  # wrapper arguments of installed programs. Export the same entries here, so
  # the tests that load QtQuick, Controls or Kirigami find them. Then the
  # offscreen platform for the GUI tests, and a writable HOME for the ones the
  # XDG sandbox does not cover.
  preCheck = ''
    for ((i = 0; i + 3 < ''${#qtWrapperArgs[@]}; i++)); do
      if [[ "''${qtWrapperArgs[i]}" == --prefix ]]; then
        case "''${qtWrapperArgs[i + 1]}" in
          NIXPKGS_QT6_QML_IMPORT_PATH | QT_PLUGIN_PATH)
            addToSearchPath "''${qtWrapperArgs[i + 1]}" "''${qtWrapperArgs[i + 3]}"
            ;;
        esac
      fi
    done
    export NIXPKGS_QT6_QML_IMPORT_PATH QT_PLUGIN_PATH
    export QT_QPA_PLATFORM=offscreen
    export HOME="$(mktemp -d)"
    export CTEST_OUTPUT_ON_FAILURE=1
  '';

  passthru = {
    inherit phosphorLibs;
    dependencies = linkFarm "phosphor-engine-libs-dependencies" [
      {
        name = "phosphor-libs";
        path = phosphorLibs;
      }
      {
        name = "archives";
        path = depsArchives;
      }
    ];
  };

  meta = {
    description = "LGPL Qt 6 window-placement engines: snap, tile and scroll engines, zones, workspaces and the engine runtime";
    homepage = "https://github.com/phosphorworks/phosphor-engine-libs";
    license = with lib.licenses; [
      lgpl21Plus
      mit
      boost
    ];
    platforms = [
      "x86_64-linux"
      "aarch64-linux"
    ];
  };
}
