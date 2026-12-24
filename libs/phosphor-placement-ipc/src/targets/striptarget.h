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

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    void refresh() override;
    /// Reads the strips that can have changed, and the one of @p asked.
    void refresh(const QString& asked);

    /// The strip of @p screen, which scrolls.
    [[nodiscard]] QJsonObject stripOf(const QString& screen) const;

    // What the last events told, by screen.
    QHash<QString, QJsonObject> m_known;
    // The screens with a change since, and whether any strip can have one.
    QSet<QString> m_changed;
    bool m_isAnyChanged = false;
};

} // namespace PhosphorPlacementIpc
