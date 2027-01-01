// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Per-page dirty tracking of SettingsSession: the value truth of each
// page and the hooks that turn settings changes into dirty marks.
//   * onSettings/ExternalSettingsChanged, onSettingsApplied,
//     adoptExternalConfigKeepingEdits: NOTIFY → dirty / reload hooks
//   * maybeDrainPendingExternalReload: adopt a reload deferred while dirty
//   * setNeedsSave / isPageDirty: the dirty marks and the value truth
//   * reconcilePagesDirty / reconcilePageDirty / reconcileRuleBackedDirty:
//     re-attribute the marks from the value-based truth
//
// The active page, the mode, the marks themselves and the external-edit
// stack are PageRegistry's (services/pageregistry.h). Per-page Reset/Discard
// is the sibling settingssession_pagereset.cpp; the page-class predicates
// and shared-domain key lists both halves use live in
// pages/pagekeys.h.

#include "settingssession.h"
#include "placementsettingsnamespace.h"

#include "pages/animationpagescope.h"
#include "pages/decorationpagescope.h"
#include "pages/pagekeys.h"
#include "pages/pagetopology.h"
#include "pages/animationspagecontroller.h"
#include "pages/placementorder.h"
#include "pages/virtualscreenstaging.h"
#include "rules/rulecontroller.h"
#include "services/pageregistry.h"
#include "services/stagingservice.h"
#include "utils/placementipcclient.h"

#include <PhosphorEngineRuntime/ConfigMigrationHost.h>

#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorAnimation/ShaderProfileTree.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorSurface/DecorationProfileTree.h>

#include <PhosphorEngineRuntime/SettingsSchema.h>

#include <QDebug>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>
#include <QVariantMap>

