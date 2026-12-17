// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "pages/gesturebindingspart.h"

#include <PhosphorEngine/TouchpadGestures.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ISettings.h>

#include <algorithm>

namespace PhosphorPlacementSettings {

using namespace PhosphorEngine::TouchpadGestures;

GestureBindingsPart::GestureBindingsPart(ISettings& settings, QObject* parent)
    : QObject(parent)
    , m_settings(&settings)
{
    connect(m_settings, &ISettings::gesturesBindingsChanged, this, [this]() {
        ++m_revision;
        Q_EMIT bindingsChanged();
    });
}

bool GestureBindingsPart::hasKwinConflict() const
{
    if (!m_settings) {
        return false;
    }
    const QVector<GestureBinding> bindings = bindingsFromVariantList(m_settings->gesturesBindings());
    return hasAnyKwinGestureConflict(bindings);
}

QString GestureBindingsPart::actionFor(const QString& modeToken, const QString& typeToken, int fingers,
                                       const QString& directionToken) const
{
    if (!m_settings) {
        return QStringLiteral("none");
    }
    const auto mode = modeFromString(modeToken);
    const auto type = gestureTypeFromString(typeToken);
    const auto direction = directionFromString(directionToken);
    if (!mode || !type || !direction) {
        return QStringLiteral("none");
    }
    const QVector<GestureBinding> bindings = bindingsFromVariantList(m_settings->gesturesBindings());
    for (const GestureBinding& b : bindings) {
        if (b.mode == *mode && b.type == *type && b.fingers == fingers && b.direction == *direction) {
            return actionToString(b.action);
        }
    }
    if (*direction == GestureDirection::Any) {
        // Legacy directional tables may store four cardinal bindings. Treat a
        // uniform cardinal set as the effective "any" binding.
        GestureAction cardinalAction = GestureAction::None;
        int matched = 0;
        for (const GestureDirection dir :
             {GestureDirection::Left, GestureDirection::Right, GestureDirection::Up, GestureDirection::Down}) {
            for (const GestureBinding& b : bindings) {
                if (b.mode == *mode && b.type == *type && b.fingers == fingers && b.direction == dir) {
                    if (matched == 0) {
                        cardinalAction = b.action;
                    } else if (b.action != cardinalAction) {
                        return QStringLiteral("none");
                    }
                    ++matched;
                    break;
                }
            }
        }
        if (matched == 4) {
            return actionToString(cardinalAction);
        }
    }
    return QStringLiteral("none");
}

void GestureBindingsPart::setActionFor(const QString& modeToken, const QString& typeToken, int fingers,
                                       const QString& directionToken, const QString& actionToken)
{
    if (!m_settings) {
        return;
    }
    const auto mode = modeFromString(modeToken);
    const auto type = gestureTypeFromString(typeToken);
    const auto direction = directionFromString(directionToken);
    const auto action = actionFromString(actionToken);
    if (!mode || *mode == PlacementMode::None || !type || !direction || !action) {
        return;
    }
    if (fingers < 2 || fingers > 5 || !isDirectionValidForType(*type, *direction)) {
        return;
    }
    if (*action != GestureAction::None && !isActionValidForMode(*mode, *action)) {
        return;
    }
    if (actionFor(modeToken, typeToken, fingers, directionToken) == actionToString(*action)) {
        return;
    }

    QVector<GestureBinding> bindings = bindingsFromVariantList(m_settings->gesturesBindings());
    const auto matchesSlot = [&](const GestureBinding& b) {
        if (b.mode != *mode || b.type != *type || b.fingers != fingers) {
            return false;
        }
        if (*direction == GestureDirection::Any) {
            return b.direction == GestureDirection::Any || b.direction == GestureDirection::Left
                || b.direction == GestureDirection::Right || b.direction == GestureDirection::Up
                || b.direction == GestureDirection::Down;
        }
        return b.direction == *direction;
    };
    bindings.erase(std::remove_if(bindings.begin(), bindings.end(), matchesSlot), bindings.end());
    if (*action != GestureAction::None) {
        bindings.append(GestureBinding{*mode, *type, fingers, *direction, *action});
    }
    m_settings->setGesturesBindings(bindingsToVariantList(bindings));
}

void GestureBindingsPart::resetBindingsToDefaults()
{
    if (!m_settings) {
        return;
    }
    m_settings->setGesturesBindings(ConfigDefaults::gesturesBindings());
}

} // namespace PhosphorPlacementSettings
