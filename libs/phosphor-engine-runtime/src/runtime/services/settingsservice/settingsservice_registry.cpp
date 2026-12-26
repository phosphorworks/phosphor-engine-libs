// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Getter/setter/schema registry population for SettingsService:
//   * initializeRegistry — registers the mode-neutral half of the generic
//     getSetting/setSetting D-Bus surface (REGISTER_* macro block,
//     enum-validated custom setters, JSON profile-tree blob round-trips) and
//     calls the three per-mode slices
//   * validProfileTreeBlob — shared wire validation for the three profile-tree
//     blob setters
//
// The registry is split across FOUR TUs, one per family, all filling the same
// m_getters / m_setters / m_schemas maps:
//   * settingsservice_registry.cpp (this file) — core / shared
//   * settingsservice_registry_snapping.cpp — initializeRegistrySnapping()
//   * settingsservice_registry_autotile.cpp — initializeRegistryAutotile()
//   * settingsservice_registry_scrolling.cpp — initializeRegistryScrolling()
//
// BOUNDARY RULE: a key belongs to a mode TU when its name carries that mode's
// prefix or the zone family prefix — snap* / snapping* / zone* to snapping,
// autotile* to autotile, scrolling* to scrolling. Mode-neutral keys stay here:
// drag activation, the navigation / swap / span / quickLayout / cycle /
// rotate / global shortcuts, display, appearance, filtering, the animation and
// profile trees, audio spectrum, gpu, and the per-mode disable lists, which are one
// shared three-mode mechanism rather than three per-mode settings.
//
// Same class as settingsservice.cpp, split into separate TUs without changing
// the adaptor's public interface (mirrors the SettingsController multi-TU
// split, e.g. settingscontroller_pagestate.cpp). The registry contents are
// otherwise unchanged by the split itself.

#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/Interfaces.h>
#include <PhosphorEngineRuntime/Settings.h> // For concrete Settings type
#include <PhosphorEngineRuntime/ConfigDefaults.h> // ConfigDefaults range bounds + normalizeGpuDevice
#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorAnimation/ProfilePaths.h>
#include <PhosphorAnimation/ProfileTree.h>
#include <PhosphorAnimation/ShaderProfileTree.h>
#include <PhosphorCompositor/DecorationDefaults.h>
#include <PhosphorSurface/DecorationProfileTree.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <QChar>
#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLatin1Char>
#include <QMetaType>
#include <QStandardPaths>
#include <QStringList>
#include <Qt>

#include <cmath>
#include <optional>

namespace PhosphorEngineRuntime {

namespace {
// Exact-match predicate for the three window-appearance scope-token keys,
// mirroring their validStringOr schema validator's closed set. File-scope so
// the REGISTER_VALIDATED_STRING_SETTING lambdas can reach it without
// widening the macro's capture list.
bool isWindowScopeToken(const QString& requested)
{
    namespace WAS = ::PhosphorCompositor::WindowAppearanceScope;
    return requested == WAS::Tiled || requested == WAS::Normal || requested == WAS::All;
}

// Shared wire-size cap for the JSON profile-tree blobs (animation shader
// tree, surface decoration tree, and overlay shader tree) accepted over
// D-Bus.
constexpr qsizetype kMaxProfileTreeBytes = 64 * 1024;

// Shared wire validation for the three profile-tree blob setters: gate on UTF-8
// byte length — for multi-byte payloads QString::size() undercounts what a
// 64 KiB wire frame encodes to — and require a top-level JSON object. Fills
// @p outDoc with the parsed document on success.
bool validProfileTreeBlob(const QVariant& v, QJsonDocument* outDoc)
{
    const QByteArray raw = v.toString().toUtf8();
    if (raw.size() > kMaxProfileTreeBytes)
        return false;
    QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject())
        return false;
    *outDoc = std::move(doc);
    return true;
}

/// Editor shortcuts cannot be cleared to empty, contain control characters,
/// have surrounding whitespace, exceed 4 chords, or parse with Qt::Key_unknown.
bool isValidEditorShortcut(const QString& value)
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty() || value != trimmed) {
        return false;
    }
    for (const QChar ch : value) {
        if (ch.category() == QChar::Other_Control) {
            return false;
        }
    }
    // Split on chord-separating commas matching Qt's PortableText grammar: a
    // comma at the start of a chord or immediately following '+' is the comma
    // key itself, not a separator.
    QStringList chords;
    QString current;
    bool hasNonSpace = false;
    QChar lastNonSpace;
    for (const QChar ch : value) {
        if (ch == QLatin1Char(',') && hasNonSpace && lastNonSpace != QLatin1Char('+')) {
            chords.append(current);
            current.clear();
            hasNonSpace = false;
            lastNonSpace = QChar();
            continue;
        }
        current.append(ch);
        if (!ch.isSpace()) {
            hasNonSpace = true;
            lastNonSpace = ch;
        }
    }
    chords.append(current);
    if (chords.isEmpty() || chords.size() > 4) {
        return false;
    }
    for (const QString& chord : chords) {
        if (chord.trimmed().isEmpty()) {
            return false;
        }
    }
    const QKeySequence parsed = QKeySequence::fromString(value, QKeySequence::PortableText);
    if (parsed.isEmpty() || parsed.count() != chords.size()) {
        return false;
    }
    for (int i = 0; i < parsed.count(); ++i) {
        if (parsed[i].key() == Qt::Key_unknown) {
            return false;
        }
    }
    return true;
}

constexpr int kValidEditorModifierMask = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;

/// Matches the Editor.* modifier schema validator: Qt::NoModifier or any
/// combination of Shift, Control, Alt and Meta.
bool isValidEditorModifierMask(int value)
{
    return value == Qt::NoModifier || (value & kValidEditorModifierMask) == value;
}

bool isNumericVariantType(int typeId)
{
    return typeId == QMetaType::Double || typeId == QMetaType::Float || typeId == QMetaType::Int
        || typeId == QMetaType::UInt || typeId == QMetaType::LongLong || typeId == QMetaType::ULongLong;
}

std::optional<int> parseEditorModifierMask(const QVariant& v)
{
    switch (v.typeId()) {
    case QMetaType::Int:
    case QMetaType::LongLong: {
        bool ok = false;
        const qlonglong val = v.toLongLong(&ok);
        if (!ok || val < 0 || val > kValidEditorModifierMask) {
            return std::nullopt;
        }
        const int mask = static_cast<int>(val);
        return isValidEditorModifierMask(mask) ? std::optional<int>(mask) : std::nullopt;
    }
    case QMetaType::UInt:
    case QMetaType::ULongLong: {
        bool ok = false;
        const qulonglong val = v.toULongLong(&ok);
        if (!ok || val > static_cast<qulonglong>(kValidEditorModifierMask)) {
            return std::nullopt;
        }
        const int mask = static_cast<int>(val);
        return isValidEditorModifierMask(mask) ? std::optional<int>(mask) : std::nullopt;
    }
    default:
        return std::nullopt;
    }
}
}

// Note: Macros are defined in initializeRegistry() to avoid namespace pollution

