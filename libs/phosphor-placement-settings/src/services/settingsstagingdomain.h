// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/StagingDomain.h>
#include <QPointer>

namespace PhosphorPlacementSettings {

class PageRegistry;
class SettingsSession;

/// PhosphorControl::StagingDomain that wraps SettingsSession's existing
/// save()/load() lifecycle so the framework's UnsavedChangesFooter can
/// trigger them.
///
/// The module tracks dirty state centrally, in the dirty marks of
/// PageRegistry. This domain applies and discards the whole session when the
/// ApplicationController applies or discards. Each ConfigPage reports the
/// dirty mark of its own page from the session, and its apply and discard only
/// answer. A PageAdapter reports clean.
class SettingsStagingDomain : public PhosphorControl::StagingDomain
{
    Q_OBJECT

public:
    SettingsStagingDomain(SettingsSession* session, PageRegistry* pages, QObject* parent = nullptr);
    ~SettingsStagingDomain() override;

    bool isDirty() const override;
    void apply() override;
    void discard() override;

private:
    QPointer<SettingsSession> m_session;
    /// Last value of isDirty() observed by the dirtyPagesChanged
    /// forwarder lambda. Used to gate the framework-facing dirtyChanged
    /// emit so per-page transitions that do not flip the global
    /// needsSave() bool do not spuriously re-fire it.
    bool m_lastDirty = false;
    /// Re-entrancy guard for apply()/discard(). A second invocation
    /// while the session's save()/load() is still flushing would
    /// run against stale staging state. Short-circuit until the
    /// outer call returns.
    bool m_inFlight = false;
};

} // namespace PhosphorPlacementSettings
