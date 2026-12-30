// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QVariantList>

#include <functional>

namespace PhosphorEngineRuntime {
class Settings;
}
namespace PhosphorPlacementControlCore {
class PlacementControlSession;
class PlacementIpcClient;
class PlacementModeMismatchMonitor;
} // namespace PhosphorPlacementControlCore
namespace PhosphorControl {
class ApplicationController;
class ModuleContext;
class Notice;
class PageToggle;
} // namespace PhosphorControl

namespace PhosphorPlacementSettings {

class ConfigFileState;
class DirtyState;
class EditActions;
class LayoutLibrary;
class NamedWorkspaces;
class ProfilePageController;
class ViewState;

/// What the module shows in the window of the host, outside its pages: the
/// enable switches of the snapping, tiling, scrolling and workspaces groups,
/// a notice while the config file cannot be read, the footer message while a
/// profile switch is staged, and a notification for each failure that no
/// page shows. The composition makes one (placementcomposition.cpp) and
/// registers it with registerInto().
class PlacementChrome : public QObject
{
    Q_OBJECT

public:
    /// The objects that the chrome reads. Each must outlive the chrome.
    struct Sources
    {
        Settings& settings;
        DirtyState& dirty;
        EditActions& edits;
        ViewState& view;
        ConfigFileState& configFile;
        NamedWorkspaces& workspaces;
        LayoutLibrary& library;
        ProfilePageController& profiles;
        PhosphorPlacementControlCore::PlacementIpcClient* ipc = nullptr;
        PhosphorPlacementControlCore::PlacementControlSession* controlSession = nullptr;
    };

    PlacementChrome(const Sources& sources, PhosphorControl::ApplicationController* app, QObject* parent = nullptr);
    ~PlacementChrome() override;

    /// Register the switches, the notices and the footer message through
    /// @p context. The workspaces switch only when @p workspacesShown, since
    /// the module omits the workspaces pages otherwise. The snapping, tiling,
    /// and scrolling switches only when @p snappingToggleShown,
    /// @p tilingToggleShown, and @p scrollingToggleShown, since sibling
    /// standalone mode modules own those switches when installed. The sidebar
    /// header @p headerSource with @p headerObject only when the host made
    /// this module its primary module.
    void registerInto(PhosphorControl::ModuleContext& context, bool workspacesShown, const QUrl& headerSource,
                      QObject* headerObject, bool snappingToggleShown = true, bool tilingToggleShown = true,
                      bool scrollingToggleShown = true);

    /// Show @p text in the window of the application, when it is alive.
    /// The composition connects the toastRequested() of the domain
    /// controllers and of the profile store here, since their refusals can
    /// come while another page is shown.
    void notify(const QString& text) const;

    /// The switch of the group @p localId, or null.
    PhosphorControl::PageToggle* toggle(const QString& localId) const;
    PhosphorControl::Notice* configUnreadableNotice() const;
    PhosphorControl::Notice* modeMismatchNotice() const;
    PhosphorControl::Notice* unsavedChangesMessage() const;

private:
    struct Toggle
    {
        QString section;
        PhosphorControl::PageToggle* toggle = nullptr;
        std::function<bool()> read;
        std::function<void(bool)> write;
    };

    void addToggle(const QString& section, const QString& title, std::function<bool()> read,
                   std::function<void(bool)> write);
    void onToggleRequested(const QString& section, bool checked);
    void refreshToggles();
    void refreshConfigNotice();
    void refreshUnsavedChangesMessage();
    void onResetFailed(const QString& page, const QString& reason);
    void onDiscardFailed(const QString& page);
    void onWriteFailed(const QString& reason);
    void onSettingsApplyFailed(const QString& file, const QVariantList& errors);
    void onLayoutOperationFailed(const QString& reason);
    QString titleOf(const QString& localId) const;

    Sources m_sources;
    QPointer<PhosphorControl::ApplicationController> m_app;
    QList<Toggle> m_toggles;
    PhosphorControl::Notice* m_configNotice = nullptr;
    QPointer<PhosphorPlacementControlCore::PlacementModeMismatchMonitor> m_modeMismatchMonitor;
    PhosphorControl::Notice* m_unsavedMessage = nullptr;
};

} // namespace PhosphorPlacementSettings
