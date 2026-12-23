// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QString>

namespace PhosphorEngineRuntime {

/// The name and the icon of an application, for a card that stands for one of
/// its windows.
struct AppEntry
{
    /// The name in the language of the user, or the short form of the id.
    QString name;
    /// An icon of the icon theme. Empty when `iconPath` has a value.
    QString iconName;
    /// The absolute path of an icon file, for an application that installs its
    /// icon outside a theme.
    QString iconPath;
};

/// The entry for @p appId from its desktop file. An application that has no
/// desktop file gets the short form of its id as its name, and an icon of that
/// name or the icon for a generic program.
AppEntry appEntryFor(const QString& appId);

} // namespace PhosphorEngineRuntime
