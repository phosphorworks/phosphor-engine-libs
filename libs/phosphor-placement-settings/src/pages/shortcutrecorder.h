// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

#include "placementsettingsnamespace.h"

namespace PhosphorEngineRuntime {
class Settings;
}

namespace PhosphorPlacementSettings {

/// @p chord in Qt's canonical PortableText spelling (modifiers in Meta,
/// Ctrl, Alt, Shift order), the spelling the config stores and the daemon
/// registers. Empty for an empty or unparseable chord. Recorders write this,
/// and every chord compare goes through it.
QString canonicalChord(const QString& chord);

/// What a chord recorder (SettingsShortcutField of phosphor-control) needs: the canonical
/// spelling of a chord, the conflict check against the other global
/// shortcuts of the host, and the session-wide block of global shortcuts
/// while it records. It is the `shortcuts` part of each page that records a
/// chord. It reads the chords from Settings, pending edits included.
class ShortcutRecorder : public QObject
{
    Q_OBJECT

public:
    explicit ShortcutRecorder(const Settings& settings, QObject* parent = nullptr);

    /// @p chord in the canonical PortableText spelling. Empty for an empty or
    /// unparseable chord.
    Q_INVOKABLE QString canonical(const QString& chord) const;
    /// `{conflict: false}`, or `{conflict: true, owner, label}` when another
    /// global shortcut than @p selfKey already has @p chord.
    Q_INVOKABLE QVariantMap conflict(const QString& chord, const QString& selfKey) const;
    /// Whether this session can suspend the global shortcuts.
    Q_INVOKABLE bool canBlock() const;
    /// Takes (@p blocked true) or gives back (false) one hold of the block.
    /// Returns whether the call took effect.
    Q_INVOKABLE bool setBlocked(bool blocked);

private:
    const Settings& m_settings;
};

} // namespace PhosphorPlacementSettings