namespace PhosphorPlacementSettings {

void SettingsSession::onSettingsPropertyChanged()
{
    // isAnnouncingPaletteChange(): a runtime ApplicationPaletteChange
    // (Settings::eventFilter) fires the zone-color NOTIFYs for the colors
    // that follow the palette, but it is palette-driven, not a user edit, and
    // writes nothing. Flipping needsSave here would show a phantom
    // unsaved-changes footer on every theme switch.
    //
    // isAnnouncingReload(): values adopted from disk by an edit-preserving
    // reload, including one run from inside a composite setter, are someone
    // else's change, not an edit made here.
    if (!m_saving && !loading() && !m_s.settings->isAnnouncingPaletteChange() && !m_s.settings->isAnnouncingReload()) {
        // A setter can read the file first and find each screen edit saved there.
        if (m_s.pages->valueBlindDirty() && !m_s.settings->hasUnsavedScreenEdits()) {
            m_s.pages->clearValueBlindDirty();
        }
        markSettingEdited(/*canWait=*/!m_s.pages->valueBlindDirty());
        // A value edited BACK to its committed state would otherwise strand
        // its page in the dirty marks forever (nothing else reconciles on a
        // plain change), leaving needsSave() true with every badge clean and
        // maybeDrainPendingExternalReload() permanently bailing on a deferred
        // external reload. Reconcile the dirty set against value truth,
        // coalesced through a queued single-shot so a slider drag's NOTIFY
        // burst pays one reconcile per event-loop turn, not one per tick.
        // Pages with no value/staging-based branch fall through isPageDirty
        // to their dirty mark, so the reconcile keeps them; the
        // one blind spot is a MANIFEST page dirtied by an edit its manifest
        // cannot see (the per-screen overrides), which the value-blind
        // latch below suspends the reconcile for entirely. Clearing such a
        // page would silently drop the unsaved edit and un-park a deferred
        // external reload over it.
        scheduleDirtyReconcile();
    }
}

void SettingsSession::onValueBlindSettingsChanged()
{
    // A per-screen override edit: dirties like any other change, but its
    // value lives outside every page manifest, so value-based reconciliation
    // cannot see it. Latch the reconcile off until the next clean transition
    // (save / discard / an emptied dirty set clears the latch), or until the
    // edit is set back, rather than let it clear a page whose edit is real but
    // manifest-invisible. Latched AFTER the mark and only when something is
    // actually tracked, so the virtual-node early return of markEdited()
    // cannot strand the latch with an empty dirty set.
    if (!m_saving && !loading() && !m_s.settings->isAnnouncingPaletteChange() && !m_s.settings->isAnnouncingReload()) {
        markSettingEdited(/*canWait=*/false);
        if (m_s.settings->hasUnsavedScreenEdits()) {
            m_s.pages->setValueBlindDirty();
        } else {
            m_s.pages->clearValueBlindDirty();
            scheduleDirtyReconcile();
        }
    }
}

void SettingsSession::scheduleDirtyReconcile()
{
    if (m_s.pages->valueBlindDirty() || m_dirtyReconcileQueued) {
        return;
    }
    m_dirtyReconcileQueued = true;
    QTimer::singleShot(0, this, [this]() {
        m_dirtyReconcileQueued = false;
        if (m_saving || loading() || m_s.pages->valueBlindDirty()) {
            return;
        }
        // A copy: reconcilePagesDirty changes the marks while it iterates
        // its argument.
        reconcilePagesDirty(m_s.pages->markedPages());
    });
}

void SettingsSession::onExternalSettingsChanged()
{
    if (m_saving) {
        return;
    }
    // Compare disk against our committed baseline first. With async file
    // watching in the daemon, the daemon's settingsChanged broadcast for our
    // own Save arrives ~100 ms later after m_saving is already false. When
    // disk matches our committed baseline, adoptExternalConfigKeepingEdits()
    // keeps any newly staged local edits intact and returns false so the echo
    // is a complete no-op.
    if (!adoptExternalConfigKeepingEdits()) {
        return;
    }
    // With unsaved edits on any page, defer the non-config full reload (rules,
    // layouts, staging) until the next clean transition so local staged edits
    // are not discarded.
    if (needsSave()) {
        qCInfo(lcCore) << "External settings change: adopting untouched keys, unsaved local edits kept";
        m_pendingExternalReload = true;
        return;
    }
    reloadCleanExternalState();
}

void SettingsSession::onSettingsApplied(const QJsonObject& payload, bool fromStatusCatchUp)
{
    const QString file = payload.value(QLatin1StringView("file")).toString();
    if (file.isEmpty()) {
        return;
    }
    const QString hash = payload.value(QLatin1StringView("hash")).toString();
    const QJsonArray rawErrors = payload.value(QLatin1StringView("errors")).toArray();

    QVariantList errors;
    bool unreadable = false;
    for (const QJsonValue& value : rawErrors) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject entry = value.toObject();
        const QString reason = entry.value(QLatin1StringView("reason")).toString();
        if (reason != QLatin1StringView("refused") && reason != QLatin1StringView("changed")
            && reason != QLatin1StringView("unreadable")) {
            continue;
        }
        const QString key = entry.value(QLatin1StringView("key")).toString();
        if (reason == QLatin1StringView("unreadable")) {
            unreadable = true;
        }
        errors.append(QVariantMap{{QStringLiteral("key"), key}, {QStringLiteral("reason"), reason}});
    }

    const QString ownConfigName = QFileInfo(m_s.settings->configFilePath()).fileName();
    if (file == ownConfigName && !unreadable) {
        // Any readable apply for config.json (even one with refused/changed keys)
        // clears configUnreadable and detects newly quarantined copies.
        if (m_s.settings->configUnreadable()) {
            recoverReadableConfig();
        }
        // SettingsTarget::refreshValues() omits Editor.* keys, so settings.changed
        // never fires for Editor.*-only edits. Live settings.applied carries the
        // new file hash, so reload untouched keys when disk moved past baseline.
        if (!fromStatusCatchUp) {
            onExternalSettingsChanged();
        }
    }