void SettingsService::initializeRegistry()
{
// Register getters and setters for all settings
// This registry pattern allows adding new settings without modifying setSetting()
// Using macros to reduce repetition

// Helper macros
#define REGISTER_STRING_SETTING(name, getter, setter)                                                                  \
    m_getters[QStringLiteral(name)] = [this]() {                                                                       \
        return m_settings->getter();                                                                                   \
    };                                                                                                                 \
    m_setters[QStringLiteral(name)] = [this](const QVariant& v) {                                                      \
        m_settings->setter(v.toString());                                                                              \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(name)] = QStringLiteral("string");

// For token-enum string keys whose store validator COERCES an unrecognized
// token to the default: the plain string form would report success while the
// store silently substituted, which is the accept-then-discard failure the
// color setter's comment names. Validate BEFORE writing — a
// write-then-revert would emit the key's NOTIFY twice (once with the
// coerced wrong value) and run its consumers on both, and would refuse
// legal non-canonical spellings the store itself normalizes. @p acceptExpr
// is a bool expression over `requested`; the case-normalizing keys accept
// any spelling their option set contains after lower/trim (the store
// canonicalizes on write), matching the gpuDevice custom setter's
// tolerance, while the scope keys are exact-match like their validStringOr
// schema validator.
#define REGISTER_VALIDATED_STRING_SETTING(name, getter, setter, acceptExpr)                                            \
    m_getters[QStringLiteral(name)] = [this]() {                                                                       \
        return m_settings->getter();                                                                                   \
    };                                                                                                                 \
    m_setters[QStringLiteral(name)] = [this](const QVariant& v) {                                                      \
        const QString requested = v.toString();                                                                        \
        if (!(acceptExpr)) {                                                                                           \
            return false;                                                                                              \
        }                                                                                                              \
        m_settings->setter(requested);                                                                                 \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(name)] = QStringLiteral("string");

#define REGISTER_BOOL_SETTING(name, getter, setter)                                                                    \
    m_getters[QStringLiteral(name)] = [this]() {                                                                       \
        return m_settings->getter();                                                                                   \
    };                                                                                                                 \
    m_setters[QStringLiteral(name)] = [this](const QVariant& v) {                                                      \
        m_settings->setter(v.toBool());                                                                                \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(name)] = QStringLiteral("bool");

#define REGISTER_INT_SETTING(name, getter, setter)                                                                     \
    m_getters[QStringLiteral(name)] = [this]() {                                                                       \
        return m_settings->getter();                                                                                   \
    };                                                                                                                 \
    m_setters[QStringLiteral(name)] = [this](const QVariant& v) {                                                      \
        bool ok = false;                                                                                               \
        const int parsed = v.toInt(&ok);                                                                               \
        if (!ok) {                                                                                                     \
            return false;                                                                                              \
        }                                                                                                              \
        m_settings->setter(parsed);                                                                                    \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(name)] = QStringLiteral("int");

// Numeric keys accept out-of-range values and report success while the store
// validator CLAMPS: deliberate — a clamp lands on the nearest legal value
// (unlike the token-enum substitution the validated-string form refuses),
// and rejecting would break sloppy-but-harmless callers for no gain. The
// labelFontSizeScale custom setter shows the stricter pattern where a key
// wants it.
//
// A value of the wrong TYPE is a different matter and is refused. D-Bus is a
// system boundary, and an unparseable payload has no nearest legal value to
// clamp to: QVariant::toInt() would hand the setter a silent 0 and the call
// would report success, which is indistinguishable from the caller deliberately
// writing 0.
//
// REGISTER_DOUBLE_SETTING_KEYED is the body. @p keyExpr is any QString
// expression, so a key whose name is a constant shared with its remote
// readers (PhosphorProtocol::Service::SettingProperty) registers through that
// constant. REGISTER_DOUBLE_SETTING is the string-literal form of it.
#define REGISTER_DOUBLE_SETTING_KEYED(keyExpr, getter, setter)                                                         \
    m_getters[keyExpr] = [this]() {                                                                                    \
        return m_settings->getter();                                                                                   \
    };                                                                                                                 \
    m_setters[keyExpr] = [this](const QVariant& v) {                                                                   \
        bool ok = false;                                                                                               \
        const double parsed = v.toDouble(&ok);                                                                         \
        if (!ok) {                                                                                                     \
            return false;                                                                                              \
        }                                                                                                              \
        m_settings->setter(parsed);                                                                                    \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[keyExpr] = QStringLiteral("double");
#define REGISTER_DOUBLE_SETTING(name, getter, setter)                                                                  \
    REGISTER_DOUBLE_SETTING_KEYED(QStringLiteral(name), getter, setter)

// Unlike the numeric macros, the color setter can be handed a string that
// names no color at all. Parsing it and storing the resulting invalid QColor
// would leave the old value in place while setSetting reported success, which
// is the one thing its documented post-condition must not do. Reject instead:
// a malformed hex returns false and the caller sees the write fail. The
// empty string (the stored theme-fallback sentinel) puts the key back on the
// theme, through the QColor setter's invalid-color branch. The getter marshals the RESOLVED color;
// the resolution chain (resolvedSystemColor / the stored #AARRGGBB) cannot
// produce an invalid QColor, so no isValid() guard is needed before name().
// The stored sentinel itself is visible through the *Raw companion keys.
#define REGISTER_COLOR_SETTING(keyName, getter, setter)                                                                \
    m_getters[QStringLiteral(keyName)] = [this]() {                                                                    \
        QColor color = m_settings->getter();                                                                           \
        return color.name(QColor::HexArgb);                                                                            \
    };                                                                                                                 \
    m_setters[QStringLiteral(keyName)] = [this](const QVariant& v) {                                                   \
        const QString s = v.toString();                                                                                \
        if (s.isEmpty()) {                                                                                             \
            m_settings->setter(QColor());                                                                              \
            return true;                                                                                               \
        }                                                                                                              \
        const QColor parsed(s);                                                                                        \
        if (!parsed.isValid()) {                                                                                       \
            return false;                                                                                              \
        }                                                                                                              \
        m_settings->setter(parsed);                                                                                    \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(keyName)] = QStringLiteral("color");

#define REGISTER_STRINGLIST_SETTING(name, getter, setter)                                                              \
    m_getters[QStringLiteral(name)] = [this]() {                                                                       \
        return m_settings->getter();                                                                                   \
    };                                                                                                                 \
    m_setters[QStringLiteral(name)] = [this](const QVariant& v) {                                                      \
        m_settings->setter(v.toStringList());                                                                          \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(name)] = QStringLiteral("stringlist");

    // Concrete Settings pointer for properties not on ISettings interface.
    // The per-screen override API is fully on ISettings — this cast is
    // used only by the REGISTER_CONCRETE_* macros below for dozens of
    // global properties that haven't been hoisted to the segregated
    // interfaces yet. Every REGISTER_CONCRETE_* call site is wrapped in
    // an `if (concrete)` block, so test backends that don't supply a
    // concrete Settings simply don't register those keys — setSetting
    // returns "key not found" instead of dereferencing a null pointer.
    //
    // That key loss is a known cost of the backlog, NOT a sanctioned pattern
    // for new keys. The house rule is the one isettings.h states above
    // setScrollingTabIndicatorEnabled: give the key a virtual with a no-op
    // default so it registers through the interface and survives a
    // non-Settings backend. Prefer that for anything added from here on;
    // REGISTER_CONCRETE_* is for the keys not yet hoisted.
    auto* concrete = qobject_cast<Settings*>(m_settings);

// Macro for concrete Settings entries (same pattern as REGISTER_* but captures
// 'concrete'). Only the string form is left here: the bool / int / double
// forms went with the keys that used them when the registry split into
// per-mode TUs, and each mode TU carries its own copy of whichever forms it
// needs (the scrolling TU also carries the ISettings-flavored
// REGISTER_THEME_FALLBACK_COLOR_SETTING; no concrete color form exists).
#define REGISTER_CONCRETE_STRING(name, getter, setter)                                                                 \
    m_getters[QStringLiteral(name)] = [concrete]() {                                                                   \
        return concrete->getter();                                                                                     \
    };                                                                                                                 \
    m_setters[QStringLiteral(name)] = [concrete](const QVariant& v) {                                                  \
        if (v.typeId() != QMetaType::QString && v.typeId() != QMetaType::QByteArray) {                                 \
            return false;                                                                                              \
        }                                                                                                              \
        concrete->setter(v.toString());                                                                                \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(name)] = QStringLiteral("string");

    // Activation settings — drag activation triggers list (multi-bind)
    m_getters[QStringLiteral("dragActivationTriggers")] = [this]() {
        return QVariant::fromValue(m_settings->dragActivationTriggers());
    };
    m_setters[QStringLiteral("dragActivationTriggers")] = [this](const QVariant& v) {
        // Refuse rather than store less than was sent: isWholeTriggerList
        // turns away a non-list and a list the schema would shrink.
        if (!PhosphorEngineRuntime::isWholeTriggerList(v, &PhosphorEngineRuntime::canonicalTriggerList)) {
            return false;
        }
        m_settings->setDragActivationTriggers(v.toList());
        return true;
    };
    // "maplist" for the same reason as the two drag-insert twins: the payload
    // is a list of trigger maps.
    m_schemas[QStringLiteral("dragActivationTriggers")] = QStringLiteral("maplist");

    REGISTER_BOOL_SETTING("toggleActivation", toggleActivation, setToggleActivation)
    REGISTER_INT_SETTING("dragActivationGraceMs", dragActivationGraceMs, setDragActivationGraceMs)

    // Display settings
    REGISTER_BOOL_SETTING("showZonesOnAllMonitors", showZonesOnAllMonitors, setShowZonesOnAllMonitors)
    REGISTER_BOOL_SETTING("showZoneNumbers", showZoneNumbers, setShowZoneNumbers)
    REGISTER_BOOL_SETTING("flashZonesOnSwitch", flashZonesOnSwitch, setFlashZonesOnSwitch)
    REGISTER_BOOL_SETTING("showOsdOnLayoutSwitch", showOsdOnLayoutSwitch, setShowOsdOnLayoutSwitch)
    REGISTER_BOOL_SETTING("showOsdOnDesktopSwitch", showOsdOnDesktopSwitch, setShowOsdOnDesktopSwitch)
    REGISTER_BOOL_SETTING("showNavigationOsd", showNavigationOsd, setShowNavigationOsd)
    REGISTER_BOOL_SETTING("showOsd", showOsd, setShowOsd)
    // overlayDisplayMode: enum (0=ZoneRectangles, 1=LayoutPreview)
    m_getters[QStringLiteral("overlayDisplayMode")] = [this]() {
        return static_cast<int>(m_settings->overlayDisplayMode());
    };
    m_setters[QStringLiteral("overlayDisplayMode")] = [this](const QVariant& v) {
        int val = v.toInt();
        if (val >= ConfigDefaults::overlayDisplayModeMin() && val <= ConfigDefaults::overlayDisplayModeMax()) {
            m_settings->setOverlayDisplayMode(static_cast<OverlayDisplayMode>(val));
            return true;
        }
        return false;
    };
    m_schemas[QStringLiteral("overlayDisplayMode")] = QStringLiteral("int");
    // Per-mode disable lists — one entry per (context, mode) pair, three
    // contexts by three modes — because both the read and the write need a
    // Mode argument that the REGISTER_STRINGLIST_SETTING macro doesn't
    // expose. Pre-v3 these were a single set of three keys whose values
    // silently gated every mode; the new wire schema names the mode
    // explicitly so consumers can't conflate.
#define REGISTER_PER_MODE_DISABLE(keyName, modeEnum, getterFn, setterFn)                                               \
    m_getters[QStringLiteral(keyName)] = [this]() {                                                                    \
        return m_settings->getterFn(modeEnum);                                                                         \
    };                                                                                                                 \
    m_setters[QStringLiteral(keyName)] = [this](const QVariant& v) {                                                   \
        return m_settings->setterFn(modeEnum, v.toStringList());                                                       \
    };                                                                                                                 \
    m_schemas[QStringLiteral(keyName)] = QStringLiteral("stringlist");

    REGISTER_PER_MODE_DISABLE("snappingDisabledMonitors", PhosphorZones::AssignmentEntry::Snapping, disabledMonitors,
                              setDisabledMonitors)
    REGISTER_PER_MODE_DISABLE("autotileDisabledMonitors", PhosphorZones::AssignmentEntry::Autotile, disabledMonitors,
                              setDisabledMonitors)
    REGISTER_PER_MODE_DISABLE("snappingDisabledDesktops", PhosphorZones::AssignmentEntry::Snapping, disabledDesktops,
                              setDisabledDesktops)
    REGISTER_PER_MODE_DISABLE("autotileDisabledDesktops", PhosphorZones::AssignmentEntry::Autotile, disabledDesktops,
                              setDisabledDesktops)
    REGISTER_PER_MODE_DISABLE("snappingDisabledActivities", PhosphorZones::AssignmentEntry::Snapping,
                              disabledActivities, setDisabledActivities)
    REGISTER_PER_MODE_DISABLE("autotileDisabledActivities", PhosphorZones::AssignmentEntry::Autotile,
                              disabledActivities, setDisabledActivities)
    // Scrolling tier: the daemon consults handleForMode(..., Scrolling)
    // (updateEngineScreens' derive phase and the scroll shortcut gate), so
    // the wire must be able to populate these lists like the other modes'.
    REGISTER_PER_MODE_DISABLE("scrollingDisabledMonitors", PhosphorZones::AssignmentEntry::Scrolling, disabledMonitors,
                              setDisabledMonitors)
    REGISTER_PER_MODE_DISABLE("scrollingDisabledDesktops", PhosphorZones::AssignmentEntry::Scrolling, disabledDesktops,
                              setDisabledDesktops)
    REGISTER_PER_MODE_DISABLE("scrollingDisabledActivities", PhosphorZones::AssignmentEntry::Scrolling,
                              disabledActivities, setDisabledActivities)
#undef REGISTER_PER_MODE_DISABLE

    // Appearance settings. The zone colors marshal RESOLVED (the getter
    // serves a concrete palette-derived color while the stored value is the
    // empty theme-fallback sentinel), so the wire keeps its concrete-color
    // contract; setting one over D-Bus pins a concrete color, and writing
    // the empty sentinel puts it back on the theme. The stored follow/pin state itself is readable and writable
    // through the *Raw companion keys registered further down.
    REGISTER_COLOR_SETTING("highlightColor", highlightColor, setHighlightColor)
    REGISTER_COLOR_SETTING("inactiveColor", inactiveColor, setInactiveColor)
    REGISTER_COLOR_SETTING("borderColor", borderColor, setBorderColor)
    REGISTER_COLOR_SETTING("labelFontColor", labelFontColor, setLabelFontColor)
    REGISTER_DOUBLE_SETTING("activeOpacity", activeOpacity, setActiveOpacity)
    REGISTER_DOUBLE_SETTING("inactiveOpacity", inactiveOpacity, setInactiveOpacity)
    REGISTER_INT_SETTING("borderWidth", borderWidth, setBorderWidth)
    REGISTER_INT_SETTING("borderRadius", borderRadius, setBorderRadius)

    // Window decoration appearance (config-backed default the KWin effect resolves
    // against, with user rules overriding per slot).
    //
    // The three color keys are theme-fallback strings whose EMPTY sentinel
    // means "follow the zone highlight / inactive color" — which itself
    // follows the system palette only while unpinned, so a pinned zone
    // color flows through to an unpinned window color by design. The
    // sentinel is RESOLVED here, before the value crosses D-Bus: the
    // effect's settings reader treats an empty color reply as version skew
    // and drops it, so the wire must only ever carry concrete colors. The
    // resolution targets are the same system colors the effect resolves a
    // rule-side "accent" token against (zone highlight for the active/tint
    // slots, zone inactive for the inactive slot), so config-default and
    // rule-side accent stay one color. The setter accepts the empty sentinel
    // or any color QColor parses, rejecting garbage at the boundary the
    // way REGISTER_THEME_FALLBACK_COLOR_SETTING (the scrolling TU's
    // raw-string form) does — every themeColor-vocabulary key accepts the
    // same sentinel. The stored sentinel is visible through the
    // *Raw companion keys registered below.
#define REGISTER_RESOLVED_FALLBACK_COLOR(keyName, getter, setter, resolver)                                            \
    m_getters[QStringLiteral(keyName)] = [this]() {                                                                    \
        const QString raw = m_settings->getter();                                                                      \
        return raw.isEmpty() ? m_settings->resolver().name(QColor::HexArgb) : raw;                                     \
    };                                                                                                                 \
    m_setters[QStringLiteral(keyName)] = [this](const QVariant& v) {                                                   \
        QString s = v.toString();                                                                                      \
        if (!s.isEmpty() && !QColor(s).isValid()) {                                                                    \
            return false;                                                                                              \
        }                                                                                                              \
        m_settings->setter(s);                                                                                         \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(keyName)] = QStringLiteral("color");

    REGISTER_BOOL_SETTING("showWindowBorder", showWindowBorder, setShowWindowBorder)
    REGISTER_VALIDATED_STRING_SETTING("windowBorderScope", windowBorderScope, setWindowBorderScope,
                                      isWindowScopeToken(requested))
    REGISTER_INT_SETTING("windowBorderWidth", windowBorderWidth, setWindowBorderWidth)
    REGISTER_INT_SETTING("windowBorderRadius", windowBorderRadius, setWindowBorderRadius)
    REGISTER_RESOLVED_FALLBACK_COLOR("windowBorderColorActive", windowBorderColorActive, setWindowBorderColorActive,
                                     highlightColor)
    REGISTER_RESOLVED_FALLBACK_COLOR("windowBorderColorInactive", windowBorderColorInactive,
                                     setWindowBorderColorInactive, inactiveColor)
    REGISTER_BOOL_SETTING("hideWindowTitleBars", hideWindowTitleBars, setHideWindowTitleBars)
    REGISTER_VALIDATED_STRING_SETTING("windowTitleBarScope", windowTitleBarScope, setWindowTitleBarScope,
                                      isWindowScopeToken(requested))
    // Plain opacity+tint layer (same config-backed-default model as the
    // border block above); the tint color resolves like the active border.
    REGISTER_BOOL_SETTING("showWindowOpacityTint", showWindowOpacityTint, setShowWindowOpacityTint)
    REGISTER_VALIDATED_STRING_SETTING("windowOpacityTintScope", windowOpacityTintScope, setWindowOpacityTintScope,
                                      isWindowScopeToken(requested))
    REGISTER_DOUBLE_SETTING("windowOpacity", windowOpacity, setWindowOpacity)
    REGISTER_DOUBLE_SETTING("windowTintStrength", windowTintStrength, setWindowTintStrength)
    REGISTER_RESOLVED_FALLBACK_COLOR("windowTintColor", windowTintColor, setWindowTintColor, highlightColor)
#undef REGISTER_RESOLVED_FALLBACK_COLOR

    // Companion RAW keys for every resolved theme-fallback color above. The
    // resolved keys can never carry the sentinel (their getters resolve it
    // away), which made a getAllSettings → setSettings round-trip silently
    // pin every following color and left external clients no way to READ
    // the follow/pin state. The raw keys serve the stored string verbatim
    // (empty = following) and their setters store verbatim, so a client
    // that wants an exact pin or an un-pin has an unambiguous surface — and
    // the documented round-trip is lossless again by construction ON A
    // CONCRETE Settings backend: QVariantMap iterates keys sorted, so
    // "<key>Raw" is always applied after "<key>" and the sentinel state
    // wins. (A bare-ISettings backend registers only the three window raws,
    // so the four zone colors still pin on a round-trip there — every
    // production composition root passes the concrete Settings.) Schema
    // token "themeColor" distinguishes them from plain strings for
    // schema-aware clients.
// @p capture names the one object each flavor needs (`this` for the
// m_settings forms, `concrete` for the zone raws) so neither flavor carries
// an unused capture.
#define REGISTER_RAW_THEME_COLOR(keyName, capture, obj, getter, setter)                                                \
    m_getters[QStringLiteral(keyName)] = [capture]() {                                                                 \
        return obj->getter();                                                                                          \
    };                                                                                                                 \
    m_setters[QStringLiteral(keyName)] = [capture](const QVariant& v) {                                                \
        QString s = v.toString();                                                                                      \
        if (!s.isEmpty() && !QColor(s).isValid()) {                                                                    \
            return false;                                                                                              \
        }                                                                                                              \
        obj->setter(s);                                                                                                \
        return true;                                                                                                   \
    };                                                                                                                 \
    m_schemas[QStringLiteral(keyName)] = QStringLiteral("themeColor");

    REGISTER_RAW_THEME_COLOR("windowBorderColorActiveRaw", this, m_settings, windowBorderColorActive,
                             setWindowBorderColorActive)
    REGISTER_RAW_THEME_COLOR("windowBorderColorInactiveRaw", this, m_settings, windowBorderColorInactive,
                             setWindowBorderColorInactive)
    REGISTER_RAW_THEME_COLOR("windowTintColorRaw", this, m_settings, windowTintColor, setWindowTintColor)
    // The zone quartet's raw accessors live on the concrete Settings only.
    if (concrete) {
        REGISTER_RAW_THEME_COLOR("highlightColorRaw", concrete, concrete, highlightColorRaw, setHighlightColorRaw)
        REGISTER_RAW_THEME_COLOR("inactiveColorRaw", concrete, concrete, inactiveColorRaw, setInactiveColorRaw)
        REGISTER_RAW_THEME_COLOR("borderColorRaw", concrete, concrete, borderColorRaw, setBorderColorRaw)
        REGISTER_RAW_THEME_COLOR("labelFontColorRaw", concrete, concrete, labelFontColorRaw, setLabelFontColorRaw)
    }
#undef REGISTER_RAW_THEME_COLOR
    REGISTER_INT_SETTING("focusFadeDuration", focusFadeDuration, setFocusFadeDuration)
    REGISTER_STRING_SETTING("labelFontFamily", labelFontFamily, setLabelFontFamily)
    // Custom setter with range validation instead of REGISTER_DOUBLE_SETTING.
    // Bounds through ConfigDefaults, per CLAUDE.md's rule that config values
    // route through the accessors: with the numbers inlined this guard and the
    // schema's clamp were two independently-maintained spellings of the same
    // range, and retuning one left the other rejecting values the other
    // accepts.
    m_getters[QStringLiteral("labelFontSizeScale")] = [this]() {
        return m_settings->labelFontSizeScale();
    };
    m_setters[QStringLiteral("labelFontSizeScale")] = [this](const QVariant& v) {
        bool ok;
        double val = v.toDouble(&ok);
        if (!ok || val < ConfigDefaults::labelFontSizeScaleMin() || val > ConfigDefaults::labelFontSizeScaleMax()) {
            return false;
        }
        m_settings->setLabelFontSizeScale(val);
        return true;
    };
    m_schemas[QStringLiteral("labelFontSizeScale")] = QStringLiteral("double");
    REGISTER_INT_SETTING("labelFontWeight", labelFontWeight, setLabelFontWeight)
    REGISTER_BOOL_SETTING("labelFontItalic", labelFontItalic, setLabelFontItalic)
    REGISTER_BOOL_SETTING("labelFontUnderline", labelFontUnderline, setLabelFontUnderline)
    REGISTER_BOOL_SETTING("labelFontStrikeout", labelFontStrikeout, setLabelFontStrikeout)
    // The host's own settings (for example renderingBackend and gpuDevice)
    // are not registered here: the host adds them with
    // registerHostSetting().
    REGISTER_INT_SETTING("shaderFrameRate", shaderFrameRate, setShaderFrameRate)
    REGISTER_BOOL_SETTING("enableAudioVisualizer", enableAudioVisualizer, setEnableAudioVisualizer)
    REGISTER_INT_SETTING("audioSpectrumBarCount", audioSpectrumBarCount, setAudioSpectrumBarCount)
    // The full audio spectrum analysis parameter set (Shaders.Audio). The compositor
    // effect runs its own PipeWire spectrum provider and pulls every knob through this
    // map via loadSettingAsync, so each one must be registered here. An unregistered key
    // answers with a D-Bus error, the effect's value callback never runs, and the
    // knob is stuck on the effect's own built-in default with nothing to show for it
    // but a daemon-side warning.
    REGISTER_BOOL_SETTING("audioAutosens", audioAutosens, setAudioAutosens)
    REGISTER_INT_SETTING("audioSensitivity", audioSensitivity, setAudioSensitivity)
    REGISTER_INT_SETTING("audioNoiseReduction", audioNoiseReduction, setAudioNoiseReduction)
    REGISTER_INT_SETTING("audioLowerCutoffHz", audioLowerCutoffHz, setAudioLowerCutoffHz)
    REGISTER_INT_SETTING("audioHigherCutoffHz", audioHigherCutoffHz, setAudioHigherCutoffHz)
    REGISTER_BOOL_SETTING("audioMonstercat", audioMonstercat, setAudioMonstercat)
    REGISTER_BOOL_SETTING("audioWaves", audioWaves, setAudioWaves)
    REGISTER_VALIDATED_STRING_SETTING("audioChannelMode", audioChannelMode, setAudioChannelMode,
                                      ConfigDefaults::audioChannelModeOptions().contains(requested.toLower().trimmed()))
    REGISTER_BOOL_SETTING("audioReverse", audioReverse, setAudioReverse)
    REGISTER_INT_SETTING("audioExtraSmoothing", audioExtraSmoothing, setAudioExtraSmoothing)
    REGISTER_STRING_SETTING("audioInputSource", audioInputSource, setAudioInputSource)

    // Window filtering — the per-app / per-class exclusion lists
    // (excludedApplications, excludedWindowClasses) retired in v4 along
    // with their settings page; only the two global size thresholds below remain.
    REGISTER_INT_SETTING("minimumWindowWidth", minimumWindowWidth, setMinimumWindowWidth)
    REGISTER_INT_SETTING("minimumWindowHeight", minimumWindowHeight, setMinimumWindowHeight)

    // Animation window filtering — exposed on the same getSetting/setSetting
    // wire as the snapping/tiling exclusions but stored independently so a
    // user can disable animations for an app while still snapping it.
    REGISTER_BOOL_SETTING("animationExcludeTransientWindows", animationExcludeTransientWindows,
                          setAnimationExcludeTransientWindows)
    REGISTER_BOOL_SETTING("animationExcludeNotificationsAndOsd", animationExcludeNotificationsAndOsd,
                          setAnimationExcludeNotificationsAndOsd)
    REGISTER_INT_SETTING("animationMinimumWindowWidth", animationMinimumWindowWidth, setAnimationMinimumWindowWidth)
    REGISTER_INT_SETTING("animationMinimumWindowHeight", animationMinimumWindowHeight, setAnimationMinimumWindowHeight)

    // Decoration window filtering — same getSetting/setSetting wire, stored
    // independently so the KWin effect's border pass can be tuned separately
    // from snapping and animation filtering.
    REGISTER_BOOL_SETTING("decorationExcludeTransientWindows", decorationExcludeTransientWindows,
                          setDecorationExcludeTransientWindows)
    REGISTER_INT_SETTING("decorationMinimumWindowWidth", decorationMinimumWindowWidth, setDecorationMinimumWindowWidth)
    REGISTER_INT_SETTING("decorationMinimumWindowHeight", decorationMinimumWindowHeight,
                         setDecorationMinimumWindowHeight)

    // Decoration performance (Decorations.Performance). The KWin effect fetches these
    // by name over getSetting, which resolves through THIS registry, not through Qt
    // property reflection — so leaving a key out here disables the setting on the
    // effect side however complete the rest of its wiring looks. That is not
    // hypothetical: the original trio (AnimateFocusedOnly, PauseWhenIdle,
    // IdleTimeoutSec) was missing once, and because getSetting then answered an
    // unknown key with a valid empty string, PauseWhenIdle's default of true was
    // being read back as false on every startup. A contract test of the
    // daemon's D-Bus registry is the tripwire for the next one.
    //
    // The effect fetches AnimateFocusedOnly, PauseWhenIdle, and
    // BlurScaleMultiplier via loadSettingAsync; decorationIdleTimeoutSec is read
    // by the daemon directly, but registering it keeps the wire surface complete
    // (getSettingKeys / getAllSettingSchemas enumerate this map).
    REGISTER_BOOL_SETTING("decorationAnimateFocusedOnly", decorationAnimateFocusedOnly, setDecorationAnimateFocusedOnly)
    REGISTER_BOOL_SETTING("decorationPauseWhenIdle", decorationPauseWhenIdle, setDecorationPauseWhenIdle)
    REGISTER_INT_SETTING("decorationIdleTimeoutSec", decorationIdleTimeoutSec, setDecorationIdleTimeoutSec)
    // Through the protocol constant, not a literal: the KWin effect and the
    // Phosphor shell fetch this key by the same constant.
    REGISTER_DOUBLE_SETTING_KEYED(QString(PhosphorProtocol::Service::SettingProperty::DecorationBlurScaleMultiplier),
                                  decorationBlurScaleMultiplier, setDecorationBlurScaleMultiplier)
    // Also fetched by the effect via loadSettingAsync, and subject to the same
    // unknown-key trap the comment above describes: it is default-TRUE, so a
    // missing entry here would read back as false and quietly disable the
    // fullscreen suppression on every startup.
    REGISTER_BOOL_SETTING("decorationSuppressWhileFullscreen", decorationSuppressWhileFullscreen,
                          setDecorationSuppressWhileFullscreen)
    // animationExcludedApplications / animationExcludedWindowClasses
    // retired in v4 — folded into ExcludeAnimations Rules; the
    // effect derives its animation exclusion rule set from the unified
    // store via the Rules.rulesChanged subscription instead.

    // Animation settings (global — applies to snapping and autotiling)
    REGISTER_BOOL_SETTING("animationsEnabled", animationsEnabled, setAnimationsEnabled)
    REGISTER_INT_SETTING("animationDuration", animationDuration, setAnimationDuration)
    REGISTER_STRING_SETTING("animationEasingCurve", animationEasingCurve, setAnimationEasingCurve)
    REGISTER_INT_SETTING("animationMinDistance", animationMinDistance, setAnimationMinDistance)
    REGISTER_INT_SETTING("animationSequenceMode", animationSequenceMode, setAnimationSequenceMode)
    REGISTER_INT_SETTING("animationStaggerInterval", animationStaggerInterval, setAnimationStaggerInterval)

    // Phase 6: shader profile tree (JSON blob round-trip via D-Bus)
    if (concrete) {
        m_getters[QString(PhosphorProtocol::Service::SettingProperty::ShaderProfileTree)] = [concrete]() {
            return QString::fromUtf8(
                QJsonDocument(concrete->shaderProfileTree().toJson()).toJson(QJsonDocument::Compact));
        };
        m_setters[QString(PhosphorProtocol::Service::SettingProperty::ShaderProfileTree)] =
            [concrete](const QVariant& v) -> bool {
            QJsonDocument doc;
            if (!validProfileTreeBlob(v, &doc))
                return false;
            concrete->setShaderProfileTree(PhosphorAnimationShaders::ShaderProfileTree::fromJson(doc.object()));
            return true;
        };
        m_schemas[QString(PhosphorProtocol::Service::SettingProperty::ShaderProfileTree)] = QStringLiteral("string");
    }

    // Per-event motion-profile tree (read-only, JSON blob round-trip).
    //
    // The merged per-event `PhosphorAnimation::Profile` set — every
    // entry the daemon's `m_profileRegistry` holds, which is the SAME
    // registry the OverlayService SurfaceAnimator resolves OSD / popup
    // durations from. Settings persists per-event overrides in the
    // `Animations/MotionProfileTree` config key; the daemon's
    // motionProfileTreeChanged handler installs them into the registry via
    // `installMotionProfileTree`, and `publishActiveAnimationProfile`
    // registers the settings-driven `Global` profile on top.
    //
    // The kwin-effect lives in a separate process and cannot share the
    // registry object, so the merged set is flattened into a
    // `ProfileTree` and shipped over the bus: `Global` becomes the
    // tree baseline, every other path an override.
    //
    // The effect does NOT read that baseline. It seeds `overlayChainOnto` with
    // its own animator profile (the global duration and curve it already has
    // from the plain settings keys) and overlays the tree's per-path entries
    // onto it, and overlayChainOnto skips the tree's own baseline by design.
    // The baseline is written anyway so the shipped tree is a complete
    // serialization of the registry rather than a lossy one. Note the
    // consequence: the global's minDistance, sequenceMode and staggerInterval
    // reach the daemon's SurfaceAnimator but have no route to the compositor.
    //
    // Read-only — Settings owns the authoritative config key, never the effect.
    if (m_profileRegistry) {
        auto* registry = m_profileRegistry;
        m_getters[QString(PhosphorProtocol::Service::SettingProperty::MotionProfileTree)] = [registry]() {
            // Seed-owned family defaults must NOT ship: every non-Global entry
            // below becomes a tree OVERRIDE, and an override's engaged fields
            // beat the effect's animator baseline in overlayChainOnto — a
            // `window` seed would pin all window legs to its duration/curve and
            // turn the global animation settings into a no-op (#795). Only
            // user-authored per-event profiles may outrank the baseline.
            const QHash<QString, PhosphorAnimation::Profile> profiles = registry->snapshotExcludingLowPrecedence();
            PhosphorAnimation::ProfileTree tree;
            for (auto it = profiles.constBegin(); it != profiles.constEnd(); ++it) {
                if (it.key() == PhosphorAnimation::ProfilePaths::Global) {
                    tree.setBaseline(it.value());
                } else {
                    tree.setOverride(it.key(), it.value());
                }
            }
            return QString::fromUtf8(QJsonDocument(tree.toJson()).toJson(QJsonDocument::Compact));
        };
        m_schemas[QString(PhosphorProtocol::Service::SettingProperty::MotionProfileTree)] = QStringLiteral("string");
    }

    // Phase 6: shader search paths (read-only, for KWin effect registry population).
    // Serialized as a JSON array string — QStringList in QDBusVariant can
    // deserialize as QDBusArgument on the receiving side, making toStringList()
    // return empty. Cached on first access since XDG dirs don't change at runtime.
    m_getters[QString(PhosphorProtocol::Service::SettingProperty::AnimationShaderSearchPaths)] = [this]() {
        if (!m_cachedShaderSearchPaths.isEmpty()) {
            return m_cachedShaderSearchPaths;
        }
        QStringList paths = QStandardPaths::locateAll(
            QStandardPaths::GenericDataLocation, ConfigDefaults::animationsSubdir(), QStandardPaths::LocateDirectory);
        // REVERSE into ascending priority, exactly as the daemon's own registry
        // population does (shader_warmup.cpp). This list is registered verbatim
        // by the effect via addSearchPaths, and MetadataPackScanStrategy
        // reverse-iterates the registered paths and applies first-wins on an id
        // collision — so it requires lowest-priority-FIRST, while locateAll
        // hands back highest-priority-first. Publishing locateAll's order made
        // the strategy examine /usr/share before the user dir, so a user pack
        // that deliberately overrides a bundled id ("window-morph") was silently
        // shadowed in the COMPOSITOR while the daemon (which reverses) honored
        // it — the same pack id resolving to different files in the two
        // processes.
        std::reverse(paths.begin(), paths.end());
        const QString userDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + ConfigDefaults::userAnimationsSubdir();
        if (!paths.contains(userDir))
            paths.append(userDir);
        m_cachedShaderSearchPaths =
            QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(paths)).toJson(QJsonDocument::Compact));
        return m_cachedShaderSearchPaths;
    };
    m_schemas[QString(PhosphorProtocol::Service::SettingProperty::AnimationShaderSearchPaths)] =
        QStringLiteral("string");

    // The shared inner/outer gaps (the Gaps group). The editor reads the
    // resolved values over D-Bus, and the Phosphor shell's desktop style
    // writes them here rather than into config.json behind the daemon's back,
    // so the geometry cascade sees the change through the setters' signals.
    // All seven are on the ISettings geometry interface
    // (IZoneGeometrySettings), so they register through m_settings like
    // adjacentThreshold and a non-Settings backend keeps the keys. The
    // setters clamp through the config schema, as setSetting documents.
    const auto registerGap = [this](QLatin1String key, int (ISettings::*getter)() const,
                                    void (ISettings::*setter)(int)) {
        m_getters[QString(key)] = [this, getter]() {
            return QVariant((m_settings->*getter)());
        };
        m_setters[QString(key)] = [this, setter](const QVariant& v) {
            bool ok = false;
            const int parsed = v.toInt(&ok);
            if (!ok) {
                return false;
            }
            (m_settings->*setter)(parsed);
            return true;
        };
        m_schemas[QString(key)] = QStringLiteral("int");
    };
    namespace Key = PhosphorProtocol::Service::SettingProperty;
    registerGap(Key::InnerGap, &ISettings::innerGap, &ISettings::setInnerGap);
    registerGap(Key::OuterGap, &ISettings::outerGap, &ISettings::setOuterGap);
    registerGap(Key::OuterGapTop, &ISettings::outerGapTop, &ISettings::setOuterGapTop);
    registerGap(Key::OuterGapBottom, &ISettings::outerGapBottom, &ISettings::setOuterGapBottom);
    registerGap(Key::OuterGapLeft, &ISettings::outerGapLeft, &ISettings::setOuterGapLeft);
    registerGap(Key::OuterGapRight, &ISettings::outerGapRight, &ISettings::setOuterGapRight);
    m_getters[QString(Key::UsePerSideOuterGap)] = [this]() {
        return QVariant(m_settings->usePerSideOuterGap());
    };
    m_setters[QString(Key::UsePerSideOuterGap)] = [this](const QVariant& v) {
        m_settings->setUsePerSideOuterGap(v.toBool());
        return true;
    };
    m_schemas[QString(Key::UsePerSideOuterGap)] = QStringLiteral("bool");

    // Per-surface decoration tree (JSON blob round-trip via D-Bus), mirroring
    // the animation shaderProfileTree registration above. The out-of-process
    // settings app round-trips the tree here over D-Bus; the daemon consumes it
    // in-process (applyDecoration) to resolve each surface's decoration (the
    // user-applied shader-pack chain).
    m_getters[QString(PhosphorProtocol::Service::SettingProperty::DecorationProfileTree)] = [this]() {
        return m_settings->decorationProfileTreeJson();
    };
    m_setters[QString(PhosphorProtocol::Service::SettingProperty::DecorationProfileTree)] =
        [this](const QVariant& v) -> bool {
        QJsonDocument doc;
        if (!validProfileTreeBlob(v, &doc))
            return false;
        // Reuse the doc validProfileTreeBlob already parsed instead of
        // re-parsing the same UTF-8 through the JSON facade (mirrors the
        // ShaderProfileTree setter above).
        m_settings->setDecorationProfileTree(PhosphorSurfaceShaders::DecorationProfileTree::fromJson(doc.object()));
        return true;
    };
    m_schemas[QString(PhosphorProtocol::Service::SettingProperty::DecorationProfileTree)] = QStringLiteral("string");

    // Zone-overlay shader tree (JSON blob round-trip via D-Bus), the third
    // tree alongside the two above. The settings app writes assignments here;
    // the daemon consumes the tree in-process (OverlayService shader resolve).
    m_getters[QString(PhosphorProtocol::Service::SettingProperty::OverlayShaderTree)] = [this]() {
        return m_settings->overlayShaderTreeJson();
    };
    m_setters[QString(PhosphorProtocol::Service::SettingProperty::OverlayShaderTree)] =
        [this](const QVariant& v) -> bool {
        QJsonDocument doc;
        if (!validProfileTreeBlob(v, &doc))
            return false;
        m_settings->setOverlayShaderTree(OverlayShaderTree::fromJson(doc.object()));
        return true;
    };
    m_schemas[QString(PhosphorProtocol::Service::SettingProperty::OverlayShaderTree)] = QStringLiteral("string");
    REGISTER_STRINGLIST_SETTING("lockedScreens", lockedScreens, setLockedScreens)

    // Per-mode families, one TU each: settingsservice_registry_snapping.cpp,
    // settingsservice_registry_autotile.cpp and
    // settingsservice_registry_scrolling.cpp. Split out of this file when it
    // crossed the size ceiling; the maps and the keys are the same, and
    // intra-family order is preserved. See the boundary rule in each file's
    // banner for which keys live where. Each callee re-derives `concrete`
    // itself.
    initializeRegistrySnapping();
    initializeRegistryAutotile();
    initializeRegistryScrolling();

    // Global shortcuts (concrete Settings only)
    if (concrete) {
        REGISTER_CONCRETE_STRING("openEditorShortcut", openEditorShortcut, setOpenEditorShortcut)
        REGISTER_CONCRETE_STRING("openSettingsShortcut", openSettingsShortcut, setOpenSettingsShortcut)
        REGISTER_CONCRETE_STRING("previousLayoutShortcut", previousLayoutShortcut, setPreviousLayoutShortcut)
        REGISTER_CONCRETE_STRING("nextLayoutShortcut", nextLayoutShortcut, setNextLayoutShortcut)
        REGISTER_CONCRETE_STRING("quickLayout1Shortcut", quickLayout1Shortcut, setQuickLayout1Shortcut)
        REGISTER_CONCRETE_STRING("quickLayout2Shortcut", quickLayout2Shortcut, setQuickLayout2Shortcut)
        REGISTER_CONCRETE_STRING("quickLayout3Shortcut", quickLayout3Shortcut, setQuickLayout3Shortcut)
        REGISTER_CONCRETE_STRING("quickLayout4Shortcut", quickLayout4Shortcut, setQuickLayout4Shortcut)
        REGISTER_CONCRETE_STRING("quickLayout5Shortcut", quickLayout5Shortcut, setQuickLayout5Shortcut)
        REGISTER_CONCRETE_STRING("quickLayout6Shortcut", quickLayout6Shortcut, setQuickLayout6Shortcut)
        REGISTER_CONCRETE_STRING("quickLayout7Shortcut", quickLayout7Shortcut, setQuickLayout7Shortcut)
        REGISTER_CONCRETE_STRING("quickLayout8Shortcut", quickLayout8Shortcut, setQuickLayout8Shortcut)
        REGISTER_CONCRETE_STRING("quickLayout9Shortcut", quickLayout9Shortcut, setQuickLayout9Shortcut)
        REGISTER_CONCRETE_STRING("toggleCheatsheetShortcut", toggleCheatsheetShortcut, setToggleCheatsheetShortcut)

        // Navigation shortcuts
        REGISTER_CONCRETE_STRING("moveWindowLeftShortcut", moveWindowLeftShortcut, setMoveWindowLeftShortcut)
        REGISTER_CONCRETE_STRING("moveWindowRightShortcut", moveWindowRightShortcut, setMoveWindowRightShortcut)
        REGISTER_CONCRETE_STRING("moveWindowUpShortcut", moveWindowUpShortcut, setMoveWindowUpShortcut)
        REGISTER_CONCRETE_STRING("moveWindowDownShortcut", moveWindowDownShortcut, setMoveWindowDownShortcut)
        REGISTER_CONCRETE_STRING("focusZoneLeftShortcut", focusZoneLeftShortcut, setFocusZoneLeftShortcut)
        REGISTER_CONCRETE_STRING("focusZoneRightShortcut", focusZoneRightShortcut, setFocusZoneRightShortcut)
        REGISTER_CONCRETE_STRING("focusZoneUpShortcut", focusZoneUpShortcut, setFocusZoneUpShortcut)
        REGISTER_CONCRETE_STRING("focusZoneDownShortcut", focusZoneDownShortcut, setFocusZoneDownShortcut)
        REGISTER_CONCRETE_STRING("pushToEmptyZoneShortcut", pushToEmptyZoneShortcut, setPushToEmptyZoneShortcut)
        REGISTER_CONCRETE_STRING("restoreWindowSizeShortcut", restoreWindowSizeShortcut, setRestoreWindowSizeShortcut)
        REGISTER_CONCRETE_STRING("toggleWindowFloatShortcut", toggleWindowFloatShortcut, setToggleWindowFloatShortcut)
        REGISTER_CONCRETE_STRING("switchFocusFloatTilingShortcut", switchFocusFloatTilingShortcut,
                                 setSwitchFocusFloatTilingShortcut)

        // Swap window shortcuts
        REGISTER_CONCRETE_STRING("swapWindowLeftShortcut", swapWindowLeftShortcut, setSwapWindowLeftShortcut)
        REGISTER_CONCRETE_STRING("swapWindowRightShortcut", swapWindowRightShortcut, setSwapWindowRightShortcut)
        REGISTER_CONCRETE_STRING("swapWindowUpShortcut", swapWindowUpShortcut, setSwapWindowUpShortcut)
        REGISTER_CONCRETE_STRING("swapWindowDownShortcut", swapWindowDownShortcut, setSwapWindowDownShortcut)

        // Span window shortcuts
        REGISTER_CONCRETE_STRING("spanWindowLeftShortcut", spanWindowLeftShortcut, setSpanWindowLeftShortcut)
        REGISTER_CONCRETE_STRING("spanWindowRightShortcut", spanWindowRightShortcut, setSpanWindowRightShortcut)
        REGISTER_CONCRETE_STRING("spanWindowUpShortcut", spanWindowUpShortcut, setSpanWindowUpShortcut)
        REGISTER_CONCRETE_STRING("spanWindowDownShortcut", spanWindowDownShortcut, setSpanWindowDownShortcut)

        // Other action shortcuts
        REGISTER_CONCRETE_STRING("rotateWindowsClockwiseShortcut", rotateWindowsClockwiseShortcut,
                                 setRotateWindowsClockwiseShortcut)
        REGISTER_CONCRETE_STRING("rotateWindowsCounterclockwiseShortcut", rotateWindowsCounterclockwiseShortcut,
                                 setRotateWindowsCounterclockwiseShortcut)
        REGISTER_CONCRETE_STRING("cycleWindowForwardShortcut", cycleWindowForwardShortcut,
                                 setCycleWindowForwardShortcut)
        REGISTER_CONCRETE_STRING("cycleWindowBackwardShortcut", cycleWindowBackwardShortcut,
                                 setCycleWindowBackwardShortcut)
        REGISTER_CONCRETE_STRING("layoutPickerShortcut", layoutPickerShortcut, setLayoutPickerShortcut)
        REGISTER_CONCRETE_STRING("toggleLayoutLockShortcut", toggleLayoutLockShortcut, setToggleLayoutLockShortcut)

        // Virtual screen shortcuts
        REGISTER_CONCRETE_STRING("swapVirtualScreenLeftShortcut", swapVirtualScreenLeftShortcut,
                                 setSwapVirtualScreenLeftShortcut)
        REGISTER_CONCRETE_STRING("swapVirtualScreenRightShortcut", swapVirtualScreenRightShortcut,
                                 setSwapVirtualScreenRightShortcut)
        REGISTER_CONCRETE_STRING("swapVirtualScreenUpShortcut", swapVirtualScreenUpShortcut,
                                 setSwapVirtualScreenUpShortcut)
        REGISTER_CONCRETE_STRING("swapVirtualScreenDownShortcut", swapVirtualScreenDownShortcut,
                                 setSwapVirtualScreenDownShortcut)
        REGISTER_CONCRETE_STRING("rotateVirtualScreensClockwiseShortcut", rotateVirtualScreensClockwiseShortcut,
                                 setRotateVirtualScreensClockwiseShortcut)
        REGISTER_CONCRETE_STRING("rotateVirtualScreensCounterclockwiseShortcut",
                                 rotateVirtualScreensCounterclockwiseShortcut,
                                 setRotateVirtualScreensCounterclockwiseShortcut)

        // Dynamic-workspaces verb chords and the per-slot focus / move chords
        REGISTER_CONCRETE_STRING("workspaceFocusUpShortcut", workspaceFocusUpShortcut, setWorkspaceFocusUpShortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusDownShortcut", workspaceFocusDownShortcut,
                                 setWorkspaceFocusDownShortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveWindowUpShortcut", workspaceMoveWindowUpShortcut,
                                 setWorkspaceMoveWindowUpShortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveWindowDownShortcut", workspaceMoveWindowDownShortcut,
                                 setWorkspaceMoveWindowDownShortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveColumnUpShortcut", workspaceMoveColumnUpShortcut,
                                 setWorkspaceMoveColumnUpShortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveColumnDownShortcut", workspaceMoveColumnDownShortcut,
                                 setWorkspaceMoveColumnDownShortcut)
        REGISTER_CONCRETE_STRING("workspaceReorderUpShortcut", workspaceReorderUpShortcut,
                                 setWorkspaceReorderUpShortcut)
        REGISTER_CONCRETE_STRING("workspaceReorderDownShortcut", workspaceReorderDownShortcut,
                                 setWorkspaceReorderDownShortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveToMonitorLeftShortcut", workspaceMoveToMonitorLeftShortcut,
                                 setWorkspaceMoveToMonitorLeftShortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveToMonitorRightShortcut", workspaceMoveToMonitorRightShortcut,
                                 setWorkspaceMoveToMonitorRightShortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot1Shortcut", workspaceFocusSlot1Shortcut,
                                 setWorkspaceFocusSlot1Shortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot2Shortcut", workspaceFocusSlot2Shortcut,
                                 setWorkspaceFocusSlot2Shortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot3Shortcut", workspaceFocusSlot3Shortcut,
                                 setWorkspaceFocusSlot3Shortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot4Shortcut", workspaceFocusSlot4Shortcut,
                                 setWorkspaceFocusSlot4Shortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot5Shortcut", workspaceFocusSlot5Shortcut,
                                 setWorkspaceFocusSlot5Shortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot6Shortcut", workspaceFocusSlot6Shortcut,
                                 setWorkspaceFocusSlot6Shortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot7Shortcut", workspaceFocusSlot7Shortcut,
                                 setWorkspaceFocusSlot7Shortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot8Shortcut", workspaceFocusSlot8Shortcut,
                                 setWorkspaceFocusSlot8Shortcut)
        REGISTER_CONCRETE_STRING("workspaceFocusSlot9Shortcut", workspaceFocusSlot9Shortcut,
                                 setWorkspaceFocusSlot9Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot1Shortcut", workspaceMoveSlot1Shortcut,
                                 setWorkspaceMoveSlot1Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot2Shortcut", workspaceMoveSlot2Shortcut,
                                 setWorkspaceMoveSlot2Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot3Shortcut", workspaceMoveSlot3Shortcut,
                                 setWorkspaceMoveSlot3Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot4Shortcut", workspaceMoveSlot4Shortcut,
                                 setWorkspaceMoveSlot4Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot5Shortcut", workspaceMoveSlot5Shortcut,
                                 setWorkspaceMoveSlot5Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot6Shortcut", workspaceMoveSlot6Shortcut,
                                 setWorkspaceMoveSlot6Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot7Shortcut", workspaceMoveSlot7Shortcut,
                                 setWorkspaceMoveSlot7Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot8Shortcut", workspaceMoveSlot8Shortcut,
                                 setWorkspaceMoveSlot8Shortcut)
        REGISTER_CONCRETE_STRING("workspaceMoveSlot9Shortcut", workspaceMoveSlot9Shortcut,
                                 setWorkspaceMoveSlot9Shortcut)
    }

    // Touchpad gestures (Gestures group, mode-neutral across placement modes)
    REGISTER_BOOL_SETTING("gesturesEnabled", gesturesEnabled, setGesturesEnabled)
    REGISTER_BOOL_SETTING("gesturesNaturalScroll", gesturesNaturalScroll, setGesturesNaturalScroll)
    REGISTER_DOUBLE_SETTING("gesturesSwipeThreshold", gesturesSwipeThreshold, setGesturesSwipeThreshold)
    REGISTER_DOUBLE_SETTING("gesturesPinchThreshold", gesturesPinchThreshold, setGesturesPinchThreshold)
    REGISTER_DOUBLE_SETTING("gesturesAxisLockDeadzone", gesturesAxisLockDeadzone, setGesturesAxisLockDeadzone)
    REGISTER_DOUBLE_SETTING("gesturesPanSensitivity", gesturesPanSensitivity, setGesturesPanSensitivity)
    m_getters[QStringLiteral("gesturesBindings")] = [this]() {
        return QVariant(m_settings->gesturesBindings());
    };
    m_setters[QStringLiteral("gesturesBindings")] = [this](const QVariant& v) {
        if (v.typeId() != QMetaType::QVariantList) {
            return false;
        }
        const QVariantList raw = v.toList();
        if (raw.size() > ConfigDefaults::gesturesMaxBindings()) {
            return false;
        }
        const QVariantList canonical = canonicalGestureBindings(v).toList();
        if (canonical.size() != raw.size()) {
            return false;
        }
        m_settings->setGesturesBindings(canonical);
        return true;
    };
    m_schemas[QStringLiteral("gesturesBindings")] = QStringLiteral("maplist");

    // Layout editor settings (Editor.Snapping, Editor.Shortcuts,
    // Editor.FillOnDrop, Editor.Background). All 12 are on ISettings.
    const auto registerEditorBool = [this](const char* name, bool (ISettings::*getter)() const,
                                           void (ISettings::*setter)(bool)) {
        const QString key = QString::fromLatin1(name);
        m_getters[key] = [this, getter]() {
            return QVariant((m_settings->*getter)());
        };
        m_setters[key] = [this, getter, setter](const QVariant& v) {
            if (v.typeId() != QMetaType::Bool) {
                return false;
            }
            const bool before = (m_settings->*getter)();
            (m_settings->*setter)(v.toBool());
            if ((m_settings->*getter)() != before) {
                Q_EMIT m_settings->editorSettingsChanged();
            }
            return true;
        };
        m_schemas[key] = QStringLiteral("bool");
    };
    const auto registerEditorBoundedDouble = [this](const char* name, qreal (ISettings::*getter)() const,
                                                    void (ISettings::*setter)(qreal), double min, double max) {
        const QString key = QString::fromLatin1(name);
        m_getters[key] = [this, getter]() {
            return QVariant((m_settings->*getter)());
        };
        m_setters[key] = [this, getter, setter, min, max](const QVariant& v) {
            if (!isNumericVariantType(v.typeId())) {
                return false;
            }
            bool ok = false;
            const double val = v.toDouble(&ok);
            if (!ok || !std::isfinite(val) || val < min || val > max) {
                return false;
            }
            const qreal before = (m_settings->*getter)();
            (m_settings->*setter)(val);
            if (!qFuzzyCompare(1.0 + before, 1.0 + (m_settings->*getter)())) {
                Q_EMIT m_settings->editorSettingsChanged();
            }
            return true;
        };
        m_schemas[key] = QStringLiteral("double");
    };
    const auto registerEditorModifier = [this](const char* name, int (ISettings::*getter)() const,
                                               void (ISettings::*setter)(int)) {
        const QString key = QString::fromLatin1(name);
        m_getters[key] = [this, getter]() {
            return QVariant((m_settings->*getter)());
        };
        m_setters[key] = [this, getter, setter](const QVariant& v) {
            const std::optional<int> parsed = parseEditorModifierMask(v);
            if (!parsed) {
                return false;
            }
            const int before = (m_settings->*getter)();
            (m_settings->*setter)(*parsed);
            if ((m_settings->*getter)() != before) {
                Q_EMIT m_settings->editorSettingsChanged();
            }
            return true;
        };
        m_schemas[key] = QStringLiteral("int");
    };
    const auto registerEditorShortcut = [this](const char* name, QString (ISettings::*getter)() const,
                                               void (ISettings::*setter)(const QString&)) {
        const QString key = QString::fromLatin1(name);
        m_getters[key] = [this, getter]() {
            return QVariant((m_settings->*getter)());
        };
        m_setters[key] = [this, getter, setter](const QVariant& v) {
            if (v.typeId() != QMetaType::QString && v.typeId() != QMetaType::QByteArray) {
                return false;
            }
            const QString s = v.toString();
            if (!isValidEditorShortcut(s)) {
                return false;
            }
            const QString before = (m_settings->*getter)();
            (m_settings->*setter)(s);
            if ((m_settings->*getter)() != before) {
                Q_EMIT m_settings->editorSettingsChanged();
            }
            return true;
        };
        m_schemas[key] = QStringLiteral("string");
    };

    registerEditorBool("editorGridSnappingEnabled", &ISettings::editorGridSnappingEnabled,
                       &ISettings::setEditorGridSnappingEnabled);
    registerEditorBool("editorEdgeSnappingEnabled", &ISettings::editorEdgeSnappingEnabled,
                       &ISettings::setEditorEdgeSnappingEnabled);
    registerEditorBoundedDouble("editorSnapIntervalX", &ISettings::editorSnapIntervalX,
                                &ISettings::setEditorSnapIntervalX, ConfigDefaults::editorSnapIntervalMin(),
                                ConfigDefaults::editorSnapIntervalMax());
    registerEditorBoundedDouble("editorSnapIntervalY", &ISettings::editorSnapIntervalY,
                                &ISettings::setEditorSnapIntervalY, ConfigDefaults::editorSnapIntervalMin(),
                                ConfigDefaults::editorSnapIntervalMax());
    registerEditorModifier("editorSnapOverrideModifier", &ISettings::editorSnapOverrideModifier,
                           &ISettings::setEditorSnapOverrideModifier);
    registerEditorShortcut("editorDuplicateShortcut", &ISettings::editorDuplicateShortcut,
                           &ISettings::setEditorDuplicateShortcut);
    registerEditorShortcut("editorSplitHorizontalShortcut", &ISettings::editorSplitHorizontalShortcut,
                           &ISettings::setEditorSplitHorizontalShortcut);
    registerEditorShortcut("editorSplitVerticalShortcut", &ISettings::editorSplitVerticalShortcut,
                           &ISettings::setEditorSplitVerticalShortcut);
    registerEditorShortcut("editorFillShortcut", &ISettings::editorFillShortcut, &ISettings::setEditorFillShortcut);
    registerEditorBool("editorFillOnDropEnabled", &ISettings::fillOnDropEnabled, &ISettings::setFillOnDropEnabled);
    registerEditorModifier("editorFillOnDropModifier", &ISettings::fillOnDropModifier,
                           &ISettings::setFillOnDropModifier);
    registerEditorBoundedDouble("editorBackgroundOpacity", &ISettings::editorBackgroundOpacity,
                                &ISettings::setEditorBackgroundOpacity, ConfigDefaults::editorBackgroundOpacityMin(),
                                ConfigDefaults::editorBackgroundOpacityMax());

// Clean up macros (local scope)
#undef REGISTER_STRING_SETTING
#undef REGISTER_VALIDATED_STRING_SETTING
#undef REGISTER_BOOL_SETTING
#undef REGISTER_INT_SETTING
#undef REGISTER_DOUBLE_SETTING
#undef REGISTER_DOUBLE_SETTING_KEYED
#undef REGISTER_COLOR_SETTING
#undef REGISTER_STRINGLIST_SETTING
#undef REGISTER_CONCRETE_STRING
}

} // namespace PhosphorEngineRuntime
