// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <memory>

#include <PhosphorTiles/AlgorithmRegistry.h>

namespace PhosphorPlacementSettings::TestHelpers {

/// Test-process AlgorithmRegistry (shared).
///
/// AlgorithmRegistry::instance() was removed when the engines moved to
/// per-process registry ownership for plugin-friendly architecture.
/// Most tests just need *some* registry across factory calls so engines
/// built in different test cases see the same built-in catalog without
/// paying the cost of re-registering the (sizeable) built-ins per test.
/// This Meyer-style local serves that purpose. Production code
/// injects its own registry per composition root and never uses this.
///
/// @warning State is shared across ALL tests in a single test-binary
/// run. Tests that call @c registerAlgorithm / @c unregisterAlgorithm
/// leak that mutation into subsequent tests. If your test mutates the
/// registry (registers custom algorithms, changes preview params),
/// prefer @ref scopedRegistry to get a fresh instance that is torn
/// down when the unique_ptr leaves scope.
inline PhosphorTiles::AlgorithmRegistry* testRegistry()
{
    static PhosphorTiles::AlgorithmRegistry s_registry;
    return &s_registry;
}

/// Per-test AlgorithmRegistry.
///
/// Use this when your test mutates the registry (register/unregister
/// custom algorithms, set preview params). The returned instance is
/// owned by the caller and torn down at scope end, so mutations do NOT
/// leak into subsequent tests. Carries the full built-in catalog like
/// @ref testRegistry (registration runs automatically in the ctor).
///
/// Prefer @ref testRegistry for read-only tests to avoid the built-in
/// re-registration cost.
inline std::unique_ptr<PhosphorTiles::AlgorithmRegistry> scopedRegistry()
{
    return std::make_unique<PhosphorTiles::AlgorithmRegistry>();
}

} // namespace PhosphorPlacementSettings::TestHelpers
