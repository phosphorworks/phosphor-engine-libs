# SPDX-FileCopyrightText: 2026 Phosphor Works Team
# SPDX-License-Identifier: LGPL-2.1-or-later
#
# The Phosphor libraries that the engine libraries link, built on their own
# from the phosphor-libs commit that cmake/PhosphorEngineLibsDependencies.cmake
# pins: the libraries, their headers and CMake packages, and the layer-shell
# plugin in Qt's plugin directory. nix/package.nix gives the archive of that
# commit as src, and the archives that the commit pins (Luau, jsoncons) as
# archives.
#
# A derivation of its own, so that a change to this repository does not build
# phosphor-libs again, and the Nix job of the shared CI caches it. The package
# links it with -DPHOSPHOR_LIBS_INSTALLED=ON. The tests of phosphor-libs run in
# its own CI, as when this repository builds the tree. The inputs are those
# that the tree found in this repository's build, so the libraries are built
# with the same optional parts.
{
  stdenv,
  cmake,
  ninja,
  pkg-config,
  kdePackages,
  wayland-scanner,
  qt6,
  wayland,
  pipewire,
  vulkan-headers,
  src,
  version,
  archives,
}:

stdenv.mkDerivation {
  pname = "phosphor-libs";
  inherit src version;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    kdePackages.extra-cmake-modules
    wayland-scanner
  ];

  buildInputs = [
    qt6.qtbase
    qt6.qtdeclarative
    qt6.qtshadertools
    qt6.qtsvg
    qt6.qtwayland
    wayland
    # phosphor-audio captures desktop monitor audio with libpipewire.
    pipewire
    # Qt declares QVulkanInstance only with the Vulkan headers present.
    vulkan-headers
    # An optional lookup, so phosphor-shortcuts builds its KGlobalAccel code.
    kdePackages.kglobalaccel
  ];

  # Libraries, and one program in bin/, phosphor-mcp-ipc, which needs no Qt
  # plugin.
  dontWrapQtApps = true;

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
    "-DBUILD_TESTING=OFF"
    # Off, as when the tree is a subproject of this repository's build: the
    # package installer is for an app that installs packages, and needs libarchive.
    "-DPHOSPHOR_LIBS_PACKAGES=OFF"
    "-DPHOSPHOR_DEPS_ARCHIVES=${archives}"
    "-DKDE_INSTALL_QTPLUGINDIR=${placeholder "out"}/${qt6.qtbase.qtPluginPrefix}"
    "-DKDE_INSTALL_QMLDIR=${placeholder "out"}/${qt6.qtbase.qtQmlPrefix}"
  ];
}
