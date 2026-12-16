// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/LayoutPreviewSerialize.h>
#include <PhosphorLayoutApi/AlgorithmMetadata.h>
#include <PhosphorLayoutApi/AspectRatioClass.h>
#include <PhosphorLayoutApi/LayoutPreview.h>
// LayoutCategory: the wire value of K::Category is that enum's numeric value,
// so it is written through the enumerators rather than hand-copied literals.
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QJsonArray>
#include <QVariantList>
#include <QtMath>

namespace PhosphorEngineRuntime {

namespace {

// ─── Keys ─────────────────────────────────────────────────────────────────
// QLatin1String instances are referenced uniformly from both the JSON and
// QVariantMap writers so there's exactly one place the wire spelling lives.
namespace K {
constexpr QLatin1String Id{"id"};
constexpr QLatin1String DisplayName{"displayName"};
constexpr QLatin1String Description{"description"};
constexpr QLatin1String ZoneCount{"zoneCount"};
constexpr QLatin1String Zones{"zones"};
constexpr QLatin1String IsAutotile{"isAutotile"};
constexpr QLatin1String IsScrollingTemplate{"isScrollingTemplate"};
// PhosphorZones::LayoutCategory mirror — `isAutotile` and
// `isScrollingTemplate` are the canonical booleans, but QML consumers
// (LayoutCard, CategoryBadge) read a numeric `category` field
// (0 = Manual, 1 = Autotile, 2 = ScrollingTemplate) to match the
// LayoutCategory enum used elsewhere. Emit both so QML doesn't need to
// translate, and the C++ boolean consumers keep their names.
constexpr QLatin1String Category{"category"};
constexpr QLatin1String IsSystem{"isSystem"};
constexpr QLatin1String Recommended{"recommended"};
constexpr QLatin1String AutoAssign{"autoAssign"};
constexpr QLatin1String AspectRatioClass{"aspectRatioClass"};
constexpr QLatin1String ReferenceAspectRatio{"referenceAspectRatio"};
constexpr QLatin1String SectionKey{"sectionKey"};
constexpr QLatin1String SectionLabel{"sectionLabel"};
constexpr QLatin1String SectionOrder{"sectionOrder"};

// Per-zone keys are NOT redeclared here — the five-field zone object is the
// zone/layout wire format, whose spellings phosphor-zones owns. See
// PhosphorZones::ZoneJsonKeys, used directly by the two zone writers below.

// Per-algorithm (flat under the same top-level object — see header comment).
constexpr QLatin1String SupportsMasterCount{"supportsMasterCount"};
constexpr QLatin1String SupportsSplitRatio{"supportsSplitRatio"};
constexpr QLatin1String ProducesOverlappingZones{"producesOverlappingZones"};
constexpr QLatin1String SupportsCustomParams{"supportsCustomParams"};
constexpr QLatin1String SupportsMemory{"supportsMemory"};
constexpr QLatin1String ReflowsOnResize{"reflowsOnResize"};
constexpr QLatin1String SupportsScriptState{"supportsScriptState"};
constexpr QLatin1String SupportsSingleWindow{"supportsSingleWindow"};
constexpr QLatin1String ReflowsOnFocus{"reflowsOnFocus"};
constexpr QLatin1String IsScripted{"isScripted"};
constexpr QLatin1String IsUserScript{"isUserScript"};
constexpr QLatin1String ZoneNumberDisplay{"zoneNumberDisplay"};
// Resolved master count the zones were computed with (LayoutPreview field, not
// AlgorithmMetadata — see the header note there). Emitted alongside the
// algorithm block because it is only meaningful for autotile entries.
constexpr QLatin1String MasterCount{"masterCount"};
} // namespace K

namespace ZK = PhosphorZones::ZoneJsonKeys;

QJsonObject zoneJson(const QRectF& r, int zoneNumber)
{
    QJsonObject obj;
    obj[ZK::X] = r.x();
    obj[ZK::Y] = r.y();
    obj[ZK::Width] = r.width();
    obj[ZK::Height] = r.height();
    obj[ZK::ZoneNumber] = zoneNumber;
    return obj;
}

QVariantMap zoneMap(const QRectF& r, int zoneNumber)
{
    static const QString kX = QString(ZK::X);
    static const QString kY = QString(ZK::Y);
    static const QString kWidth = QString(ZK::Width);
    static const QString kHeight = QString(ZK::Height);
    static const QString kZoneNumber = QString(ZK::ZoneNumber);
    QVariantMap map;
    map.insert(kX, r.x());
    map.insert(kY, r.y());
    map.insert(kWidth, r.width());
    map.insert(kHeight, r.height());
    map.insert(kZoneNumber, zoneNumber);
    return map;
}

void writeAlgorithmFlatMap(QVariantMap& dst, const PhosphorLayout::AlgorithmMetadata& meta)
{
    static const QString kSupportsMasterCount = QString(K::SupportsMasterCount);
    static const QString kSupportsSplitRatio = QString(K::SupportsSplitRatio);
    static const QString kProducesOverlappingZones = QString(K::ProducesOverlappingZones);
    static const QString kSupportsCustomParams = QString(K::SupportsCustomParams);
    static const QString kSupportsMemory = QString(K::SupportsMemory);
    static const QString kReflowsOnResize = QString(K::ReflowsOnResize);
    static const QString kSupportsScriptState = QString(K::SupportsScriptState);
    static const QString kSupportsSingleWindow = QString(K::SupportsSingleWindow);
    static const QString kReflowsOnFocus = QString(K::ReflowsOnFocus);
    static const QString kIsScripted = QString(K::IsScripted);
    static const QString kIsUserScript = QString(K::IsUserScript);
    static const QString kZoneNumberDisplay = QString(K::ZoneNumberDisplay);
    dst.insert(kSupportsMasterCount, meta.supportsMasterCount);
    dst.insert(kSupportsSplitRatio, meta.supportsSplitRatio);
    dst.insert(kProducesOverlappingZones, meta.producesOverlappingZones);
    dst.insert(kSupportsCustomParams, meta.supportsCustomParams);
    dst.insert(kSupportsMemory, meta.supportsMemory);
    dst.insert(kReflowsOnResize, meta.reflowsOnResize);
    dst.insert(kSupportsScriptState, meta.supportsScriptState);
    dst.insert(kSupportsSingleWindow, meta.supportsSingleWindow);
    dst.insert(kReflowsOnFocus, meta.reflowsOnFocus);
    dst.insert(kIsScripted, meta.isScripted);
    dst.insert(kIsUserScript, meta.isUserScript);
    const QString zoneNumberDisplay = PhosphorLayout::zoneNumberDisplayToString(meta.zoneNumberDisplay);
    if (!zoneNumberDisplay.isEmpty()) {
        dst.insert(kZoneNumberDisplay, zoneNumberDisplay);
    }
}

template<typename Container>
void writeAlgorithmFlat(Container& dst, const PhosphorLayout::AlgorithmMetadata& meta)
{
    dst[K::SupportsMasterCount] = meta.supportsMasterCount;
    dst[K::SupportsSplitRatio] = meta.supportsSplitRatio;
    dst[K::ProducesOverlappingZones] = meta.producesOverlappingZones;
    dst[K::SupportsCustomParams] = meta.supportsCustomParams;
    dst[K::SupportsMemory] = meta.supportsMemory;
    dst[K::ReflowsOnResize] = meta.reflowsOnResize;
    dst[K::SupportsScriptState] = meta.supportsScriptState;
    dst[K::SupportsSingleWindow] = meta.supportsSingleWindow;
    dst[K::ReflowsOnFocus] = meta.reflowsOnFocus;
    dst[K::IsScripted] = meta.isScripted;
    dst[K::IsUserScript] = meta.isUserScript;
    const QString zoneNumberDisplay = PhosphorLayout::zoneNumberDisplayToString(meta.zoneNumberDisplay);
    if (!zoneNumberDisplay.isEmpty()) {
        dst[K::ZoneNumberDisplay] = zoneNumberDisplay;
    }
}

QString aspectRatioClassTag(PhosphorLayout::AspectRatioClass cls)
{
    return PhosphorLayout::ScreenClassification::toString(cls);
}

} // namespace

QJsonObject toJson(const PhosphorLayout::LayoutPreview& preview)
{
    QJsonObject json;
    json[K::Id] = preview.id;
    json[K::DisplayName] = preview.displayName;
    if (!preview.description.isEmpty()) {
        json[K::Description] = preview.description;
    }
    json[K::ZoneCount] = preview.zoneCount;
    json[K::IsAutotile] = preview.isAutotile();
    json[K::IsScrollingTemplate] = preview.isScrollingTemplate;
    json[K::Category] = preview.isScrollingTemplate
        ? static_cast<int>(PhosphorZones::LayoutCategory::ScrollingTemplate)
        : (preview.isAutotile() ? static_cast<int>(PhosphorZones::LayoutCategory::Autotile)
                                : static_cast<int>(PhosphorZones::LayoutCategory::Manual));
    json[K::IsSystem] = preview.isSystem;
    json[K::Recommended] = preview.recommended;
    json[K::AutoAssign] = preview.autoAssign;
    json[K::AspectRatioClass] = aspectRatioClassTag(preview.aspectRatioClass);
    // Guard against NaN/Inf landing in the wire payload — the QML preview
    // renderer divides by referenceAspectRatio, which would yield Infinity or
    // NaN-positioned thumbnails. Drop the field on non-finite values so the
    // renderer falls back to its no-hint geometry.
    if (qIsFinite(preview.referenceAspectRatio) && preview.referenceAspectRatio > 0.0) {
        json[K::ReferenceAspectRatio] = preview.referenceAspectRatio;
    }

    QJsonArray zones;
    for (int i = 0; i < preview.zones.size(); ++i) {
        const int zn = i < preview.zoneNumbers.size() ? preview.zoneNumbers.at(i) : 0;
        zones.append(zoneJson(preview.zones.at(i), zn));
    }
    json[K::Zones] = zones;

    if (!preview.sectionKey.isEmpty()) {
        json[K::SectionKey] = preview.sectionKey;
        json[K::SectionLabel] = preview.sectionLabel;
        json[K::SectionOrder] = preview.sectionOrder;
    }

    if (preview.algorithm.has_value()) {
        writeAlgorithmFlat(json, preview.algorithm.value());
        json[K::MasterCount] = preview.masterCount;
    }

    return json;
}

QVariantList toVariantList(const QVector<PhosphorLayout::LayoutPreview>& previews)
{
    QVariantList list;
    list.reserve(previews.size());
    for (const auto& preview : previews) {
        list.append(toVariantMap(preview));
    }
    return list;
}

QVariantMap toVariantMap(const PhosphorLayout::LayoutPreview& preview)
{
    static const QString kId = QString(K::Id);
    static const QString kIsScrollingTemplate = QString(K::IsScrollingTemplate);
    static const QString kDisplayName = QString(K::DisplayName);
    static const QString kDescription = QString(K::Description);
    static const QString kZoneCount = QString(K::ZoneCount);
    static const QString kIsAutotile = QString(K::IsAutotile);
    static const QString kCategory = QString(K::Category);
    static const QString kIsSystem = QString(K::IsSystem);
    static const QString kRecommended = QString(K::Recommended);
    static const QString kAutoAssign = QString(K::AutoAssign);
    static const QString kAspectRatioClass = QString(K::AspectRatioClass);
    static const QString kReferenceAspectRatio = QString(K::ReferenceAspectRatio);
    static const QString kZonesKey = QString(K::Zones);
    static const QString kSectionKey = QString(K::SectionKey);
    static const QString kSectionLabel = QString(K::SectionLabel);
    static const QString kSectionOrder = QString(K::SectionOrder);
    static const QString kMasterCount = QString(K::MasterCount);

    QVariantMap map;
    map.insert(kId, preview.id);
    map.insert(kIsScrollingTemplate, preview.isScrollingTemplate);
    map.insert(kDisplayName, preview.displayName);
    if (!preview.description.isEmpty()) {
        map.insert(kDescription, preview.description);
    }
    map.insert(kZoneCount, preview.zoneCount);
    map.insert(kIsAutotile, preview.isAutotile());
    map.insert(kCategory,
               preview.isScrollingTemplate
                   ? static_cast<int>(PhosphorZones::LayoutCategory::ScrollingTemplate)
                   : (preview.isAutotile() ? static_cast<int>(PhosphorZones::LayoutCategory::Autotile)
                                           : static_cast<int>(PhosphorZones::LayoutCategory::Manual)));
    map.insert(kIsSystem, preview.isSystem);
    map.insert(kRecommended, preview.recommended);
    map.insert(kAutoAssign, preview.autoAssign);
    map.insert(kAspectRatioClass, aspectRatioClassTag(preview.aspectRatioClass));
    if (qIsFinite(preview.referenceAspectRatio) && preview.referenceAspectRatio > 0.0) {
        map.insert(kReferenceAspectRatio, preview.referenceAspectRatio);
    }

    QVariantList zones;
    zones.reserve(preview.zones.size());
    for (int i = 0; i < preview.zones.size(); ++i) {
        const int zn = i < preview.zoneNumbers.size() ? preview.zoneNumbers.at(i) : 0;
        zones.append(zoneMap(preview.zones.at(i), zn));
    }
    map.insert(kZonesKey, std::move(zones));

    if (!preview.sectionKey.isEmpty()) {
        map.insert(kSectionKey, preview.sectionKey);
        map.insert(kSectionLabel, preview.sectionLabel);
        map.insert(kSectionOrder, preview.sectionOrder);
    }

    if (preview.algorithm.has_value()) {
        writeAlgorithmFlatMap(map, preview.algorithm.value());
        map.insert(kMasterCount, preview.masterCount);
    }

    return map;
}

} // namespace PhosphorEngineRuntime
