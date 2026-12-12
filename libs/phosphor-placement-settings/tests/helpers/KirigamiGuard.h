// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QFileInfo>
#include <QQmlEngine>
#include <QStringList>
#include <QTest>

#include <algorithm>

/// Whether an import path of @p engine holds Kirigami, which the QML of the
/// pages imports.
inline bool hasKirigami(const QQmlEngine& engine)
{
    const QStringList paths = engine.importPathList();
    return std::any_of(paths.cbegin(), paths.cend(), [](const QString& path) {
        return QFileInfo::exists(path + QStringLiteral("/org/kde/kirigami/qmldir"));
    });
}

/// Skips the test function when @p engine has no Kirigami, and fails it on
/// CI, where Kirigami must be installed. A macro, because QSKIP and QFAIL
/// return from the test function.
#define REQUIRE_KIRIGAMI(engine)                                                                                       \
    do {                                                                                                               \
        if (!hasKirigami(engine)) {                                                                                    \
            if (qEnvironmentVariableIsSet("CI")) {                                                                     \
                QFAIL("Kirigami is not installed");                                                                    \
            }                                                                                                          \
            QSKIP("Kirigami is not installed");                                                                        \
        }                                                                                                              \
    } while (false)
