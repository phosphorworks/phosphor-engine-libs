// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "scrollingtabscontroller.h"

#include "scrollingmodulelogging.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>

#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlPropertyMap>

#include <cmath>

namespace PhosphorPlacementScrolling {

namespace {

using CD = PhosphorEngineRuntime::ConfigDefaults;

const QStringList& fontAnchors()
{
    static const QStringList list{
        QStringLiteral("tabIndicatorFontFamily"),    QStringLiteral("tabIndicatorFontWeight"),
        QStringLiteral("tabIndicatorFontItalic"),    QStringLiteral("tabIndicatorFontUnderline"),
        QStringLiteral("tabIndicatorFontStrikeout"),
    };
    return list;
}

QString weightLabelFor(int weight)
{
    if (weight <= 200) {
        return scrollingTr("ExtraLight");
    }
    if (weight <= 300) {
        return scrollingTr("Light");
    }
    if (weight <= 400) {
        return scrollingTr("Regular");
    }
    if (weight <= 500) {
        return scrollingTr("Medium");
    }
    if (weight <= 600) {
        return scrollingTr("SemiBold");
    }
    if (weight <= 700) {
        return scrollingTr("Bold");
    }
    if (weight <= 800) {
        return scrollingTr("ExtraBold");
    }
    return scrollingTr("Black");
}

} // namespace

ScrollingTabsController::ScrollingTabsController(PhosphorControl::ConfigValueSource& source, QObject* parent)
    : PhosphorControl::ConfigPageController(scopedScrollingPageId(QStringLiteral("scrolling-tabs")), source,
                                            pageEntries(), parent)
{
    connect(this, &PhosphorControl::ConfigPageController::changed, this, &ScrollingTabsController::bumpRevision);
    connect(&source, &PhosphorControl::ConfigValueSource::baselineChanged, this,
            &ScrollingTabsController::bumpRevision);
}

ScrollingTabsController::~ScrollingTabsController() = default;

const QList<PhosphorControl::ConfigEntry>& ScrollingTabsController::pageEntries()
{
    static const QList<PhosphorControl::ConfigEntry> entries = [] {
        const QString group = CD::scrollingTabIndicatorGroup();
        const QString indicator = QStringLiteral("tabIndicator");
        const QString sizing = QStringLiteral("tabIndicatorSizing");
        const QString colors = QStringLiteral("tabIndicatorColors");
        return QList<PhosphorControl::ConfigEntry>{
            // Tab indicator
            {indicator, group, CD::enabledKey(), indicator},
            {QStringLiteral("tabIndicatorHideWhenSingleTab"), group, CD::hideWhenSingleTabKey(), indicator},
            {QStringLiteral("tabIndicatorStyle"), group, CD::styleKey(), indicator},
            {QStringLiteral("tabIndicatorPosition"), group, CD::positionKey(), indicator},
            {QStringLiteral("tabIndicatorPlaceWithinColumn"), group, CD::placeWithinColumnKey(), indicator},
            // Size
            {QStringLiteral("tabIndicatorGap"), group, CD::gapKey(), sizing},
            {QStringLiteral("tabIndicatorWidth"), group, CD::widthKey(), sizing},
            {QStringLiteral("tabIndicatorLength"), group, CD::lengthProportionKey(), sizing},
            {QStringLiteral("tabIndicatorGapsBetweenTabs"), group, CD::gapsBetweenTabsKey(), sizing},
            {QStringLiteral("tabIndicatorCornerRadius"), group, CD::cornerRadiusKey(), sizing},
            // Colors and font
            {QStringLiteral("tabIndicatorActiveColor"), group, CD::activeColorKey(), colors},
            {QStringLiteral("tabIndicatorInactiveColor"), group, CD::inactiveColorKey(), colors},
            {QStringLiteral("tabIndicatorUrgentColor"), group, CD::urgentColorKey(), colors},
            {QStringLiteral("tabIndicatorFontFamily"), group, CD::fontFamilyKey(), colors},
            {QStringLiteral("tabIndicatorFontWeight"), group, CD::fontWeightKey(), colors},
            {QStringLiteral("tabIndicatorFontItalic"), group, CD::fontItalicKey(), colors},
            {QStringLiteral("tabIndicatorFontUnderline"), group, CD::fontUnderlineKey(), colors},
            {QStringLiteral("tabIndicatorFontStrikeout"), group, CD::fontStrikeoutKey(), colors},
        };
    }();
    return entries;
}

QVariantMap ScrollingTabsController::constants() const
{
    return {
        {QStringLiteral("styleNames"), CD::scrollingTabIndicatorStyleChips()},
        {QStringLiteral("styleLine"), CD::scrollingTabIndicatorStyleBar()},
        {QStringLiteral("positionLeft"), CD::scrollingTabIndicatorPositionLeft()},
        {QStringLiteral("positionRight"), CD::scrollingTabIndicatorPositionRight()},
        {QStringLiteral("positionTop"), CD::scrollingTabIndicatorPositionTop()},
        {QStringLiteral("positionBottom"), CD::scrollingTabIndicatorPositionBottom()},
        {QStringLiteral("gapMin"), CD::scrollingTabIndicatorGapMin()},
        {QStringLiteral("gapMax"), CD::scrollingTabIndicatorGapMax()},
        {QStringLiteral("widthMin"), CD::scrollingTabIndicatorWidthMin()},
        {QStringLiteral("widthMax"), CD::scrollingTabIndicatorWidthMax()},
        {QStringLiteral("lengthMinPercent"),
         static_cast<int>(std::lround(CD::scrollingTabIndicatorLengthProportionMin() * 100.0))},
        {QStringLiteral("lengthMaxPercent"),
         static_cast<int>(std::lround(CD::scrollingTabIndicatorLengthProportionMax() * 100.0))},
        {QStringLiteral("gapsBetweenMin"), CD::scrollingTabIndicatorGapsBetweenTabsMin()},
        {QStringLiteral("gapsBetweenMax"), CD::scrollingTabIndicatorGapsBetweenTabsMax()},
        {QStringLiteral("cornerRadiusPill"), CD::scrollingTabIndicatorCornerRadiusPill()},
        {QStringLiteral("cornerRadiusMax"), CD::scrollingTabIndicatorCornerRadiusMax()},
    };
}

QStringList ScrollingTabsController::fontFamilies() const
{
    return QFontDatabase::families();
}

QString ScrollingTabsController::defaultFontFamily() const
{
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr) {
        return QGuiApplication::font().family();
    }
    return QStringLiteral("Sans Serif");
}

