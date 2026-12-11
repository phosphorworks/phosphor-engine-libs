// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorengineruntime_export.h"

#include <QString>

#include <optional>

namespace PhosphorEngine {
class WindowRegistry;
}

namespace PhosphorEngineRuntime {

// The tag that an app gives each window of a registry (xdg-toplevel-tag-v1),
// kept beside PhosphorEngine::WindowMetadata. WindowTracker::setWindowMetadata
// writes it from the windowTag metadata key, and the rule query reads it as
// the registered field PhosphorEngineRules::MatchField::WindowTag. A tag goes
// when its window leaves the registry, and all of them go with the registry.

/// Set the tag of @p instanceId, or clear it when @p tag has no value (the
/// compositor did not report one). Returns true when the stored tag changed.
PHOSPHORENGINERUNTIME_EXPORT bool setWindowTag(PhosphorEngine::WindowRegistry* registry, const QString& instanceId,
                                               const std::optional<QString>& tag);

/// The tag of @p instanceId. No value when the compositor reported none.
/// Otherwise the app's tag, which is empty when the app gives none.
PHOSPHORENGINERUNTIME_EXPORT std::optional<QString> windowTag(const PhosphorEngine::WindowRegistry* registry,
                                                              const QString& instanceId);

} // namespace PhosphorEngineRuntime
