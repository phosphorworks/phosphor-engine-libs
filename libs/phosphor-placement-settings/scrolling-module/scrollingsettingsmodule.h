// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ControlModule.h>

#include <QMetaObject>
#include <QObject>

#include <cstddef>
#include <memory>
#include <vector>

namespace PhosphorPlacementScrolling {

class ScrollingComposition;

/// Plugin entry point for the `placement-scrolling` control module.
class ScrollingSettingsModule : public QObject, public PhosphorControl::IControlModule
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID PhosphorControlModule_iid FILE "module_metadata.json")
    Q_INTERFACES(PhosphorControl::IControlModule)

public:
    explicit ScrollingSettingsModule(QObject* parent = nullptr);
    ~ScrollingSettingsModule() override;

    void registerInto(PhosphorControl::ModuleContext& context) override;

private:
    struct Entry
    {
        std::unique_ptr<ScrollingComposition> composition;
        QMetaObject::Connection applicationGone;
    };

    void dropRefused();
    void dropApplication(const ScrollingComposition* composition, QObject* application);
    std::unique_ptr<ScrollingComposition> take(std::size_t index);

    std::vector<Entry> m_compositions;
};

} // namespace PhosphorPlacementScrolling