bool ScrollingTabsController::isModifiedFromDefault(const QString& anchor) const
{
    if (anchor == QLatin1String("tabIndicatorWidth")) {
        const int style = values()->value(QStringLiteral("tabIndicatorStyle")).toInt();
        return values()->value(anchor).toInt() != CD::scrollingTabIndicatorWidthForStyle(style);
    }
    if (anchor == QLatin1String("tabIndicatorCornerRadius")) {
        const int style = values()->value(QStringLiteral("tabIndicatorStyle")).toInt();
        return values()->value(anchor).toInt() != CD::scrollingTabIndicatorCornerRadiusForStyle(style);
    }
    if (anchor == QLatin1String("tabIndicatorLength")) {
        const double current = values()->value(anchor).toDouble();
        return !qFuzzyCompare(1.0 + current, 1.0 + CD::scrollingTabIndicatorLengthProportion());
    }
    const QVariantMap info = meta(anchor);
    if (info.isEmpty() || !info.contains(QStringLiteral("defaultValue"))) {
        return false;
    }
    return values()->value(anchor) != info.value(QStringLiteral("defaultValue"));
}

bool ScrollingTabsController::isFontModifiedFromDefault() const
{
    for (const QString& anchor : fontAnchors()) {
        if (isModifiedFromDefault(anchor)) {
            return true;
        }
    }
    return false;
}

QString ScrollingTabsController::fontSummary() const
{
    const QString family = values()->value(QStringLiteral("tabIndicatorFontFamily")).toString().trimmed();
    const int weight = values()->value(QStringLiteral("tabIndicatorFontWeight")).toInt();
    const bool italic = values()->value(QStringLiteral("tabIndicatorFontItalic")).toBool();
    const bool underline = values()->value(QStringLiteral("tabIndicatorFontUnderline")).toBool();
    const bool strikeout = values()->value(QStringLiteral("tabIndicatorFontStrikeout")).toBool();
    const QString baseName = family.isEmpty() ? scrollingTr("System font") : family;
    QStringList parts{baseName, weightLabelFor(weight)};
    if (italic) {
        parts.append(scrollingTr("Italic"));
    }
    if (underline) {
        parts.append(scrollingTr("Underline"));
    }
    if (strikeout) {
        parts.append(scrollingTr("Strikeout"));
    }
    return parts.join(QStringLiteral(", "));
}

void ScrollingTabsController::resetFont()
{
    resetAnchors(fontAnchors());
}

void ScrollingTabsController::bumpRevision()
{
    ++m_revision;
    Q_EMIT revisionChanged();
}

} // namespace PhosphorPlacementScrolling
