// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Per-algorithm autotile layout overrides.
// Autotile entries are NOT separate from manual layouts: they live in the same
// layout-settings.json sidecar (LayoutSettingsStore), keyed by the canonical
// "autotile:<id>" form so manual and autotile per-id settings share one store.
// This file owns the autotile-facing accessors and the fresh-install seed.

#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutSettingsStore.h>

#include <PhosphorLayoutApi/LayoutId.h>

#include "zoneslogging.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace PhosphorZones {

QJsonObject LayoutRegistry::loadAutotileOverrides(const QString& algorithmId) const
{
    return m_layoutSettings.settingsFor(PhosphorLayout::LayoutId::makeAutotileId(algorithmId));
}

bool LayoutRegistry::saveAutotileOverrides(const QString& algorithmId, const QJsonObject& overrides)
{
    const QString key = PhosphorLayout::LayoutId::makeAutotileId(algorithmId);
    if (m_layoutSettings.settingsFor(key) == overrides) {
        return true;
    }
    // setSettingsFor clears the entry when overrides is empty, so a fully-reset
    // algorithm collapses back to its defaults rather than persisting an empty
    // object. Write through a candidate copy so a failed save leaves the
    // in-memory store untouched.
    LayoutSettingsStore candidate = m_layoutSettings;
    candidate.setSettingsFor(key, overrides);
    const LayoutSettingsStore intended = candidate;
    if (!writeLayoutSettings(candidate)) {
        qCWarning(lcZonesLib) << "Failed to persist autotile overrides for" << algorithmId;
        return false;
    }
    const bool absorbedExternal = (candidate != intended);
    if (absorbedExternal) {
        absorbLayoutSettings(std::move(candidate));
    } else {
        m_layoutSettings = std::move(candidate);
    }
    if (absorbedExternal && !m_layouts.isEmpty()) {
        // Reload in-memory layouts so concurrent manual-layout settings
        // absorbed from disk during the 3-way merge apply immediately.
        reloadLayoutsFromWatcher(/*reloadSettings=*/false, /*settingsAlreadyChanged=*/true);
    } else {
        Q_EMIT layoutSettingsChanged();
    }
    return true;
}

bool LayoutRegistry::writeLayoutSettings(LayoutSettingsStore& settings)
{
    const QString path = layoutSettingsFilePath();
    if (m_ruleStore && !m_ruleStore->maySave()) {
        qCWarning(lcZonesLib) << "LayoutRegistry: not writing" << path << "yet, because its conversion is still due";
        return false;
    }
    return settings.saveToFile(path);
}

void LayoutRegistry::seedDefaultLayoutSettingsIfFresh(const QJsonObject& defaults)
{
    if (defaults.isEmpty()) {
        return;
    }
    // "Fresh" = the sidecar does not exist yet. A user with one is an existing
    // install and keeps every layout/algorithm visible — the curated default
    // seeds new configs only.
    const QString settingsPath = layoutSettingsFilePath();
    if (QFile::exists(settingsPath)) {
        return;
    }
    for (auto it = defaults.constBegin(); it != defaults.constEnd(); ++it) {
        if (it.value().isObject()) {
            m_layoutSettings.setSettingsFor(it.key(), it.value().toObject());
        }
    }
    // Seeding runs at daemon init, before anything else has created the config
    // directory — ensure it exists so the QSaveFile write doesn't silently fail.
    // Persistence is disk-mediated: the caller's loadLayouts() reloads the
    // sidecar from disk immediately after (clearing the in-memory map), so the
    // on-disk copy written here is authoritative. A failed write degrades
    // benignly to "everything visible" (logged below), not a crash.
    QDir().mkpath(QFileInfo(settingsPath).absolutePath());
    if (!writeLayoutSettings(m_layoutSettings)) {
        qCWarning(lcZonesLib) << "Failed to seed default layout-settings.json";
    }
}

} // namespace PhosphorZones
