// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "bad_abi_fixture_plugin.h"

#include <cstdlib>

namespace {

// Ends the process if dlopen maps this plugin. Reading Qt metadata runs no
// static constructors, so tests verify ABI mismatch rejection happens pre-dlopen.
struct AbortOnLoad
{
    AbortOnLoad()
    {
        std::abort();
    }
};
const AbortOnLoad abortOnLoad;

} // namespace

BadAbiFixturePlugin::BadAbiFixturePlugin(QObject* parent)
    : QObject(parent)
{
}

PhosphorEngine::PlacementModeDescriptor BadAbiFixturePlugin::descriptor() const
{
    PhosphorEngine::PlacementModeDescriptor desc;
    desc.id = QStringLiteral("bad-abi");
    desc.apiVersion = PhosphorEngine::PlacementModeDescriptor::CurrentApiVersion;
    desc.name = QStringLiteral("Bad ABI Fixture");
    return desc;
}

std::unique_ptr<PhosphorEngine::PlacementEngineBase>
BadAbiFixturePlugin::createEngine(const PhosphorEngine::PlacementModeServices&, QObject*) const
{
    return nullptr;
}
