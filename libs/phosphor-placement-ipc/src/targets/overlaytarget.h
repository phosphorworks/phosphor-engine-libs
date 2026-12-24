// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace PhosphorPlacementIpc {

/// The picture of the zones on a screen.
class OverlayTarget : public EngineTarget
{
    Q_OBJECT
public:
    using EngineTarget::EngineTarget;

    Q_INVOKABLE QJsonObject show(const QString& screen = {});
    Q_INVOKABLE void hide();
    Q_INVOKABLE void highlight(const QStringList& zones);

    void connectionClosed(quint64 connection) override;
    void releaseAll() override;

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

private:
    void refresh() override
    {
    }

    // The connection that highlights zones.
    std::optional<quint64> m_highlighter;
    // The overlay forgets them while it is hidden.
    QStringList m_highlighted;
};

} // namespace PhosphorPlacementIpc
