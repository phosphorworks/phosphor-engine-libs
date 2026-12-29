// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The placement settings module is a client of the engine runtime's settings
// model (namespace PhosphorEngineRuntime) and the shared control core
// (namespace PhosphorPlacementControlCore). Its own code (namespace
// PhosphorPlacementSettings) names their types, services and settings without
// the qualifier. A name that the module declares itself still wins.

namespace PhosphorEngineRuntime {
}

namespace PhosphorPlacementControlCore {
}

namespace PhosphorPlacementSettings {
using namespace PhosphorEngineRuntime;
using namespace PhosphorPlacementControlCore;
} // namespace PhosphorPlacementSettings
