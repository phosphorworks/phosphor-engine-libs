// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "monitorscope.h"

#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/ScreenIdentity.h>

#include <QScreen>

#include <utility>

namespace PhosphorPlacementSettings {

MonitorScope::MonitorScope(std::function<QVariantList()> screens, QObject* parent)
    : QObject(parent)
    , m_screens(std::move(screens))
{
}

QString MonitorScope::scopeScreenName() const
{
    return m_scopeScreenName;
}

void MonitorScope::setScopeScreenName(const QString& name)
{
    if (m_scopeScreenName == name)
        return;
    m_scopeScreenName = name;
    Q_EMIT scopeScreenNameChanged();
}

QVariantList MonitorScope::screens() const
{
    return m_screens();
}

QString MonitorScope::physicalScreenId(const QString& name) const
{
    return PhosphorIdentity::VirtualScreenId::extractPhysicalId(name);
}

QVariantMap MonitorScope::physicalScreenResolution(const QString& screenId) const
{
    QVariantMap result;
    QScreen* screen = PhosphorScreens::ScreenIdentity::findByIdOrName(screenId);
    if (screen) {
        result[QStringLiteral("width")] = screen->geometry().width();
        result[QStringLiteral("height")] = screen->geometry().height();
    }
    return result;
}

void MonitorScope::refreshScreens()
{
    if (!m_scopeScreenName.isEmpty()) {
        // Compare the physical parents on both sides, so that the scope stays
        // when only a virtual child of the same physical screen goes away.
        const QString scopePhysicalId = PhosphorIdentity::VirtualScreenId::extractPhysicalId(m_scopeScreenName);
        bool present = false;
        for (const QVariant& v : m_screens()) {
            const QString name = v.toMap().value(QStringLiteral("name")).toString();
            // Equal names in the common case (both come from the same daemon
            // payload), equal physical parents for virtual siblings, and
            // screensMatch() for a scope that is stored as a connector name
            // while the live name is an EDID id, or the reverse.
            if (name == m_scopeScreenName
                || PhosphorIdentity::VirtualScreenId::extractPhysicalId(name) == scopePhysicalId
                || PhosphorScreens::ScreenIdentity::screensMatch(name, m_scopeScreenName)) {
                present = true;
                break;
            }
        }
        if (!present)
            setScopeScreenName(QString());
    }
    Q_EMIT screensChanged();
}

} // namespace PhosphorPlacementSettings
