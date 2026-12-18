// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngine/DesktopRemap.h>

#include <QLoggingCategory>
#include <QPointer>
#include <QStringView>

#include <array>
#include <cstddef>
#include <memory_resource>

namespace {
Q_LOGGING_CATEGORY(lcWindowRegistry, "org.phosphor.engine.windowregistry")
} // namespace

namespace PhosphorEngine {

WindowRegistry::WindowRegistry(QObject* parent)
    : QObject(parent)
{
}

WindowRegistry::~WindowRegistry() = default;

void WindowRegistry::upsert(const QString& instanceId, const WindowMetadata& metadata)
{
    if (instanceId.isEmpty()) {
        qCWarning(lcWindowRegistry, "WindowRegistry::upsert: rejecting empty instance id");
        return;
    }
    // A push after the renumber began carries the new numbering already, even
    // one equal to the record (F763).
    m_desktopRenumberPending.remove(instanceId);

    if (m_disappearingInstances.contains(instanceId)) {
        m_pendingUpserts.insert(instanceId, metadata);
        return;
    }

    WindowMetadata oldMeta;
    const auto status = m_table.upsert(instanceId, metadata, &oldMeta);
    if (status == WindowRegistryTable::UpsertStatus::Inserted) {
        Q_EMIT windowAppeared(instanceId);
        return;
    }
    if (status == WindowRegistryTable::UpsertStatus::Updated) {
        Q_EMIT metadataChanged(instanceId, oldMeta, metadata);
    }
}

void WindowRegistry::remove(const QString& instanceId)
{
    m_desktopRenumberPending.remove(instanceId);
    if (m_disappearingInstances.contains(instanceId)) {
        m_pendingUpserts.remove(instanceId);
        return;
    }

    const QStringView instanceView(instanceId);
    const bool hadRecord = m_table.contains(instanceView);
    const bool hasCanonical = m_table.hasCanonical(instanceView);
    if (!hadRecord && !hasCanonical) {
        return;
    }
    if (hadRecord) {
        m_table.removeRecord(instanceView);
    }
    // Emit while the canonical mapping is still available to synchronous
    // subscribers, then retire it. Canonical-only instances still represent a
    // lifecycle entry and therefore receive the same exactly-once signal.
    const QString canonical = m_table.canonicalValue(instanceView);
    m_disappearingInstances.insert(instanceId);
    QPointer<WindowRegistry> guard(this);
    Q_EMIT windowDisappeared(instanceId);
    if (!guard) {
        return;
    }
    m_disappearingInstances.remove(instanceId);
    const bool hasPendingUpsert = m_pendingUpserts.contains(instanceId);
    const WindowMetadata pendingMetadata = m_pendingUpserts.take(instanceId);
    // Retire the mapping only if it still is the pre-emit one. An instance that had a canonical keeps it through the
    // emit (canonicalizeWindowId never re-seeds one), and a re-announce racing the close is the pending-upsert replay
    // below. The test matters only for an instance that gained its FIRST canonical from a subscriber during the emit,
    // and that mapping is kept: a blind remove would strip the next lifecycle's identity translation.
    const QString postEmit = m_table.canonicalValue(instanceView);
    if (postEmit == canonical) {
        m_table.removeCanonical(instanceView);
        // Keep the mapping alive for a re-announce that is about to replay its
        // record — but NOT while clear() is draining, where the replay itself
        // is dropped below. Re-inserting there left the instance behind as a
        // canonical-only survivor of a bulk reset that promises to empty the
        // registry, so the two conditions must agree.
        if (hasPendingUpsert && m_clearing == 0 && !canonical.isEmpty()) {
            m_table.setCanonical(instanceId, canonical);
        }
    }
    if (hasPendingUpsert && m_clearing == 0) {
        upsert(instanceId, pendingMetadata);
    }
    // While clear() drives this removal, a re-entrant upsert is dropped: the
    // bulk reset supersedes it, and replaying would let records survive the
    // clear.
}

std::optional<WindowMetadata> WindowRegistry::metadata(const QString& instanceId) const
{
    return m_table.metadata(QStringView(instanceId));
}

std::optional<WindowRegistry::WindowContext> WindowRegistry::windowContext(const QString& instanceId) const
{
    const WindowHandle handle = m_table.handleForInstance(QStringView(instanceId));
    if (!handle.isValid()) {
        return std::nullopt;
    }
    const auto ctx = m_table.desktopContext(handle);
    if (!ctx) {
        return std::nullopt;
    }
    return WindowContext{ctx->virtualDesktop, ctx->virtualDesktops, ctx->activity, ctx->activities};
}

QString WindowRegistry::appIdFor(const QString& instanceId) const
{
    return m_table.appIdFor(QStringView(instanceId));
}

bool WindowRegistry::isMinimized(const QString& windowId) const
{
    return minimizedState(windowId).value_or(false);
}

std::optional<bool> WindowRegistry::minimizedState(const QString& windowId) const
{
    return m_table.minimizedState(QStringView(windowId));
}

std::optional<bool> WindowRegistry::fillsOutputState(const QString& windowId) const
{
    return m_table.fillsOutputState(QStringView(windowId));
}

bool WindowRegistry::isTransientOrFullscreen(const QString& windowId) const
{
    return m_table.isTransientOrFullscreen(QStringView(windowId));
}

std::optional<WindowDesktopContext> WindowRegistry::desktopContext(const QString& windowId) const
{
    return m_table.desktopContext(QStringView(windowId));
}

QStringList WindowRegistry::instancesWithAppId(const QString& appId) const
{
    return m_table.instancesWithAppId(QStringView(appId));
}

QStringList WindowRegistry::instanceIds() const
{
    return m_table.instanceIds();
}

bool WindowRegistry::contains(const QString& instanceId) const
{
    return m_table.contains(QStringView(instanceId));
}

int WindowRegistry::size() const
{
    return m_table.recordCount();
}

void WindowRegistry::clear()
{
    if (m_table.recordCount() == 0 && m_table.canonicalCount() == 0) {
        return;
    }
    alignas(std::max_align_t) std::array<std::byte, 4096> scratch;
    std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
    std::pmr::vector<QString> ids(&arena);
    m_table.collectAllTrackedInstanceIds(ids);

    QPointer<WindowRegistry> guard(this);
    // No scope guard for the counter: a subscriber may destroy the registry
    // mid-loop, and a guard running against the freed object would be UB —
    // decrement manually on the surviving path only.
    ++m_clearing;
    for (const QString& id : ids) {
        remove(id);
        if (!guard) {
            return;
        }
    }
    --m_clearing;
}

QString WindowRegistry::canonicalizeWindowId(const QString& rawWindowId)
{
    return m_table.canonicalizeWindowId(rawWindowId);
}

QString WindowRegistry::canonicalizeForLookup(const QString& rawWindowId) const
{
    return m_table.canonicalizeForLookup(rawWindowId);
}

int WindowRegistry::pruneStaleInstances(const QSet<QString>& aliveInstanceIds)
{
    // An EMPTY alive set means "wipe everything". The only legitimate empty
    // case (user closed every window) is already covered by per-window
    // remove() on windowClosed — while the illegitimate one is very real: the
    // effect's one-shot alive report at daemon-ready fires before
    // session-restored apps have mapped their windows, and treating that as
    // "all dead" destroys the whole registry. Fail closed.
    if (aliveInstanceIds.isEmpty() && !(m_table.recordCount() == 0 && m_table.canonicalCount() == 0)) {
        qCWarning(lcWindowRegistry,
                  "WindowRegistry::pruneStaleInstances: refusing empty alive set with %d records tracked",
                  m_table.recordCount());
        return 0;
    }
    // Union of recorded and canonical-only instances. Collect first, then mutate
    // because remove() invalidates table indices and emits windowDisappeared.
    alignas(std::max_align_t) std::array<std::byte, 4096> scratch;
    std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
    std::pmr::vector<QString> tracked(&arena);
    m_table.collectAllTrackedInstanceIds(tracked);

    std::pmr::vector<QString> stale(&arena);
    stale.reserve(tracked.size());
    for (const QString& id : tracked) {
        if (!aliveInstanceIds.contains(id)) {
            stale.push_back(id);
        }
    }

    QPointer<WindowRegistry> guard(this);
    // Count actual removals, not intent: a windowDisappeared subscriber can
    // re-upsert an instance (leaving it present) or destroy the registry
    // mid-sweep, and the return value is documented as "count removed".
    // Mid-sweep destruction returns the PARTIAL count of the removals whose
    // post-checks completed — the final in-flight removal is deliberately
    // uncounted (its post-check would read the freed object).
    int removed = 0;
    for (const QString& instanceId : stale) {
        remove(instanceId);
        if (!guard) {
            break;
        }
        const QStringView view(instanceId);
        if (!m_table.contains(view) && !m_table.hasCanonical(view)) {
            ++removed;
        }
    }
    return removed;
}

void WindowRegistry::beginDesktopRenumber()
{
    m_desktopRenumberPending.clear();
    const int count = m_table.recordCount();
    m_desktopRenumberPending.reserve(count);
    for (int i = 0; i < count; ++i) {
        m_desktopRenumberPending.insert(m_table.instanceId(m_table.handleAt(i)));
    }
}

int WindowRegistry::remapDesktops(const DesktopRemap& remap)
{
    // Only the records the compositor has not re-pushed since the renumber
    // began: a push carries the NEW numbering, and remapping it again would
    // shift it twice (the desktop manager's map reaches the daemon after
    // KWin's own signal, and the effect's pushes can land in between). An
    // identity map moves no record and ends the snapshot like any other.
    //
    // Walked off a copy and checked against the live set each time: a
    // metadataChanged subscriber can push another pending record, which then
    // carries the new numbering too.
    const QList<QString> pending(m_desktopRenumberPending.cbegin(), m_desktopRenumberPending.cend());
    QPointer<WindowRegistry> guard(this);
    int changed = 0;
    for (const QString& instanceId : pending) {
        if (!m_desktopRenumberPending.remove(instanceId)) {
            continue;
        }
        const WindowHandle handle = m_table.handleForInstance(QStringView(instanceId));
        if (!handle.isValid()) {
            continue;
        }
        const auto ctx = m_table.desktopContext(handle);
        if (!ctx) {
            continue;
        }
        // Where KWin puts a window whose desktop goes (Workspace's desktop
        // removal handling): a window on several desktops just leaves the
        // removed one, and only a window left on none is sent to the desktop
        // that takes the removed one's number (DesktopRemap::successor). So a
        // span maps entry by entry and drops its removed entries, and the
        // successor applies only when no entry survives. 0 stays "all".
        QList<int> nextDesktops;
        nextDesktops.reserve(ctx->virtualDesktops.size());
        for (const int desktop : ctx->virtualDesktops) {
            const int moved = remap.map(desktop);
            if (moved > 0 && !nextDesktops.contains(moved)) {
                nextDesktops.append(moved);
            }
        }
        int nextDesktop = 0;
        if (nextDesktops.isEmpty()) {
            // A single desktop, or a span every entry of which went: the
            // single field is the span's first entry (the invariant below).
            nextDesktop = remap.successor(ctx->virtualDesktop);
        } else if (nextDesktops.size() == 1) {
            // The field's invariant: a list only for several desktops, its
            // first entry the single desktop field.
            nextDesktop = nextDesktops.first();
            nextDesktops.clear();
        } else {
            nextDesktop = nextDesktops.first();
        }
        WindowMetadata oldMeta;
        WindowMetadata newMeta;
        if (!m_table.updateDesktops(handle, nextDesktop, nextDesktops, &oldMeta, &newMeta)) {
            continue;
        }
        ++changed;
        Q_EMIT metadataChanged(instanceId, oldMeta, newMeta);
        if (!guard) {
            return changed;
        }
    }
    m_desktopRenumberPending.clear();
    if (changed > 0) {
        qCInfo(lcWindowRegistry) << "remapDesktops: renumbered the desktops of" << changed << "window(s)";
    }
    return changed;
}

void WindowRegistry::endDesktopRenumber()
{
    m_desktopRenumberPending.clear();
}

} // namespace PhosphorEngine
