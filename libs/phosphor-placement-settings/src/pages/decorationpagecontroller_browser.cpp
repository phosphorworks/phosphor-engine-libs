// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// DecorationPageController shader-browser bridge: the LibraryPackTab
// contract (install / usages) over the surface-pack registry
// and the decoration profile tree. Mirrors animationspagecontroller_shaders.cpp.
// The security-sensitive install path is the shared ShaderPackInstaller.

#include "decorationpagecontroller.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/Logging.h>
#include "placementi18n.h"
#include "services/shaderpackinstaller.h"

#include <PhosphorSurface/DecorationProfile.h>
#include <PhosphorPointer/PointerShaderRegistry.h>
#include <PhosphorSurface/DecorationProfileTree.h>
#include <PhosphorSurface/DecorationSurfaceRegistry.h>
#include <PhosphorSurface/SurfaceShaderRegistry.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLatin1Char>
#include <QLatin1String>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>

namespace PhosphorPlacementSettings {

namespace {

/// Human label for a decoration surface path ("window.tiled" ->
/// "Windows → Tiled"). Tokens outside the supported taxonomy fall back to
/// the raw token so an unknown path stays identifiable rather than blank.
QString surfacePathLabel(const QString& path)
{
    const auto tokenLabel = [](const QString& token) -> QString {
        if (token == QLatin1String("window"))
            return PlacementI18n::tr("Windows");
        if (token == QLatin1String("tiled"))
            return PlacementI18n::tr("Tiled");
        if (token == QLatin1String("snapped"))
            return PlacementI18n::tr("Snapped");
        if (token == QLatin1String("floating"))
            return PlacementI18n::tr("Floating");
        if (token == QLatin1String("osd"))
            return PlacementI18n::tr("OSDs");
        if (token == QLatin1String("popup"))
            return PlacementI18n::tr("Popups");
        if (token == QLatin1String("snapAssist"))
            return PlacementI18n::tr("Snap Assist");
        if (token == QLatin1String("zoneSelector"))
            return PlacementI18n::tr("Zone Selector");
        if (token == QLatin1String("layoutPicker"))
            return PlacementI18n::tr("Layout Picker");
        if (token == QLatin1String("cheatsheet"))
            return PlacementI18n::tr("Shortcut Cheatsheet");
        if (token == QLatin1String("shell"))
            return PlacementI18n::tr("Shell");
        if (token == QLatin1String("panel"))
            return PlacementI18n::tr("Panels");
        if (token == QLatin1String("appletPopup"))
            return PlacementI18n::tr("Applet Popups");
        if (token == QLatin1String("pointer"))
            return PlacementI18n::tr("Pointer");
        return token;
    };
    const QStringList tokens = path.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    QStringList labels;
    labels.reserve(tokens.size());
    for (const QString& t : tokens) {
        labels.append(tokenLabel(t));
    }
    // Literal breadcrumb separator between taxonomy levels.
    return labels.join(QStringLiteral(" \u2192 "));
}

} // namespace

QString DecorationPageController::userShaderDirectoryPath() const
{
    // Empty while the host has not set the data subdirectory of the surface
    // packs (PhosphorSurfaceShaders::setSurfacePackDataSubdir). The path would
    // then be the XDG data directory itself.
    if (ConfigDefaults::surfacePacksSubdir().isEmpty()) {
        return QString();
    }
    // cleanPath normalizes any stray double-slash (same defensive shape as
    // AnimationsPageController::userShaderDirectoryPath).
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return QDir::cleanPath(base + ConfigDefaults::userSurfaceSubdir());
}

QString DecorationPageController::userPointerDirectoryPath() const
{
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                           + ConfigDefaults::userPointerSubdir());
}

