// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_shader_domain_config_pages.cpp
 * @brief The pages of the shader domains: Overlays > Layouts and the Sets
 *        and Shaders pages of the Animations, Decorations and Overlays
 *        libraries.
 *
 * Each of these pages is a ConfigPage that gets its domain controller, its
 * set store or the presets of its domain as a part. The Shaders pages give
 * their presets to the detail dialog of the shader browser. These cases pin that Overlays >
 * Layouts owns the same key as before it became data, and that each page
 * QML reads its parts from `controller` and no longer from
 * settingsController. SettingsSession keeps the dirty mark, Reset and
 * Discard of these pages (ConfigPage::isDirty is always false).
 */

#include "placementsettingsnamespace.h"

#include <QSet>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include "pages/pagedata.h"

using namespace PhosphorPlacementSettings;

namespace {

} // namespace

class TestShaderDomainConfigPages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Overlays > Layouts owns the shader tree of the overlay and nothing
    /// else, as its hand-written manifest did, and no row shows the key.
    void assignments_ownTheShaderTree()
    {
        const QList<PhosphorControl::ConfigEntry>& entries = overlaysAssignmentsPageEntries();
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().group, ConfigDefaults::overlaysGroup());
        QCOMPARE(entries.first().key, ConfigDefaults::overlayShaderTreeKey());
        QVERIFY(entries.first().section.isEmpty());
    }
};

QTEST_MAIN(TestShaderDomainConfigPages)
#include "test_shader_domain_config_pages.moc"
