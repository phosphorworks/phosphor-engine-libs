// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementsettingsmodule.h"

#include "placementcomposition.h"
#include "placementmodulelogging.h"
#include "services/placementhostresolver.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ModuleContext.h>
#include <PhosphorControl/ModuleMetadata.h>

#include <QTimer>

#include <cstddef>
#include <utility>

namespace PhosphorPlacementSettings {

Q_LOGGING_CATEGORY(lcPlacementModule, "phosphor.placementsettings.module")

namespace {

/// Omit every root of the module's local page forest when no placement host is
/// available. Each root omits its local descendants cleanly with no warnings.
void omitAllPages(PhosphorControl::ModuleContext& context)
{
    for (const PhosphorControl::ModulePageMetadata& page : context.metadata().pages) {
        if (page.parent.isEmpty() || !context.metadata().page(page.parent)) {
            context.omitPage(page.id);
        }
    }
}

} // namespace

PlacementSettingsModule::PlacementSettingsModule(QObject* parent)
    : QObject(parent)
{
}

PlacementSettingsModule::~PlacementSettingsModule() = default;

void PlacementSettingsModule::registerInto(PhosphorControl::ModuleContext& context)
{
    dropRefused();
    ResolvedPlacementHost host = resolvePlacementHost();
    if (!host.isValid()) {
        qCDebug(lcPlacementModule) << "No placement host resolved for this session. Omitting all pages.";
        omitAllPages(context);
        return;
    }
    if (host.descriptor.has_value()) {
        qCDebug(lcPlacementModule) << "Resolved placement host" << host.descriptor->id << "at" << host.configPath;
    } else {
        qCDebug(lcPlacementModule) << "Using legacy placement host config at" << host.configPath;
    }
    Entry entry;
    entry.composition = std::make_unique<PlacementComposition>(context, std::move(host), nullptr);
    // The backends that Settings reads belong to the application, so the
    // composition goes with it, at once: a deferred delete would wait for an
    // event loop that may never run again. The application emits destroyed()
    // from its own destructor, so the composition first cuts what connects
    // its objects to the application: their destruction must not call it.
    if (PhosphorControl::ApplicationController* app = context.application()) {
        const PlacementComposition* composition = entry.composition.get();
        entry.applicationGone = connect(app, &QObject::destroyed, this, [this, composition](QObject* application) {
            dropApplication(composition, application);
        });
    }
    m_compositions.push_back(std::move(entry));
    // The host binds or refuses the registration once this call returns.
    QTimer::singleShot(0, this, [this] {
        dropRefused();
    });
}

void PlacementSettingsModule::dropRefused()
{
    std::vector<std::unique_ptr<PlacementComposition>> refused;
    for (std::size_t i = m_compositions.size(); i-- > 0;) {
        const PlacementComposition* composition = m_compositions[i].composition.get();
        // No host reads a refused registration, and the host adopted nothing
        // of it. A composition with no application is never bound either.
        if (!composition->isBound()) {
            refused.push_back(take(i));
        }
    }
    if (!refused.empty()) {
        // The Settings of a bound composition goes in first. A refused
        // composition then finds another Settings installed and leaves it.
        installNewestBound();
    }
}

void PlacementSettingsModule::dropApplication(const PlacementComposition* composition, QObject* application)
{
    for (std::size_t i = 0; i < m_compositions.size(); ++i) {
        if (m_compositions[i].composition.get() == composition) {
            m_compositions[i].composition->detachFrom(application);
            std::unique_ptr<PlacementComposition> gone = take(i);
            // The Settings of a bound composition goes in first. The
            // composition that goes then finds another Settings installed and
            // leaves it.
            installNewestBound();
            return;
        }
    }
}

std::unique_ptr<PlacementComposition> PlacementSettingsModule::take(std::size_t index)
{
    disconnect(m_compositions[index].applicationGone);
    std::unique_ptr<PlacementComposition> composition = std::move(m_compositions[index].composition);
    m_compositions.erase(m_compositions.begin() + static_cast<std::ptrdiff_t>(index));
    return composition;
}

void PlacementSettingsModule::installNewestBound()
{
    for (auto it = m_compositions.rbegin(); it != m_compositions.rend(); ++it) {
        if (it->composition->isBound()) {
            it->composition->installSettings();
            return;
        }
    }
}

} // namespace PhosphorPlacementSettings
