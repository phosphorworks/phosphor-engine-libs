// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "settingsedits.h"

#include <QMetaProperty>

namespace PhosphorPlacementSettings {

void connectSettingsEdits(Settings& settings, QObject* receiver, const QMetaMethod& sink)
{
    const QMetaObject* mo = settings.metaObject();
    // Walk from 0 (not propertyOffset()) so that the Q_PROPERTYs of the
    // ISettings base are wired too. hasNotifySignal() leaves out the
    // properties with no NOTIFY.
    for (int i = 0; i < mo->propertyCount(); ++i) {
        const QMetaProperty prop = mo->property(i);
        if (prop.hasNotifySignal()) {
            QObject::connect(&settings, prop.notifySignal(), receiver, sink);
        }
    }
}

} // namespace PhosphorPlacementSettings
