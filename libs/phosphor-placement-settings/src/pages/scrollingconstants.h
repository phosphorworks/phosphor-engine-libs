// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QVariantMap>

namespace PhosphorPlacementSettings {

/// The scrolling kind vocabularies, steps and value bounds, from
/// ConfigDefaults. See the definition for what the map holds and why.
/// The composition root gives it to the pages that do not
/// have a ConfigPage yet, and a scrolling ConfigPage gives it as its
/// `scrollingConstants` part.
QVariantMap scrollingConstants();

} // namespace PhosphorPlacementSettings