    if (errors.isEmpty()) {
        m_lastAppliedErrorKey.remove(file);
        return;
    }

    const QString signature =
        hash + QLatin1Char('|') + QString::fromUtf8(QJsonDocument(rawErrors).toJson(QJsonDocument::Compact));
    if (m_lastAppliedErrorKey.value(file) == signature) {
        return;
    }
    m_lastAppliedErrorKey.insert(file, signature);

    qCWarning(lcCore) << "Placement host reported settings.applied errors for" << file << "count:" << errors.size();
    if (unreadable && file == ownConfigName) {
        adoptExternalConfigKeepingEdits();
    }
    Q_EMIT settingsApplyFailed(file, errors);
}

void SettingsSession::reloadCleanExternalState()
{
    // No page of the module owns a key of the host, so an unsaved edit of
    // one marks no page. The host's extension stages it. Keep it across the
    // full reload: write it again over the value from disk, where it reads
    // as unsaved against the new baseline.
    QList<std::pair<Settings::ConfigKey, QVariant>> hostEdits;
    for (const auto& [group, key] : PhosphorEngineRuntime::hostSchemaKeys()) {
        if (m_s.settings->isKeyModified(group, key)) {
            hostEdits.append({{group, key}, m_s.settings->hostValue(group, key)});
        }
    }
    load();
    for (const auto& [groupKey, value] : std::as_const(hostEdits)) {
        m_s.settings->setHostValue(groupKey.first, groupKey.second, value);
    }
}

void SettingsSession::recoverReadableConfig()
{
    if (!m_s.settings->configUnreadable()) {
        return;
    }
    adoptExternalConfigKeepingEdits();
    if (m_s.settings->configUnreadable()) {
        return;
    }
    // Readable now, either because the user repaired it or because the
    // daemon's migration moved it aside. Only the second leaves a quarantine
    // copy that was not there when the file was found unreadable, and then
    // nothing else says where the old file went.
    if (!m_s.settings->usesConfigMigrationHost()) {
        return;
    }
    const QHash<QString, QDateTime> copies = quarantineCopyStamps(m_s.settings->configFilePath());
    const QStringList names = hostQuarantineCopies(m_s.settings->configFilePath());
    for (auto it = names.crbegin(); it != names.crend(); ++it) {
        // New by name, or by change time: a copy the user removed frees its
        // name, and the next quarantine reuses it.
        const auto before = m_quarantineCopiesWhenUnreadable.constFind(*it);
        if (before == m_quarantineCopiesWhenUnreadable.constEnd() || before.value() != copies.value(*it)) {
            Q_EMIT configQuarantined(*it);
            break;
        }
    }
}

void SettingsSession::fetchSettingsStatus()
{
    const quint64 gen = ++m_statusGen;
    if (!m_ipc || !m_ipc->isConnected()) {
        return;
    }
    m_ipc->call(PhosphorPlacementIpc::Target::Settings, QLatin1StringView("status"), {}, this,
                [this, gen](const PhosphorIpc::IpcReply& reply) {
                    if (gen != m_statusGen || reply.isError() || !reply.result.isObject()) {
                        return;
                    }
                    const QJsonArray applied = reply.result.toObject().value(QLatin1StringView("applied")).toArray();
                    for (const QJsonValue& entry : applied) {
                        if (entry.isObject()) {
                            onSettingsApplied(entry.toObject(), /*fromStatusCatchUp=*/true);
                        }
                    }
                });
}

void SettingsSession::onDaemonReady()
{
    recoverReadableConfig();
    fetchSettingsStatus();
}

QHash<QString, QDateTime> SettingsSession::quarantineCopyStamps(const QString& configPath)
{
    // The change time moves on a rename, which is how a quarantine copy is
    // made, so it tells a reused name from the old copy that held it.
    QHash<QString, QDateTime> stamps;
    const QStringList copies = hostQuarantineCopies(configPath);
    for (const QString& copy : copies) {
        stamps.insert(copy, QFileInfo(copy).metadataChangeTime());
    }
    return stamps;
}

