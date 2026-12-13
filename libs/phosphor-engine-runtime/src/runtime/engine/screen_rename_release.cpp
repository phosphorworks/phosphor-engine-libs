// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/ScreenRenameRelease.h>

#include <PhosphorEngineRuntime/ScreenRenameHold.h>
#include <PhosphorEngineRuntime/Settings.h>

#include <QMetaObject>

namespace PhosphorEngineRuntime {

ScreenRenameRelease::ScreenRenameRelease(QObject* parent)
    : QObject(parent)
{
}

ScreenRenameRelease& ScreenRenameRelease::of(QObject& owner)
{
    ScreenRenameRelease* release = find(owner);
    if (!release) {
        release = new ScreenRenameRelease(&owner);
    }
    return *release;
}

ScreenRenameRelease* ScreenRenameRelease::find(const QObject& owner)
{
    return owner.findChild<ScreenRenameRelease*>(QString(), Qt::FindDirectChildrenOnly);
}

void ScreenRenameRelease::begin(Settings* settings, QObject* wiring)
{
    // The wiring is taken before the hold opens, because the begin can
    // reload the configuration and build or drop the wiring.
    m_open.append(Open{settings, wiring});
    if (settings) {
        ScreenRenameHold::begin(*settings);
    }
}

void ScreenRenameRelease::finish(QObject* wiring)
{
    if (m_open.isEmpty()) {
        return;
    }
    const Open open = m_open.takeLast();
    if (!open.settings) {
        return;
    }
    // A wiring destroyed since begin() nulls the pointer, so a new wiring at
    // the same address does not match.
    if (!open.wiring.isNull() && open.wiring.data() == wiring) {
        m_owed.append(open.settings);
        scheduleBackstop();
        return;
    }
    ScreenRenameHold::end(*open.settings);
}

void ScreenRenameRelease::releaseFromWiring()
{
    if (m_owed.isEmpty()) {
        return;
    }
    const QPointer<Settings> settings = m_owed.takeFirst();
    if (settings) {
        ScreenRenameHold::end(*settings);
    }
}

void ScreenRenameRelease::releaseOwed()
{
    while (!m_owed.isEmpty()) {
        releaseFromWiring();
    }
}

int ScreenRenameRelease::owed() const
{
    return int(m_owed.size());
}

void ScreenRenameRelease::scheduleBackstop()
{
    // Runs after the emission. It finds nothing owed when the wiring
    // released.
    QMetaObject::invokeMethod(this, &ScreenRenameRelease::releaseOwed, Qt::QueuedConnection);
}

} // namespace PhosphorEngineRuntime
