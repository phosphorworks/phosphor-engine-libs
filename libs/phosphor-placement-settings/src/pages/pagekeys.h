// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

// Page-class predicates, shared-domain config key lists, the quick-layout slot
// count, and the loading-flag scope guard shared across the settings app's page
// translation units.
//
// Internal to the settings app: not installed, not part of any public API.
// These were an anonymous namespace in _pagestate.cpp before that file was
// split at the 1150-line ceiling. Internal linkage cannot span translation
// units, so anything more than one settings-app TU needs lives here rather
// than being duplicated. One definition of "which pages are animation pages"
// is what keeps the dirty check and the reset from ever disagreeing about a
// page's class. Consumers vary per entity. Each declaration below names its
// own, rather than the file claiming a single pair.

#include <PhosphorEngineRuntime/Settings.h>

#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QString>
#include <QStringList>
#include <QtGlobal>

namespace PhosphorPlacementSettings {

/// Raises a bool flag for the enclosing scope and restores the PREVIOUS value
/// on exit (not a hard clear), so nesting is safe and an exception escaping the
/// scope cannot strand the flag raised.
///
/// Three flags use it. Raising the loading flag of SettingsSession suppresses
/// onSettingsPropertyChanged, so a reset/discard's own writes do not mark the
/// page dirty again. PageRegistry raises m_navigating for the same reason
/// while it announces a new page, and m_settingActivePage to refuse a
/// reentrant setActivePage. They wrap a body that synchronously runs arbitrary
/// QML page construction, which is exactly why the restore has to be
/// unconditional.
///
/// DEFINED HERE, not in a .cpp: it is constructed from several TUs, and a
/// TU-local copy in one of them only ever linked because CMAKE_UNITY_BUILD
/// merged the files into one batch. Same rationale as
/// PageRegistry::BatchScope.
class ScopedFlag
{
public:
    explicit ScopedFlag(bool& flag)
        : m_flag(flag)
        , m_previous(flag)
    {
        flag = true;
    }
    ~ScopedFlag()
    {
        release();
    }
    /// Restore the flag NOW instead of at end of scope, for a caller whose last
    /// step has to run with the flag already down (defaults() recomputes the
    /// dirty set outside the gate it held over the reset itself). Idempotent:
    /// the destructor calls this too, and a second call is a no-op rather than
    /// a second restore.
    void release()
    {
        if (m_active) {
            m_active = false;
            m_flag = m_previous;
        }
    }
    Q_DISABLE_COPY_MOVE(ScopedFlag)

private:
    bool& m_flag;
    bool m_previous;
    bool m_active = true;
};

/// Which drag-to-reorder page this is, or None. Returns the KIND rather than a
/// bool so the three consumers (dirty check, Reset, Discard) each dispatch on
/// an enumerator instead of testing one page and letting the else-branch stand
/// for "the other one". Under a bool, a third ordering page satisfied the test
/// and then silently read and reset the tiling order; here it is a new
/// enumerator every switch has to answer for.
enum class OrderingPageKind {
    None,
    Snapping,
    Tiling,
    Scrolling,
};
OrderingPageKind orderingPageKind(const QString& page);

/// The three per-mode Quick Shortcuts pages (not the Workspaces one, which is
/// a manifest page). Same shared-classification rationale.
bool isShortcutsPage(const QString& page);

/// The wire values the daemon's quick-layout slot map is keyed on. Named
/// aliases of AssignmentEntry::Mode so the reset loop, the per-slot accessors
/// and the Save-time flush all spell the same mode the same way instead of
/// carrying bare 0/1/2 literals with a comment each. The enum's numbering is
/// frozen (see the AssignmentEntry::Mode doc), so these are stable on the wire.
/// PascalCase rather than UPPER_SNAKE on purpose, matching the other named
/// constants in this header and the repo's wider precedent (ReasonDaemonUnreachable).
constexpr int QuickSlotModeSnapping = static_cast<int>(PhosphorZones::AssignmentEntry::Snapping);
constexpr int QuickSlotModeTiling = static_cast<int>(PhosphorZones::AssignmentEntry::Autotile);
constexpr int QuickSlotModeScrolling = static_cast<int>(PhosphorZones::AssignmentEntry::Scrolling);

/// The wire mode of the Quick Shortcuts page @p page, or -1 when @p page is
/// not one of the three (isShortcutsPage()).
int quickSlotModeForPage(const QString& page);

/// The id of the Quick Shortcuts page of the wire mode @p wireMode, or an
/// empty string for an unknown mode. The inverse of quickSlotModeForPage().
QString quickShortcutsPageId(int wireMode);

/// Quick-layout slots are numbered 1..QUICK_LAYOUT_SLOT_COUNT. Shared by the
/// slot accessors' bounds checks (pages/quicklayoutslots.cpp) and the
/// Quick Shortcuts reset loop (services/settingssession_pagereset.cpp), so the bound
/// and the loop that walks it cannot drift apart. Aliases the protocol-level
/// constant the daemon validates against (layoutservice.cpp), so the two trees
/// cannot disagree about how many slots exist either.
constexpr int QUICK_LAYOUT_SLOT_COUNT = PhosphorProtocol::Service::QuickLayoutSlotCount;

/// The three per-mode library pages (snapping-layouts / tiling-library /
/// scrolling-templates). They browse and manage separate stores that write
/// immediately, so they carry no staged config state of their own and are
/// never dirty; the one config write their context menu performs (set the
/// family's default) is attributed to the page that owns the key through an
/// external-edit envelope. Consumers: isPageDirty's never-dirty early return,
/// dirtyScopeFor's hoist count (services/pageregistry.cpp), and (through
/// LayoutLibrary::isLibraryPage) the window-scoped layoutOperationFailed
/// notification of the module (module/placementchrome.cpp).
bool isLibraryPage(const QString& page);

/// The pages whose only dirty state in the session is their mark: they show
/// no setting that they own. An edit of a setting never marks one of them,
/// because nothing could take that mark away again.
bool isMarkOnlyPage(const QString& page);

/// Every animation leaf shares one staging domain and one ShaderProfileTree
/// key, but Reset/Discard/dirty are scoped per leaf. See animationPageScope.
bool isAnimationPage(const QString& page);

/// The leaves of the Animations tree that read the animations controller: the
/// event pages (AnimationEventCardList.qml) and Animations > Presets. Each is a
/// ConfigPage with that controller as its `shaders` part. Consumer: the
/// composition of the module (module/placementcomposition.cpp), which makes
/// and registers the pages.
const QStringList& animationControllerPageIds();

/// Animation config keys owned by the General leaf alone.
const Settings::ConfigKeyList& animationGeneralConfigKeys();

/// Animation config keys owned by the Windows leaf alone (the Focused
/// animation host setting).
const Settings::ConfigKeyList& animationWindowsConfigKeys();

/// Every animation config key, those of General and Windows included.
const Settings::ConfigKeyList& animationConfigKeys();

/// The animation config keys that the dirty mark, Reset and Discard of
/// @p page act on, beside the event subtree of its scope
/// (animationPageScope). Empty for an event leaf that owns no key. Call it
/// only for a page that isAnimationPage() accepts. An id that
/// animationPageScope() does not know reads as a library leaf and gets
/// every animation key.
Settings::ConfigKeyList animationPageConfigKeys(const QString& page);

/// Decoration surface + library leaves, which share one DecorationProfileTree
/// key and scope per surface root. See decorationPageScope.
bool isDecorationPage(const QString& page);

/// Decoration config keys shared across the decoration leaves.
const Settings::ConfigKeyList& decorationConfigKeys();

} // namespace PhosphorPlacementSettings
