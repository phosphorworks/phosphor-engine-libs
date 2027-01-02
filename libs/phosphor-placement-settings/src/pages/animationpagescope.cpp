// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "animationpagescope.h"
#include <PhosphorAnimation/ProfilePaths.h>

#include <QHash>
#include <QLatin1Char>
#include <QSet>

namespace PhosphorPlacementSettings {

AnimationPageScope animationPageScope(const QString& page)
{
    if (page == QLatin1String("animations-general"))
        return {AnimationPageScope::ConfigOnly, {}, {}};
    // Roots mirror the surfacePath prefixes the two consolidated QML pages
    // bind (AnimationsTransitionsPage and AnimationsMotionPage) and the
    // ProfilePaths taxonomy. Keep in lockstep with their tab event lists.
    static const QHash<QString, QStringList> kEventRoots{
        {QStringLiteral("animations-transitions"),
         {QStringLiteral("window.appearance"), QStringLiteral("osd"), QStringLiteral("popup"),
          QStringLiteral("desktop"), QStringLiteral("shell")}},
        {QStringLiteral("animations-motion"),
         {QStringLiteral("window.movement"), QStringLiteral("scrolling"), QStringLiteral("panel"),
          QStringLiteral("widget"), QStringLiteral("cursor"), QStringLiteral("editor")}},
    };
    const auto it = kEventRoots.constFind(page);
    if (it != kEventRoots.cend()) {
        // `global` and `window` are above the events of the two pages, and only a
        // file that the user wrote has them. They change what both pages show, so
        // both mark, reset and discard them. A reset of one page then also changes
        // the other page.
        return {AnimationPageScope::EventSubtree, *it, {QStringLiteral("global"), QStringLiteral("window")}};
    }
    // The condensed simple page spans several roots AND hosts the global
    // timing / window-filter cards, so it scopes to the union of the event
    // roots its cards bind (animationPageConfigKeys() gives it the General
    // keys as well). The
    // other roots are not in its scope, because the page does not show them.
    // These roots are held in lockstep with AnimationsSimplePage.qml's
    // eventModel by test_animations_qml_contracts'
    // simpleScopeCoversEverySimplePageCard, which parses that file's eventPath
    // entries and asserts each one is in scope here, so a card added there
    // without a root here fails the suite rather than falling silently outside
    // the page's Reset / Discard / dirty walk.
    // window.movement covers window.movement.move as a descendant, and the
    // page shows both.
    if (page == QLatin1String("animations-simple")) {
        return {AnimationPageScope::EventSubtree,
                {QStringLiteral("window.appearance.open"), QStringLiteral("window.appearance.close"),
                 QStringLiteral("window.appearance.minimize"), QStringLiteral("window.movement"),
                 QStringLiteral("desktop.switch")},
                {}};
    }
    return {};
}

bool animationPathUnderAny(const QString& path, const QStringList& roots)
{
    for (const QString& root : roots) {
        if (path == root || path.startsWith(root + QLatin1Char('.')))
            return true;
    }
    return false;
}

bool animationPathInScope(const QString& path, const AnimationPageScope& scope)
{
    return scope.exact.contains(path) || animationPathUnderAny(path, scope.include);
}

QStringList animationScopedBuiltInPaths(const AnimationPageScope& scope)
{
    // Memoized per scope. isPageDirty is a hot path and a collapsed-parent
    // query recurses over every animation leaf, each of which would otherwise
    // re-scan the whole built-in path list. Safe to cache because the inputs
    // are both immutable at runtime: allBuiltInPaths() is a compile-time list
    // (itself a function-local static), and a scope's include roots are fixed
    // per page id by animationPageScope. Keyed on the roots rather than the
    // page id so callers that build a scope by hand still hit it.
    //
    // GUI-THREAD ONLY. Static initialization is thread-safe but the QHash
    // insert below is not, and every caller today is on the GUI thread. Anyone
    // calling this off-thread must add a lock rather than assume it is safe.
    static QHash<QString, QStringList> cache;
    const QString key =
        scope.include.join(QLatin1Char('\x1f')) + QLatin1Char('\x1e') + scope.exact.join(QLatin1Char('\x1f'));
    const auto it = cache.constFind(key);
    if (it != cache.constEnd())
        return it.value();

    QStringList out;
    for (const QString& path : PhosphorAnimation::ProfilePaths::allBuiltInPaths()) {
        if (animationPathInScope(path, scope))
            out.append(path);
    }
    cache.insert(key, out);
    return out;
}

QStringList animationScopedTimingPaths(const AnimationPageScope& scope, const QStringList& storedPaths)
{
    QStringList out = animationScopedBuiltInPaths(scope);
    for (const QString& path : storedPaths) {
        if (animationPathInScope(path, scope) && !out.contains(path))
            out.append(path);
    }
    return out;
}

bool shaderTreeScopeDiffers(const PhosphorAnimationShaders::ShaderProfileTree& current,
                            const PhosphorAnimationShaders::ShaderProfileTree& baseline,
                            const AnimationPageScope& scope)
{
    // Walks the union of both trees' overridden paths (so an override present
    // in one and absent in the other counts) filtered to the scope. This also
    // catches plugin-added paths that allBuiltInPaths() would miss.
    QSet<QString> paths;
    for (const QString& p : current.overriddenPaths())
        if (animationPathInScope(p, scope))
            paths.insert(p);
    for (const QString& p : baseline.overriddenPaths())
        if (animationPathInScope(p, scope))
            paths.insert(p);
    for (const QString& p : paths) {
        if (current.hasOverride(p) != baseline.hasOverride(p))
            return true;
        if (current.directOverride(p) != baseline.directOverride(p))
            return true;
    }
    return false;
}

} // namespace PhosphorPlacementSettings
