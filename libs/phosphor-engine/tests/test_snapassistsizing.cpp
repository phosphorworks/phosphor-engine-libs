// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/SnapAssistSizing.h>

#include <QtTest/QtTest>

#include <limits>

using namespace PhosphorEngine::SnapAssist;

class TestSnapAssistSizing : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void box_is_the_largest_picture_at_the_output_scale()
    {
        QCOMPARE(thumbnailBoxPx(1.0), 168);
        QCOMPARE(thumbnailBoxPx(1.25), 210);
        // A scale below 1 does not make the picture smaller.
        QCOMPARE(thumbnailBoxPx(0.5), 168);
    }

    void box_never_exceeds_what_the_runtime_accepts()
    {
        const int max = PhosphorProtocol::Service::SnapAssistThumbnailMaxDimension;
        QCOMPARE(thumbnailBoxPx(100.0), max);
        QCOMPARE(thumbnailBoxPx(std::numeric_limits<double>::infinity()), max);
    }
};

QTEST_GUILESS_MAIN(TestSnapAssistSizing)
#include "test_snapassistsizing.moc"
