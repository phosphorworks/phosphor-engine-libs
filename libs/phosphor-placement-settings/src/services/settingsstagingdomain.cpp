// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "settingsstagingdomain.h"
#include "services/pageregistry.h"
#include "placementsettingsnamespace.h"

#include "services/settingssession.h"
#include "services/pageregistry.h"

#include <PhosphorEngineRuntime/Logging.h>

#include <QDebug>
#include <QScopeGuard>

#include <memory>

namespace PhosphorPlacementSettings {

SettingsStagingDomain::SettingsStagingDomain(SettingsSession* session, PageRegistry* pages, QObject* parent)
    : PhosphorControl::StagingDomain(parent)
    , m_session(session)
{
    if (!m_session) {
        // Programmer error. A SettingsStagingDomain without a
        // session stays permanently clean and apply/discard
        // no-op. The framework would still happily register it and
        // wire dirtyChanged through, just to a domain that can
        // never transition. Warn loudly so the bug surfaces.
        qCWarning(lcCore) << "PhosphorPlacementSettings::SettingsStagingDomain: constructed with null SettingsSession —"
                          << "apply/discard/isDirty will be permanently no-op.";
        return;
    }
    // PageRegistry emits dirtyPagesChanged whenever the dirty marks
    // change, but the global needsSave() bool only flips between
    // empty/non-empty dirty-page sets. Forwarding dirtyPagesChanged
    // directly would re-fire StagingDomain::dirtyChanged for every
    // per-page transition, prompting ApplicationController to
    // recompute its global dirty flag and re-render the footer for
    // changes the global flag did not actually see.
    m_lastDirty = isDirty();
    connect(pages, &PageRegistry::dirtyPagesChanged, this, [this]() {
        const bool currentDirty = isDirty();
        if (currentDirty == m_lastDirty) {
            return;
        }
        m_lastDirty = currentDirty;
        Q_EMIT dirtyChanged();
    });
}

SettingsStagingDomain::~SettingsStagingDomain() = default;

bool SettingsStagingDomain::isDirty() const
{
    return m_session && m_session->needsSave();
}

void SettingsStagingDomain::apply()
{
    if (!m_session || m_inFlight) {
        // m_inFlight short-circuits a re-entrant Apply (e.g. user clicks
        // Apply twice during the singleShot reset window of save()'s
        // m_saving flag). The second save would run against stale staging
        // state still mid-flush by the first.
        //
        // Synchronously emit applyResult so the framework's async
        // completion tracker (ApplicationController::applyAllAsync)
        // doesn't wait forever on a domain that refused the call.
        Q_EMIT applyResult(false,
                           m_session ? QStringLiteral("Apply already in flight") : QStringLiteral("No session wired"));
        return;
    }
    m_inFlight = true;
    // Hook savingFinished BEFORE save(), because save() drives a singleShot(0,
    // …) inside SettingsSession to drain queued daemon broadcasts,
    // and emits savingFinished from inside that singleShot. Releasing
    // m_inFlight on save() return (the prior pattern) raced the
    // daemon-broadcast drain and let a second Apply land while the
    // first was still being unwound.
    //
    // Connection-leak prevention: the destroyed() Qt::SingleShotConnection
    // never auto-disconnects on a normal apply() (destroyed only fires
    // once at end-of-life, NOT when savingFinished fires). Without
    // explicit cleanup, every apply() that completes via
    // savingFinished would leak ONE destroyed-handler connection that
    // stays live until the session dies. We track the destroyed
    // connection via a `Connection` captured by the savingFinished
    // lambda. The lambda explicitly disconnects it after handling
    // the result so successful applies don't accumulate connections.
    //
    // The `settled` shared flag is the back-stop for the cross-
    // connection idempotency invariant: if destroyed somehow fires
    // first (the session dies during save()'s singleShot delay), the
    // savingFinished lambda (which fires later from the queued
    // singleShot) sees `*settled == true` and bails. The
    // shared_ptr<bool> outlives BOTH lambdas until both have run or
    // been disconnected.
    //
    // On the destroyed-mid-batch defensive branch: under the current
    // ownership invariant (SettingsStagingDomain is a QObject-child
    // of m_app, and the composition root destroys m_app BEFORE the
    // session that it declares earlier emits `destroyed()`), this
    // branch is unreachable. The staging domain is gone by the time
    // the session's destroyed signal fires, so the connection's
    // receiver is already dead and Qt auto-disconnects. Kept as
    // documented-unreachable defense: if a future refactor inverts
    // the ownership (e.g. the session owning the domain, or the domain
    // hoisted to a different parent chain), the destroyed branch
    // remains the correct cleanup path. Removing the branch would
    // make the future refactor a silent latent bug.
    //
    // Exception safety: applyGuard cleans up m_inFlight + both
    // connections if save() throws. The normal path dismisses the
    // guard before returning so cleanup runs exactly once.
    auto settled = std::make_shared<bool>(false);
    auto destroyedConn = std::make_shared<QMetaObject::Connection>();
    auto savingConn = std::make_shared<QMetaObject::Connection>();
    *savingConn = connect(
        m_session, &SettingsSession::savingFinished, this,
        [this, settled, destroyedConn]() {
            if (*settled)
                return;
            *settled = true;
            // Disconnect the still-live destroyed guard so it doesn't
            // accumulate one entry per apply() over the session.
            if (*destroyedConn)
                QObject::disconnect(*destroyedConn);
            m_inFlight = false;
            const bool ok = m_session && !m_session->needsSave();
            Q_EMIT applyResult(ok, ok ? QString() : QStringLiteral("One or more settings failed to save"));
        },
        Qt::SingleShotConnection);
    *destroyedConn = connect(
        m_session, &QObject::destroyed, this,
        [this, settled, savingConn]() {
            if (*settled)
                return;
            *settled = true;
            if (*savingConn)
                QObject::disconnect(*savingConn);
            m_inFlight = false;
            Q_EMIT applyResult(false, QStringLiteral("Controller destroyed before save completed"));
        },
        Qt::SingleShotConnection);
    auto applyGuard = qScopeGuard([this, savingConn, destroyedConn]() {
        if (*savingConn)
            QObject::disconnect(*savingConn);
        if (*destroyedConn)
            QObject::disconnect(*destroyedConn);
        m_inFlight = false;
    });
    m_session->save();
    applyGuard.dismiss();
}

void SettingsStagingDomain::discard()
{
    if (!m_session || m_inFlight) {
        Q_EMIT discardResult(
            false, m_session ? QStringLiteral("Discard already in flight") : QStringLiteral("No session wired"));
        return;
    }
    m_inFlight = true;
    // Clear m_inFlight BEFORE the emit so a slot connected to
    // discardResult can re-enter apply()/discard() without tripping
    // the "already in flight" rejection. The qScopeGuard is the
    // exception-path back-stop: if load() throws, m_inFlight resets
    // anyway.
    bool loadCompleted = false;
    auto guard = qScopeGuard([this, &loadCompleted]() {
        if (!loadCompleted)
            m_inFlight = false;
    });
    m_session->load();
    loadCompleted = true;
    m_inFlight = false;
    Q_EMIT discardResult(true, QString());
}

} // namespace PhosphorPlacementSettings
