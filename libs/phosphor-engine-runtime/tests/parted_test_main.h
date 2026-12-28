// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QByteArray>
#include <QGuiApplication>
#include <QMetaMethod>
#include <QMetaType>
#include <QObject>
#include <QStringList>
#include <QTest>

#include <cstdio>

/// Runs @p test as QTEST_MAIN does. With "--part K/N" as the first argument, it runs only part K of N: the test
/// functions K, K + N, K + 2N and so on, in the order of the class. Each function is in one of the N parts, so a new
/// function needs no entry in a list.
inline int runPartedTest(QObject& test, int argc, char** argv)
{
    QStringList arguments = QCoreApplication::arguments();
    if (argc < 2 || qstrcmp(argv[1], "--part") != 0) {
        return QTest::qExec(&test, arguments);
    }
    const QStringList part = arguments.value(2).split(QLatin1Char('/'));
    const int index = part.value(0).toInt();
    const int count = part.value(1).toInt();
    if (part.size() != 2 || index < 1 || index > count) {
        std::fputs("--part needs K/N, with K from 1 to N\n", stderr);
        return 1;
    }
    arguments.remove(1, 2);
    const QMetaObject* const type = test.metaObject();
    int position = 0;
    int taken = 0;
    for (int i = type->methodOffset(); i < type->methodCount(); ++i) {
        const QMetaMethod method = type->method(i);
        const QByteArray name = method.name();
        // The functions that Qt Test runs as tests.
        if (method.methodType() != QMetaMethod::Slot || method.access() != QMetaMethod::Private
            || method.parameterCount() != 0 || method.returnMetaType().id() != QMetaType::Void || name.endsWith("_data")
            || name == "initTestCase" || name == "cleanupTestCase" || name == "init" || name == "cleanup") {
            continue;
        }
        if (position++ % count == index - 1) {
            arguments.append(QString::fromLatin1(name));
            ++taken;
        }
    }
    if (taken == 0) {
        // Without a name, Qt Test runs all functions.
        std::fputs("--part: this part has no test function\n", stderr);
        return 1;
    }
    return QTest::qExec(&test, arguments);
}

#define PARTED_TEST_MAIN(TestClass)                                                                                    \
    int main(int argc, char** argv)                                                                                    \
    {                                                                                                                  \
        QGuiApplication app(argc, argv);                                                                               \
        app.setAttribute(Qt::AA_Use96Dpi, true);                                                                       \
        TestClass test;                                                                                                \
        QTEST_SET_MAIN_SOURCE_PATH                                                                                     \
        return runPartedTest(test, argc, argv);                                                                        \
    }