bool SettingsSession::adoptExternalConfigKeepingEdits()
{
    bool moved = false;
    {
        // Held across the reload: its NOTIFYs are adoption, not user edits.
        const ScopedFlag loadingScope(m_loading);
        moved = m_s.settings->adoptExternalChanges();
    }
    // An adopted value can make a local edit equal its new baseline, so let
    // value truth re-decide which pages are still dirty.
    if (moved) {
        if (!m_s.settings->hasUnsavedScreenEdits()) {
            m_s.pages->clearValueBlindDirty();
        }
        scheduleDirtyReconcile();
    }
    return moved;
}

void SettingsSession::refreshConfigUnreadable()
{
    const bool unreadable = m_s.settings->configUnreadable();
    const bool waits = m_s.settings->configWaitsForConversion();
    if (m_configUnreadable != unreadable || m_configWaitsForConversion != waits) {
        const bool isNew = m_configUnreadable != unreadable;
        m_configUnreadable = unreadable;
        m_configWaitsForConversion = waits;
        if (unreadable && isNew) {
            m_quarantineCopiesWhenUnreadable = m_s.settings->usesConfigMigrationHost()
                ? quarantineCopyStamps(m_s.settings->configFilePath())
                : QHash<QString, QDateTime>{};
        }
        Q_EMIT configUnreadableChanged();
    }
}

void SettingsSession::setNeedsSave(bool needs)
{
    // Mark the page that the edit belongs to, or clear every mark. An edit
    // with no page to mark (the host shows another module) falls back to the
    // value truth of every page, so that it is not lost.
    if (needs) {
        m_s.pages->markEdited([this](const QString& page) {
            return isPageDirty(page);
        });
    } else {
        m_s.pages->clearDirty();
    }
}

void SettingsSession::maybeDrainPendingExternalReload()
{
    if (!m_pendingExternalReload || needsSave() || m_saving || loading()) {
        return;
    }
    m_pendingExternalReload = false;
    QTimer::singleShot(0, this, [this]() {
        if (m_saving || loading() || needsSave()) {
            m_pendingExternalReload = true;
            return;
        }
        reloadCleanExternalState();
    });
}

