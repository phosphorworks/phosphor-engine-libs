// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

// The placement settings module is a client of the engine runtime's settings
// model (namespace PhosphorEngineRuntime). Its own code (namespace
// PhosphorPlacementSettings) names the runtime's types, services and settings
// without the qualifier. A name that the module declares itself still wins
// over a name of the runtime.

namespace PhosphorEngineRuntime {
}

namespace PhosphorPlacementSettings {
using namespace PhosphorEngineRuntime;
}
