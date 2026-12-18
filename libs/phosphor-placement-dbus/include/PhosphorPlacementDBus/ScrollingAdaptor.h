// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementdbus_export.h"

#include <QDBusAbstractAdaptor>
#include <QJsonObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace PhosphorEngineRuntime {
class ScrollingService;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementDBus {

/**
 * @brief The D-Bus binding of PhosphorEngineRuntime::ScrollingService: org.phosphor_works.Placement.Scrolling
 *
 * Every method, property and signal here is one the interface XML names, with
 * the signature it pins; each one's behavior is documented on the
 * PhosphorEngineRuntime::ScrollingService member of the same name. The binding forwards and relays
 * the service's signals.
 *
 * Its compositor-only reports (clearWindowedFullscreen, reapplyWindowGeometry, reportCommittedSize,
 * setWindowFullscreenFloat) admit only the registered bridge (DbusHelpers::admitCompositorReport, #1155).
 */
class PHOSPHORPLACEMENTDBUS_EXPORT ScrollingAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.phosphor_works.Placement.Scrolling")
    Q_PROPERTY(QStringList scrollingScreens READ scrollingScreens NOTIFY scrollingScreensChanged)
    Q_PROPERTY(QVariantMap scrollEffectBehaviour READ scrollEffectBehaviour NOTIFY scrollEffectBehaviourChanged)
    Q_PROPERTY(QStringList scrollFocusScrollBlockedWindows READ scrollFocusScrollBlockedWindows NOTIFY
                   scrollFocusScrollBlockedWindowsChanged)
    Q_PROPERTY(QVariantMap stripEpochs READ stripEpochs)

public:
    /// @param service Not owned. A call that arrives after it is gone is answered empty.
    /// @param parent The object the adaptor is exported through
    ScrollingAdaptor(PhosphorEngineRuntime::ScrollingService* service, QObject* parent);
    ~ScrollingAdaptor() override;

    QStringList scrollingScreens() const;
    QVariantMap scrollEffectBehaviour() const;
    QStringList scrollFocusScrollBlockedWindows() const;
    QVariantMap stripEpochs() const;

public Q_SLOTS:
    void focusColumn(const QString& screenId, int delta);
    void scrollView(const QString& screenId, int delta);
    void focusColumnAt(const QString& screenId, int index);
    void moveColumnTo(const QString& screenId, int from, int to);
    bool moveWindowToColumnAsTab(const QString& screenId, const QString& windowId, int targetColumn);
    void scrollViewByPx(const QString& screenId, int px);
    void commitScrollPan(const QString& screenId, double deltaPx, double velocityPxPerSec);
    void setColumnWidthProportion(const QString& screenId, double proportion);
    void setColumnWidthPixels(const QString& screenId, int px);
    void setWindowHeightProportion(const QString& screenId, double proportion);
    void setWindowHeightPixels(const QString& screenId, int px);
    bool toggleMaximizeColumn(const QString& screenId, const QString& windowId);
    bool toggleMaximizeToEdges(const QString& screenId, const QString& windowId);
    bool linkColumn(const QString& windowId, int delta);
    bool unlinkColumn(const QString& windowId);
    QVariantMap scrollColumnGroups() const;
    void clearWindowedFullscreen(const QString& windowId);
    void reapplyWindowGeometry(const QString& windowId);
    void reportCommittedSize(const QString& windowId, int offeredWidth, int offeredHeight, int committedWidth,
                             int committedHeight);
    bool setWindowFullscreenFloat(const QString& windowId, const QString& screenId, bool floating);
    QVariantMap centeredResizeSpan(const QString& windowId) const;
    QString visibleStripJson(const QString& screenId) const;
    QString stripModelJson(const QString& screenId) const;
    QString presetVocabularyJson(const QString& screenId) const;
    QString blueprintProgressJson(const QString& screenId) const;

Q_SIGNALS:
    void scrollingScreensChanged(const QStringList& screenIds, bool isContextSwitch,
                                 const QStringList& leavingToAutotile);
    void stripContextChanged(const QString& screenId, const QString& epoch, const QString& debugLabel);
    void scrollEffectBehaviourChanged(const QVariantMap& behaviour);
    void scrollFocusScrollBlockedWindowsChanged(const QStringList& windowIds);
    void stripChanged(const QString& screenId);
    void scrollColumnGroupsChanged(const QString& screenId, const QString& groupsJson);

private:
    QPointer<PhosphorEngineRuntime::ScrollingService> m_service;
};

} // namespace PhosphorPlacementDBus