bool SettingsSession::isPageDirty(const QString& page) const
{
    const auto& manifest = pageOwnedConfigKeys();

    // Consolidated Shortcuts page: dirty when any mode has staged quick-layout
    // slots OR any workspace shortcut config key owned by the page diverges
    // from the committed baseline. Checked BEFORE the plain manifest branch so
    // staged quick slots are never shadowed when dynamic workspaces are active.
    if (isShortcutsPage(page)) {
        if (m_s.staging->hasAnyStagedQuickSlots()) {
            return true;
        }
        const auto ownedIt = manifest.constFind(page);
        if (ownedIt != manifest.constEnd()) {
            for (const auto& gk : *ownedIt) {
                if (m_s.settings->isKeyModified(gk.first, gk.second)) {
                    return true;
                }
            }
        }
        return false;
    }

    // Manifest-backed leaf: value-based, dirty iff any owned config key
    // differs from the committed baseline. This stays correct across a
    // per-page Discard/Reset (which mutate the store directly) without relying
    // on the active-page heuristic.
    const auto ownedIt = manifest.constFind(page);
    if (ownedIt != manifest.constEnd()) {
        for (const auto& gk : *ownedIt) {
            if (m_s.settings->isKeyModified(gk.first, gk.second))
                return true;
        }
        return false;
    }

    // Condensed SimpleOnly pages own no keys. Their dirty state is the
    // value-based union of their backing advanced pages, so a revert through
    // either surface (this page's kebab, the backing page's kebab, or a
    // global Discard) reads the same truth. Checked BEFORE the dirty marks
    // heuristic so a stale active-page entry cannot keep a clean simple page
    // reporting dirty.
    //
    // Positioned directly after the manifest to match resetPage and
    // discardPage, which both check backing pages second. The three only agree
    // today because no page is in both the backing map and a shared-domain
    // group; the moment one is, a different order here would make the dirty
    // check take the shared-domain branch while Reset and Discard delegate.
    {
        const auto& backing = simplePageBackingPages();
        const auto backingIt = backing.constFind(page);
        if (backingIt != backing.constEnd()) {
            for (const QString& backingPage : *backingIt) {
                if (isPageDirty(backingPage))
                    return true;
            }
            return false;
        }
    }

    // Consolidated Priority page: dirty iff any placement mode has a staged
    // custom order that differs from its saved order.
    if (isPriorityPage(page)) {
        return (m_s.snappingOrder != nullptr && m_s.snappingOrder->isDirty())
            || (m_s.tilingOrder != nullptr && m_s.tilingOrder->isDirty())
            || (m_s.scrollingOrder != nullptr && m_s.scrollingOrder->isDirty());
    }

    // Consolidated Screens page: dirty iff any physical screen has a staged
    // virtual-screen edit or any screen assignment is staged.
    if (page == QLatin1String("screens")) {
        return (m_s.virtualScreens != nullptr && m_s.virtualScreens->hasStaged())
            || (m_s.staging != nullptr && m_s.staging->hasPendingAssignments());
    }

    // Animation pages share one staging domain and one ShaderProfileTree key, but
    // dirty is value-based PER SCOPE so a revert on one surface never lights
    // another's badge (mirrors the decoration domain below). A surface leaf is
    // dirty iff its own event subtree carries a staged timing override, a config
    // key the page owns diverges (animationPageConfigKeys), or its shader tree
    // diverges from baseline within scope. General is dirty iff its config keys
    // diverge. The library leaves fall back to whole-tree, so any edit to
    // either tree or any animation key shows there.
    if (isAnimationPage(page)) {
        const AnimationPageScope scope = animationPageScope(page);
        if (scope.kind == AnimationPageScope::ConfigOnly) {
            const Settings::ConfigKeyList keys = animationPageConfigKeys(page);
            for (const auto& gk : keys) {
                if (m_s.settings->isKeyModified(gk.first, gk.second))
                    return true;
            }
            return false;
        }
        if (scope.kind == AnimationPageScope::EventSubtree) {
            if (m_s.animations != nullptr
                && m_s.animations->hasScopedPendingOverrides(
                    animationScopedTimingPaths(scope, m_s.animations->storedTimingPaths())))
                return true;
            // A page that owns config keys is also dirty when one of them
            // diverges: the simple page hosts the global timing / filter
            // cards.
            const Settings::ConfigKeyList keys = animationPageConfigKeys(page);
            for (const auto& gk : keys) {
                if (m_s.settings->isKeyModified(gk.first, gk.second))
                    return true;
            }
            return shaderTreeScopeDiffers(m_s.settings->shaderProfileTree(), m_s.settings->committedShaderProfileTree(),
                                          scope);
        }
        // WholeTree library leaves (presets / motion sets / shaders).
        if (m_s.animations != nullptr && m_s.animations->hasPendingChanges())
            return true;
        for (const auto& gk : animationConfigKeys()) {
            if (m_s.settings->isKeyModified(gk.first, gk.second))
                return true;
        }
        return false;
    }

    // Decoration pages share the single DecorationProfileTree key but are
    // value-based per SURFACE ROOT: a surface page (windows, osds, popups,
    // shell, pointer) is dirty iff its own root subtree differs from the
    // committed baseline, so a revert on one surface never lights another's
    // badge. The non-surface leaves (sets
    // library, read-only shaders browser) have no root of their own, so they fall
    // back to whole-tree dirty, so any decoration edit shows there. The
    // manifest-owned window-appearance leaf is handled by the manifest branch
    // above.
    if (isDecorationPage(page)) {
        const QString root = decorationSurfaceRoot(page);
        if (!root.isEmpty()) {
            return decorationRootDiffers(m_s.settings->decorationProfileTree(),
                                         m_s.settings->committedDecorationProfileTree(), root);
        }
        for (const auto& gk : decorationConfigKeys()) {
            if (m_s.settings->isKeyModified(gk.first, gk.second))
                return true;
        }
        return false;
    }

    // Library pages are never dirty: their stores (layouts / algorithms /
    // templates) write immediately rather than staging, and their one config
    // write (set the family's default from a card's context menu) is
    // attributed to the key's owner page through an external-edit envelope
    // (see pageOwnedConfigKeys' defaultLayoutIdKey / defaultTemplateKey
    // entries). Answered BEFORE the dirty marks fallthrough because for
    // fallthrough pages membership IS the truth: a stray entry (an
    // un-enveloped edit made while a library page was active) would otherwise
    // be self-confirming, and with pageSupportsReset false the page offers no
    // Discard to clear it: a badge only the global footer could remove. This
    // way the value-based reconcile drops such an entry on the next pass.
    // resetPage/discardPage need no matching branch: pageSupportsReset is
    // false for these ids, so the kebab never offers the actions and the
    // parent-category loops skip them.
    if (isLibraryPage(page))
        return false;

    if (m_s.pages->isMarked(page))
        return true;
    // Parent / virtual-parent category: dirty if any child leaf in
    // the group is dirty. Single direct-membership lookup against
    // `pageGroupChildren()` rather than the old prefix-walk-or-hash-
    // lookup branch. Top-level parents (snapping / tiling / animations) and
    // virtual mid-level parents (animations-library / decorations-surfaces /
    // decorations-library / overlays-library) share the same code path now.
    // Recurse through
    // isPageDirty (not a bare lookup of the marks) so a manifest-backed child
    // contributes its value-based dirty state to the collapsed parent badge.
    // Condensed simple pages that DECLARE backing pages are skipped: their
    // dirty state is by definition the union of backing pages that are
    // siblings in this same set, so visiting them re-walks those pages' key
    // lists for no new information (this is a hot path, see
    // pageGroupChildren's note). animations-simple is deliberately not in the
    // backing map (it scopes its own event roots rather than delegating), so
    // it is visited like any other leaf.
    const auto& groups = pageGroupChildren();
    const auto it = groups.constFind(page);
    if (it != groups.constEnd()) {
        const auto& backing = simplePageBackingPages();
        for (const QString& child : *it) {
            if (backing.contains(child))
                continue;
            if (isPageDirty(child))
                return true;
        }
    }
    return false;
}

