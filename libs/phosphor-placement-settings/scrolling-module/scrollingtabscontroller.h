// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ConfigPageController.h>

#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace PhosphorPlacementScrolling {

/// Controller for Scrolling > Tabs (`placement-scrolling:scrolling-tabs`).
///
/// Manages the 18 Scrolling.TabIndicator settings across Tab indicator, Size,
/// and Colors and font, plus font family / weight helpers for the inline font
/// picker dialog.
class ScrollingTabsController : public PhosphorControl::ConfigPageController
{
    Q_OBJECT

    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QVariantMap constants READ constants CONSTANT)
    Q_PROPERTY(QStringList fontFamilies READ fontFamilies CONSTANT)
    Q_PROPERTY(QString defaultFontFamily READ defaultFontFamily CONSTANT)

public:
    explicit ScrollingTabsController(PhosphorControl::ConfigValueSource& source, QObject* parent = nullptr);
    ~ScrollingTabsController() override;

    static const QList<PhosphorControl::ConfigEntry>& pageEntries();

    int revision() const
    {
        return m_revision;
    }

    QVariantMap constants() const;
    QStringList fontFamilies() const;
    QString defaultFontFamily() const;

    Q_INVOKABLE bool isModifiedFromDefault(const QString& anchor) const;
    Q_INVOKABLE bool isFontModifiedFromDefault() const;
    Q_INVOKABLE QString fontSummary() const;
    Q_INVOKABLE void resetFont();

Q_SIGNALS:
    void revisionChanged();

private:
    void bumpRevision();

    int m_revision = 0;
};

} // namespace PhosphorPlacementScrolling
