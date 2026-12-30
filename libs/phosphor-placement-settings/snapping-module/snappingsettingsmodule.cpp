// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "snappingsettingsmodule.h"

#include "snappingcomposition.h"
#include "snappingmodulelogging.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ModuleContext.h>
#include <PhosphorControl/ModuleMetadata.h>
#include <PhosphorPlacementControlCore/PlacementHostResolver.h>

#include <QTimer>

#include <utility>

namespace PhosphorPlacementSnapping {

Q_LOGGING_CATEGORY(lcSnappingModule, "phosphor.placement.snapping.module")

namespace {

void omitAllPages(PhosphorControl::ModuleContext& context)
{
    for (const PhosphorControl::ModulePageMetadata& page : context.metadata().pages) {
        if (page.parent.isEmpty() || !context.metadata().page(page.parent)) {
            context.omitPage(page.id);
        }
    }
}

} // namespace

SnappingSettingsModule::SnappingSettingsModule(QObject* parent)
    : QObject(parent)
{
}

SnappingSettingsModule::~SnappingSettingsModule() = default;

void SnappingSettingsModule::registerInto(PhosphorControl::ModuleContext& context)
{
    dropRefused();
    PhosphorPlacementControlCore::ResolvedPlacementHost host = PhosphorPlacementControlCore::resolvePlacementHost();
    if (!host.isValid()) {
        qCDebug(lcSnappingModule) << "No placement host resolved for this session. Omitting snapping pages.";
        omitAllPages(context);
        return;
    }

    Entry entry;
    entry.composition = std::make_unique<SnappingComposition>(context, std::move(host), nullptr);
    if (PhosphorControl::ApplicationController* app = context.application()) {
        const SnappingComposition* composition = entry.composition.get();
        entry.applicationGone = connect(app, &QObject::destroyed, this, [this, composition](QObject* application) {
            dropApplication(composition, application);
        });
    }
    m_compositions.push_back(std::move(entry));
    QTimer::singleShot(0, this, [this] {
        dropRefused();
    });
}

void SnappingSettingsModule::dropRefused()
{
    for (std::size_t i = m_compositions.size(); i-- > 0;) {
        if (!m_compositions[i].composition->isBound()) {
            (void)take(i);
        }
    }
}

void SnappingSettingsModule::dropApplication(const SnappingComposition* composition, QObject* application)
{
    for (std::size_t i = 0; i < m_compositions.size(); ++i) {
        if (m_compositions[i].composition.get() == composition) {
            m_compositions[i].composition->detachFrom(application);
            (void)take(i);
            return;
        }
    }
}

std::unique_ptr<SnappingComposition> SnappingSettingsModule::take(std::size_t index)
{
    disconnect(m_compositions[index].applicationGone);
    std::unique_ptr<SnappingComposition> composition = std::move(m_compositions[index].composition);
    m_compositions.erase(m_compositions.begin() + static_cast<std::ptrdiff_t>(index));
    return composition;
}

} // namespace PhosphorPlacementSnapping