void SettingsSession::reconcilePagesDirty(const QSet<QString>& pages)
{
    // Batched reconcilePageDirty: adjust every page's dirty mark
    // against its value-based truth, then emit dirtyPagesChanged AT MOST once.
    // The shared-domain reset paths reconcile every leaf of a group and would
    // otherwise fire one NOTIFY per flipped leaf (the discard paths already
    // batch this way).
    //
    // The condensed-simple cascade reconcilePageDirty performs runs here too,
    // so the batched form is a true superset of the single-page one and a
    // caller can pick either on batching grounds alone. Re-syncing a simple
    // leaf is idempotent: syncDirtyMembership matches it to its own
    // value-based truth, whichever backing page led us to it.
    const PageRegistry::BatchScope batch(*m_s.pages);
    bool changed = false;
    const auto sync = [this, &changed](const QString& p) {
        if (m_s.pages->syncDirtyMembership(p, isPageDirty(p))) {
            changed = true;
        }
    };
    const auto& backing = simplePageBackingPages();
    for (const QString& page : pages) {
        sync(page);
        for (auto it = backing.constBegin(); it != backing.constEnd(); ++it) {
            if (it.value().contains(page))
                sync(it.key());
        }
    }
    if (changed) {
        m_s.pages->announceDirtyPages();
    }
    // An edit with no page is not unsaved once the store holds no edit: a
    // value set back before the queued reconcile ran, or a Discard, which
    // runs while the session loads, so no queued reconcile follows it.
    settleUnmarkedEdits();
}