namespace {

/// Which family a dropped pack belongs to, read from its own metadata.
///
/// This browser lists both families and its import affordance is one card for
/// the page, not one per row, so there is no selection to route on and the type
/// filter is an exclusion set that is usually "show both". The pack itself is
/// the only thing that knows, and it does: the surface schema sets
/// `additionalProperties: false` and declares none of `layer`, `trailSeconds`
/// or `reachParam`, so a pack carrying any of them cannot be a surface pack.
/// The reverse does not hold. The pointer schema allows several keys the
/// surface family also uses, which is why the test only ever looks for the
/// pointer-only markers. A pack declaring none of them is ambiguous and stays
/// on the surface path, which is where every pack went before this existed.
bool droppedPackIsPointer(const QString& sourceUrl)
{
    const QString dir = QUrl(sourceUrl).isLocalFile() ? QUrl(sourceUrl).toLocalFile() : sourceUrl;
    QFile metadata(QDir(dir).filePath(QStringLiteral("metadata.json")));
    if (!metadata.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QJsonObject obj = QJsonDocument::fromJson(metadata.readAll()).object();
    return obj.contains(QLatin1String("layer")) || obj.contains(QLatin1String("trailSeconds"))
        || obj.contains(QLatin1String("reachParam"));
}

} // namespace

bool DecorationPageController::installShaderPack(const QString& sourceUrl)
{
    // A pointer pack dropped into the surface directory is not an error the
    // user ever sees: the install reports success and the pack simply never
    // appears, because the pointer registry scans a different root.
    const bool pointer = droppedPackIsPointer(sourceUrl);
    const QString target = pointer ? userPointerDirectoryPath() : userShaderDirectoryPath();

    if (target.isEmpty()) {
        qCWarning(lcConfig) << "installShaderPack (surface): the host set no folder for the surface packs";
        Q_EMIT toastRequested(PlacementI18n::tr("This program has no folder for surface packs."));
        return false;
    }
    const auto result = ShaderPackInstaller::install(sourceUrl, target);
    if (result != ShaderPackInstaller::Result::Success) {
        const QString message = ShaderPackInstaller::errorMessage(result);
        qCWarning(lcConfig) << "installShaderPack" << (pointer ? "(pointer):" : "(surface):") << message
                            << "— source:" << sourceUrl;
        Q_EMIT toastRequested(message);
        return false;
    }
    // The registry's file watcher rescans on its own; shaderEffectsChanged
    // re-emits from the registry when the new pack lands.
    return true;
}

QVariantList DecorationPageController::shaderEffectUsages(const QString& effectId) const
{
    using PhosphorSurfaceShaders::DecorationProfile;
    using PhosphorSurfaceShaders::DecorationProfileTree;
    if (!m_settings || effectId.isEmpty()) {
        return {};
    }
    const DecorationProfileTree& tree = this->tree();
    QVariantList out;
    // The baseline is a real chain the resolve walk falls back to (D-Bus can set
    // one), so a pack used only there would otherwise report zero usages.
    const DecorationProfile baseline = tree.baseline();
    if (baseline.chain && baseline.chain->contains(effectId)) {
        QVariantMap entry;
        entry.insert(QLatin1String("path"), QString());
        entry.insert(QLatin1String("label"), PlacementI18n::tr("Global default"));
        out.append(entry);
    }
    const QStringList overridden = tree.overriddenPaths();
    for (const QString& p : overridden) {
        const DecorationProfile profile = tree.directOverride(p);
        if (!profile.chain || !profile.chain->contains(effectId)) {
            continue;
        }
        QVariantMap entry;
        entry.insert(QLatin1String("path"), p);
        entry.insert(QLatin1String("label"), surfacePathLabel(p));
        out.append(entry);
    }
    // Alphabetical UI order. overriddenPaths() returns insertion order, which is
    // deterministic but not what a reader scanning the list expects.
    std::sort(out.begin(), out.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap().value(QLatin1String("label")).toString() < b.toMap().value(QLatin1String("label")).toString();
    });
    return out;
}

namespace {

bool isPointerType(const QString& type)
{
    return type == QLatin1String("pointer");
}

} // namespace

std::optional<PackFamily> DecorationPageController::ruleFamily(const QString& type) const
{
    // The chain of a rule is for a window, and only surface packs draw there.
    return isPointerType(type) ? std::nullopt : std::optional(PackFamily::Decoration);
}

std::optional<PackPlace> DecorationPageController::ownPack(const QString& id, const QString& type) const
{
    const auto place = [&id](const auto& registry, const QString& userFolder) -> std::optional<PackPlace> {
        if (!registry || !registry->hasEffect(id)) {
            return std::nullopt;
        }
        const auto effect = registry->effect(id);
        if (!effect.isUserEffect) {
            return std::nullopt;
        }
        return PackPlace{.name = effect.name.isEmpty() ? id : effect.name,
                         .folder = effect.sourceDir,
                         .userFolder = userFolder,
                         .searchPaths = registry->searchPaths()};
    };
    return isPointerType(type) ? place(m_pointerRegistry, userPointerDirectoryPath())
                               : place(m_registry, userShaderDirectoryPath());
}

bool DecorationPageController::rescanForPack(const QString& id, const QString& type)
{
    const auto rescan = [&id](auto* registry) {
        if (!registry) {
            return false;
        }
        registry->refresh();
        return registry->hasEffect(id);
    };
    return isPointerType(type) ? rescan(m_pointerRegistry) : rescan(m_registry);
}

QStringList DecorationPageController::storedChainAt(const QString& path) const
{
    const auto profile = path.isEmpty() ? tree().baseline() : tree().directOverride(path);
    return profile.chain.value_or(QStringList());
}

QList<PackUse> DecorationPageController::packUses(const QString& id, const QString& type) const
{
    QList<PackUse> uses;
    for (const QVariant& usage : shaderEffectUsages(id)) {
        const QVariantMap map = usage.toMap();
        const QString path = map.value(QLatin1String("path")).toString();
        // A surface pack and a pointer pack can have the same id.
        if ((path == PhosphorSurfaceShaders::decorationPointerPath()) != isPointerType(type)) {
            continue;
        }
        uses.append(PackUse{.label = map.value(QLatin1String("label")).toString(),
                            .hasOthers = std::ranges::any_of(storedChainAt(path), [&id](const QString& pack) {
                                return pack != id;
                            })});
    }
    return uses;
}

void DecorationPageController::dropPack(const QString& id, const QString& type)
{
    if (!m_settings) {
        return;
    }
    // Not setChain(): it refuses a chain that has a pack of the other kind, and
    // then the chain would keep the pack that is gone.
    PhosphorSurfaceShaders::DecorationProfileTree next = tree();
    for (const QVariant& usage : shaderEffectUsages(id)) {
        const QString path = usage.toMap().value(QLatin1String("path")).toString();
        if ((path == PhosphorSurfaceShaders::decorationPointerPath()) != isPointerType(type)) {
            continue;
        }
        PhosphorSurfaceShaders::DecorationProfile profile =
            path.isEmpty() ? next.baseline() : next.directOverride(path);
        profile.chain->removeAll(id);
        if (profile.parameters) {
            profile.parameters->remove(id);
        }
        if (profile.presetIds) {
            profile.presetIds->remove(id);
        }
        if (profile.disabledPacks) {
            profile.disabledPacks->removeAll(id);
        }
        if (path.isEmpty()) {
            next.setBaseline(profile);
        } else {
            next.setOverride(path, profile);
        }
    }
    m_settings->setDecorationProfileTree(next);
}

} // namespace PhosphorPlacementSettings
