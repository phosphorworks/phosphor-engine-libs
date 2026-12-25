// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

namespace PhosphorPlacementIpc {

/// Which layout and which mode each screen has.
class AssignmentsTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit AssignmentsTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonArray list();
    Q_INVOKABLE QJsonArray states();
    Q_INVOKABLE QJsonObject resolve(const QString& screen = {}, int desktop = 0, const QString& activity = {});
    Q_INVOKABLE QJsonObject apply(const QJsonArray& changes, bool sessionOnly = false);
    Q_INVOKABLE QJsonObject choose(const QString& screen, int desktop, const QString& activity, const QString& mode,
                                   const QString& layout = {});
    Q_INVOKABLE QJsonObject slots();
    Q_INVOKABLE QJsonObject setSlots(const QJsonArray& changes);
    Q_INVOKABLE QJsonObject applySlot(const QString& mode, int slot, const QString& screen = {});

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);
    void slotsChanged(const QJsonObject& change);

private:
    void refresh() override;
    void refreshAwaited() override;
    void refreshAssignments();
    void refreshSlots();
    QList<AssignmentInfo> assignments() const;
    AssignmentInfo inEffect(const QString& screen, int desktop, const QString& activity) const;
    QHash<QString, QByteArray> contents() const;
    QJsonObject slotLists() const;
    /// The number of tiles on each desktop of each screen, or -1 without a layout.
    QList<int> tileCounts() const;

    // For each screen, its assignments and the ones in effect on the desktops.
    QHash<QString, QByteArray> m_known;
    QJsonObject m_knownSlots;
    // A rule can depend on it.
    QList<int> m_knownTileCounts;
    // Whether something other than the tiles changed since the last read.
    bool m_isChanged = false;
    bool m_areSlotsChanged = false;
    qint64 m_revision = 0;
    qint64 m_slotRevision = 0;
};

} // namespace PhosphorPlacementIpc