void SettingsSession::markSettingEdited(bool canWait)
{
    std::function<bool(const QString&)> isDirty;
    if (!canWait || m_s.pages->activePage().isEmpty()) {
        isDirty = [this](const QString& page) {
            return isPageDirty(page);
        };
    }
    m_s.pages->markEdited(isDirty, [](const QString& page) {
        return !isMarkOnlyPage(page);
    });
}

void SettingsSession::settleUnmarkedEdits()
{
    const auto storeHasEdits = [this]() {
        if (m_s.settings->hasUnsavedOwnEdits()) {
            return true;
        }
        if (m_s.staging != nullptr && (m_s.staging->hasAnyStagedQuickSlots() || m_s.staging->hasPendingAssignments())) {
            return true;
        }
        if (m_s.virtualScreens != nullptr && m_s.virtualScreens->hasStaged()) {
            return true;
        }
        return (m_s.snappingOrder != nullptr && m_s.snappingOrder->isDirty())
            || (m_s.tilingOrder != nullptr && m_s.tilingOrder->isDirty())
            || (m_s.scrollingOrder != nullptr && m_s.scrollingOrder->isDirty());
    };
    m_s.pages->dropUnattributedEdit(storeHasEdits);
    if (m_s.pages->hasUnattributedEdit()) {
        m_s.pages->markDirtyPages([this](const QString& page) {
            return isPageDirty(page);
        });
        return;
    }
    // An edit from outside the open page, for example from an extension of the
    // host, marks the open page, but its key can belong to another page. When
    // the last mark goes, that edit would be skipped by Apply.
    if (needsSave() || !storeHasEdits()) {
        return;
    }
    m_s.pages->recomputeDirtyPages([this](const QString& page) {
        return isPageDirty(page);
    });
    if (!needsSave()) {
        m_s.pages->keepUnattributedEdit(); // No page has the edit.
    }
}

void SettingsSession::reconcilePageDirty(const QString& page)
{
    // Match the dirty mark to the value-based truth for this manifest page,
    // then cascade to any condensed simple page backed by it: a revert on
    // snapping-overlay-behavior must also clear a stale snapping-simple
    // entry (the simple leaf is where setNeedsSave attributed the edit while
    // the user was in simple mode). Batched into one NOTIFY.
    const PageRegistry::BatchScope batch(*m_s.pages);
    bool changed = false;
    const auto sync = [this, &changed](const QString& p) {
        if (m_s.pages->syncDirtyMembership(p, isPageDirty(p))) {
            changed = true;
        }
    };
    sync(page);
    const auto& backing = simplePageBackingPages();
    for (auto it = backing.constBegin(); it != backing.constEnd(); ++it) {
        if (it.value().contains(page))
            sync(it.key());
    }
    if (changed) {
        m_s.pages->announceDirtyPages();
    }
    settleUnmarkedEdits();
}

void SettingsSession::reconcileRuleBackedDirty()
{
    if (m_s.rules == nullptr)
        return;
    // The Rules page stages user rules into the shared RuleController model;
    // attribute its dirty state from the value-based user-rules query so a user-rule
    // edit badges Rules even when the shared dirty bit does not transition. (The
    // Windows appearance page is a plain config page now. Its dirtiness comes from
    // the config manifest via isPageDirty, not from the rule model.)
    const PageRegistry::BatchScope batch(*m_s.pages);
    if (m_s.pages->syncDirtyMembership(QStringLiteral("rules"), m_s.rules->userRulesDirty())) {
        m_s.pages->announceDirtyPages();
    }
    // A save or a load changes the rules too, and clears the marks at its end.
    if (!m_saving && !m_loading) {
        settleUnmarkedEdits();
    }
}

} // namespace PhosphorPlacementSettings
