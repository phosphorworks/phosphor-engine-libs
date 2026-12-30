// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ControlModule.h>

#include <QMetaObject>
#include <QObject>

#include <cstddef>
#include <memory>
#include <vector>

namespace PhosphorPlacementSnapping {

class SnappingComposition;

/// Plugin entry point for the `placement-snapping` control module.
class SnappingSettingsModule : public QObject, public PhosphorControl::IControlModule
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PhosphorControlModule_iid FILE "module_metadata.json")
    Q_INTERFACES(PhosphorControl::IControlModule)

public:
    explicit SnappingSettingsModule(QObject* parent = nullptr);
    ~SnappingSettingsModule() override;

    void registerInto(PhosphorControl::ModuleContext& context) override;

private:
    struct Entry
    {
        std::unique_ptr<SnappingComposition> composition;
        QMetaObject::Connection applicationGone;
    };

    void dropRefused();
    void dropApplication(const SnappingComposition* composition, QObject* application);
    std::unique_ptr<SnappingComposition> take(std::size_t index);

    std::vector<Entry> m_compositions;
};

} // namespace PhosphorPlacementSnapping
