// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

namespace PhosphorPlacementIpc {

/// The columns of a screen that scrolls.
class StripTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit StripTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonObject get(const QString& screen = {});
    Q_INVOKABLE QJsonObject focus(int column, const QString& screen = {});
    Q_INVOKABLE QJsonObject focusStep(int delta, const QString& screen = {});
    Q_INVOKABLE QJsonObject moveColumn(int from, int to, const QString& screen = {});
    Q_INVOKABLE QJsonObject moveToTab(const QString& windowId, int column);
    Q_INVOKABLE QJsonObject scroll(int delta, const QString& screen = {});
    Q_INVOKABLE QJsonObject scrollPixels(int pixels, const QString& screen = {});
    Q_INVOKABLE QJsonObject toggleMaximizeToEdges(const QString& windowId);
    Q_INVOKABLE QJsonObject toggleMaximizeColumn(const QString& windowId);
    Q_INVOKABLE QJsonObject link(const QString& windowId, int delta);
    Q_INVOKABLE QJsonObject unlink(const QString& windowId);

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    void refresh() override;
    /// Reads the strips that can have changed, and the one of @p asked.
    void refresh(const QString& asked);

    /// Fails the call for another number than 1 and -1.
    bool checkDelta(int delta);
    /// The answer of an action with a screen.
    QJsonObject place(const QString& screen, const Outcome<void>& outcome, int column = -1);
    /// Does @p action with the ID that the engine has for the window.
    template<typename Action>
    QJsonObject withWindow(const QString& windowId, Action action);

    /// The strip of @p screen, which scrolls.
    [[nodiscard]] QJsonObject stripOf(const QString& screen) const;

    // What the last events told, by screen.
    QHash<QString, QJsonObject> m_known;
    // The screens with a change since, and whether any strip can have one.
    QSet<QString> m_changed;
    bool m_isAnyChanged = false;
};

} // namespace PhosphorPlacementIpc
