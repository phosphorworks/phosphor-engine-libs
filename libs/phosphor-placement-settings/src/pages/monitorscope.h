// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace PhosphorPlacementSettings {

/// The monitor that the per-monitor cards edit, and the screens to pick it
/// from. One object is shared by every per-monitor page as its `scope` part
/// (ConfigPage::parts), so a monitor picked on one card stays picked on every
/// card and page.
///
/// The scope is a physical screen id, or empty for "All Monitors". It is
/// plain UI state, not a setting, and is not saved. When the screen in scope
/// goes away, the scope goes back to "All Monitors".
class MonitorScope : public QObject
{
    Q_OBJECT

    /// The screen in scope, or empty for "All Monitors".
    Q_PROPERTY(QString scopeScreenName READ scopeScreenName WRITE setScopeScreenName NOTIFY scopeScreenNameChanged)
    /// The screens of the daemon, each a map with a "name".
    Q_PROPERTY(QVariantList screens READ screens NOTIFY screensChanged)

public:
    /// @p screens gives the current screen list.
    explicit MonitorScope(std::function<QVariantList()> screens, QObject* parent = nullptr);

    QString scopeScreenName() const;
    void setScopeScreenName(const QString& name);

    QVariantList screens() const;

    /// The physical screen id of @p name: the id itself for a physical
    /// screen, and the id of the parent for a virtual screen.
    Q_INVOKABLE QString physicalScreenId(const QString& name) const;
    /// The size of the physical screen @p screenId, as `{ width, height }`.
    /// Empty when no such screen is connected.
    Q_INVOKABLE QVariantMap physicalScreenResolution(const QString& screenId) const;

    /// Call when the screen list changed. When the screen in scope is gone,
    /// the scope goes back to "All Monitors" before screensChanged() is
    /// emitted, so a receiver of screensChanged() reads the new scope.
    void refreshScreens();

Q_SIGNALS:
    void scopeScreenNameChanged();
    void screensChanged();

private:
    std::function<QVariantList()> m_screens;
    QString m_scopeScreenName;
};

} // namespace PhosphorPlacementSettings
