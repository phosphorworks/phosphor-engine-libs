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
    // Every key that HostSettings declares (for example the GPU, or the
    // Focused animation mode) is a key of the same store, but
    // it has no Q_PROPERTY on Settings.
    // Settings::setHostValue announces a write of one with hostValueChanged
    // only, so without this connection an edit of one marks no page dirty.
    QObject::connect(&settings, QMetaMethod::fromSignal(&Settings::hostValueChanged), receiver, sink);
}

} // namespace PhosphorPlacementSettings
