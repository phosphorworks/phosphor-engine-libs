// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The values of the bridge, and IpcPlacementTransport with a host that has no engine.

#include <PhosphorPlacementIpc/BridgeSignals.h>
#include <PhosphorPlacementIpc/BridgeValues.h>
#include <PhosphorPlacementIpc/IpcPlacementTransport.h>
#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorIpc/IpcCallContext.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorProtocol/AutotileTypes.h>
#include <PhosphorProtocol/BridgeMarshalling.h>
#include <PhosphorProtocol/BridgeTypes.h>
#include <PhosphorProtocol/DragTypes.h>
#include <PhosphorProtocol/NavigationTypes.h>
#include <PhosphorProtocol/Registration.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypes.h>
#include <PhosphorProtocol/ZoneTypes.h>

#include <QCoreApplication>
#include <QDBusMetaType>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QSet>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>
#include <QUrl>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

using namespace PhosphorPlacementIpc;
using namespace PhosphorProtocol;
using PhosphorCompositor::TransportReply;
using PhosphorIpc::IpcRouter;
namespace Interface = PhosphorProtocol::Service::Interface;

namespace PlacementIpcTransportTest {

/// A host whose bridge.call() answers with its arguments.
class EchoBridge : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT
public:
    explicit EchoBridge(IpcRouter& router)
        : m_router(router)
    {
    }

    Q_INVOKABLE QJsonObject open(const QJsonObject& bridge)
    {
        opened.append(bridge);
        connection = connectionId();
        if (duringOpen) {
            duringOpen();
        }
        if (!refusal.isEmpty()) {
            sendErrorReply(refusal, QStringLiteral("no"), {{QStringLiteral("apiVersion"), 99}});
        }
        QJsonObject host{{QStringLiteral("apiVersion"), 12}};
        if (!descriptorSocket.isEmpty()) {
            host.insert(QStringLiteral("descriptorSocket"), descriptorSocket);
        }
        return host;
    }
    Q_INVOKABLE QJsonObject call(const QString& interface, const QString& method, const QJsonArray& args)
    {
        calls.append(interface + QLatin1Char('.') + method);
        if (duringCall) {
            duringCall();
        }
        if (method == QLatin1String("fail")) {
            sendErrorReply(
                QStringLiteral("NOT_SUPPORTED"), QStringLiteral("no such property"),
                {{QString(Error::EngineName), QStringLiteral("org.freedesktop.DBus.Error.UnknownProperty")}});
            return {};
        }
        const auto values = bridgeValuesFromJson(args);
        if (!values) {
            sendErrorReply(QStringLiteral("INVALID_ARG"), QStringLiteral("wrong"));
            return {};
        }
        received = *values;
        return {{QStringLiteral("values"), *bridgeValuesToJson(*values)}};
    }
    void sendSignal(QLatin1StringView interface, const QString& name, const QVariantList& args)
    {
        m_router.sendEvent(connection, QString(Target::Bridge), QString(Event::Signal),
                           {QJsonObject{{QStringLiteral("interface"), QString(interface)},
                                        {QStringLiteral("name"), name},
                                        {QStringLiteral("args"), *bridgeValuesToJson(args)}}});
    }

    QList<QJsonObject> opened;
    QStringList calls;
    QVariantList received;
    QString refusal;
    QString descriptorSocket;
    std::function<void()> duringOpen;
    std::function<void()> duringCall;
    quint64 connection = 0;

private:
    IpcRouter& m_router;
};

class Receiver : public QObject
{
    Q_OBJECT
public:
    QStringList log;
    QList<TileRequestList> tiles;
    std::function<void()> onFocus;

public Q_SLOTS:
    void ready()
    {
        log.append(QStringLiteral("ready"));
    }
    void focus(const QString& window)
    {
        log.append(QStringLiteral("focus ") + window);
        if (onFocus) {
            onFocus();
        }
    }
    int focusWithoutArgument()
    {
        log.append(QStringLiteral("focus"));
        return 1;
    }
    void number(int)
    {
    }
    void tile(const PhosphorProtocol::TileRequestList& requests)
    {
        tiles.append(requests);
    }
    void geometry(const QString& window, int x, int y, int width, int height, const QString& zone,
                  const QString& screen, bool sizeOnly, int purpose)
    {
        log.append(QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9")
                       .arg(window)
                       .arg(x)
                       .arg(y)
                       .arg(width)
                       .arg(height)
                       .arg(zone, screen)
                       .arg(sizeOnly)
                       .arg(purpose));
    }
};

const QString kText = QStringLiteral("a \"text\" \u00e4\u4e2d");

template<typename T>
QVariant value(T entry)
{
    return QVariant::fromValue(entry);
}

EmptyZoneEntry emptyZone()
{
    return {.zoneId = QStringLiteral("a"),
            .x = -1,
            .y = 2,
            .width = 3,
            .height = 4,
            .borderWidth = 5,
            .borderRadius = 6,
            .useCustomColors = true,
            .highlightColor = QStringLiteral("b"),
            .inactiveColor = QStringLiteral("c"),
            .borderColor = QStringLiteral("d"),
            .activeOpacity = 0.125,
            .inactiveOpacity = 0.1};
}

/// Each struct of registerWireTypes(). No field has its default value, and no two
/// numbers or texts of one struct are equal.
QVariantList structs()
{
    const QString a = QStringLiteral("a");
    const QString b = QStringLiteral("b");
    const QString c = QStringLiteral("c");
    const QString d = QStringLiteral("d");
    const QString e = QStringLiteral("e");
    const QString f = QStringLiteral("f");
    const QString g = QStringLiteral("g");
    OutputSettleRow row;
    row.windowId = a;
    row.outputUuid = b;
    row.screenId = c;
    row.sourceScreenId = d;
    row.sourceConnected = false;
    int number = 10;
    for (int* const field :
         {&row.x, &row.y, &row.width, &row.height, &row.baseX, &row.baseY, &row.baseWidth, &row.baseHeight,
          &row.moveResizeCount, &row.maximizeMode, &row.quickTileMode, &row.s0MoveResizeCount, &row.s0MaximizeMode,
          &row.s0QuickTileMode, &row.s0X, &row.s0Y, &row.s0Width, &row.s0Height}) {
        *field = ++number;
    }
    row.fullscreen = true;
    row.kwinOnly = false;
    row.placeableNow = false;
    row.hasS0 = true;
    row.s0Uuid = e;
    row.s0ScreenId = f;
    row.s0Fullscreen = true;
    return {
        value(WindowGeometryEntry{a, 1, 2, 3, 4, b}),
        value(TileRequestEntry{.windowId = a,
                               .x = 1,
                               .y = 2,
                               .width = 3,
                               .height = 4,
                               .zoneId = b,
                               .screenId = c,
                               .monocle = true,
                               .floating = true,
                               .windowedFullscreen = true,
                               .maximizedToEdges = true,
                               .stacking = d,
                               .scrollEdge = e,
                               .viewDelta = 5,
                               .visualX = 6,
                               .visualY = 7,
                               .hasVisualPos = true,
                               .tabFrom = f,
                               .viewImmediate = true}),
        value(SnapAllResultEntry{a, b, c, 1, 2, 3, 4}),
        value(SnapConfirmationEntry{a, b, c, true}),
        value(WindowOpenedEntry{.windowId = a, .screenId = b, .minWidth = 1, .minHeight = 2}),
        value(WindowStateEntry{a, b, c, true, d, {e, f}, true}),
        value(UnfloatRestoreResult{true, {a, b}, c, 1, 2, 3, 4}),
        value(row),
        value(OutputSettleVerdict{a, OutputSettleVerdict::Reassert, b}),
        value(ZoneGeometryRect{1, 2, 3, 4}),
        value(emptyZone()),
        value(SnapAssistCandidate{a, b, c, d}),
        value(NamedZoneGeometry{a, 1, 2, 3, 4}),
        value(AlgorithmInfoEntry{a, b, c, true, true, true, true, 0.25, 7, true, d, true, true, true}),
        value(BridgeRegistrationResult{a, b, c}),
        value(MoveTargetResult{true, a, b, 1, 2, 3, 4, c, d}),
        value(FocusTargetResult{true, a, b, c, d, e}),
        value(CycleTargetResult{true, a, b, c, d}),
        value(SwapTargetResult{true, a, b, 1, 2, 3, 4, c, d, 5, 6, 7, 8, e, f, g, kText, QStringLiteral("h")}),
        value(RestoreTargetResult{true, true, 1, 2, 3, 4}),
        value(PreTileGeometryEntry{a, 1, 2, 3, 4, b, c}),
        value(DragPolicy{true, true, true, true, true, a, DragBypassReason::ContextDisabled}),
        value(DragOutcome{DragOutcome::RestoreSize, a, b, -1, 2, 4, 5, c, true, true, {emptyZone(), {}}}),
    };
}

template<typename T>
QVariant listWith(const QVariant& value)
{
    return QVariant::fromValue(QList<T>{value.value<T>(), T{}});
}

/// Each list of registerWireTypes(), with the struct and one that has its defaults.
QVariantList lists()
{
    const QVariantList all = structs();
    const auto listOf = [&all]<typename T>(std::type_identity<T>) {
        const auto found = std::find_if(all.cbegin(), all.cend(), [](const QVariant& entry) {
            return entry.metaType() == QMetaType::fromType<T>();
        });
        return listWith<T>(*found);
    };
    return {listOf(std::type_identity<WindowGeometryEntry>{}), listOf(std::type_identity<TileRequestEntry>{}),
            listOf(std::type_identity<SnapAllResultEntry>{}),  listOf(std::type_identity<SnapConfirmationEntry>{}),
            listOf(std::type_identity<WindowOpenedEntry>{}),   listOf(std::type_identity<WindowStateEntry>{}),
            listOf(std::type_identity<OutputSettleRow>{}),     listOf(std::type_identity<OutputSettleVerdict>{}),
            listOf(std::type_identity<ZoneGeometryRect>{}),    listOf(std::type_identity<EmptyZoneEntry>{}),
            listOf(std::type_identity<SnapAssistCandidate>{}), listOf(std::type_identity<NamedZoneGeometry>{}),
            listOf(std::type_identity<AlgorithmInfoEntry>{}),  listOf(std::type_identity<PreTileGeometryEntry>{})};
}

QVariantList simpleValues()
{
    return {QVariant(), true, false, 0, std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), kText,
            QString(), 1.0, 0.1, -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
            std::numeric_limits<uint>::max(), std::numeric_limits<qlonglong>::min(),
            // The modifier of a buffer. A double would round it.
            std::numeric_limits<qulonglong>::max() - 1, QByteArray("\0\xff\n", 3), QByteArray(),
            QStringList{QStringLiteral("a"), QString()}, QStringList(), QRect(-5, 6, 70, 80),
            QVariantList{1, 1.5, QVariantMap{{QStringLiteral("t"), QStringLiteral("rect")}}},
            QVariantMap{{QStringLiteral("a"), 2.0},
                        {QStringLiteral("v"), QVariantList{QStringLiteral("b"), 3u}},
                        {kText, QVariantMap()}}};
}

QByteArray toText(const QVariant& value)
{
    const std::optional<QJsonValue> json = bridgeValueToJson(value);
    return json ? QJsonDocument(QJsonArray{*json}).toJson(QJsonDocument::Compact) : QByteArray();
}

QJsonValue parsed(const char* text)
{
    return QJsonDocument::fromJson(QByteArray("[") + text + "]").array().at(0);
}

} // namespace PlacementIpcTransportTest

using namespace PlacementIpcTransportTest;

class TestPlacementIpcTransport : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        registerWireTypes();
    }

    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        startHost();
        m_transport = std::make_unique<IpcPlacementTransport>(socket());
        m_receiver = std::make_unique<Receiver>();
    }
    void cleanup()
    {
        m_transport.reset();
        m_receiver.reset();
        m_router.reset();
        m_bridge.reset();
        m_dir.reset();
    }

    void simpleValue()
    {
        for (const QVariant& before : simpleValues()) {
            const QByteArray text = toText(before);
            QVERIFY2(!text.isEmpty(), before.typeName());
            const std::optional<QVariant> after = bridgeValueFromJson(QJsonDocument::fromJson(text).array().at(0));
            QVERIFY2(after, text.constData());
            QCOMPARE(after->metaType(), before.metaType());
            QCOMPARE(*after, before);
        }
        const std::optional<QVariant> number =
            bridgeValueFromJson(*bridgeValueToJson(std::numeric_limits<double>::quiet_NaN()));
        QVERIFY(number && std::isnan(number->toDouble()));
        QCOMPARE(toText(QVariant::fromValue(QDBusVariant(QRect(1, 2, 3, 4)))), toText(QRect(1, 2, 3, 4)));
        QCOMPARE(bridgeValueFromJson(*bridgeValueToJson(QVariant::fromValue(1.5F)))->metaType(),
                 QMetaType::fromType<double>());
        // As the documentation tells it to another client.
        QCOMPARE(toText(QStringList{QStringLiteral("a")}), QByteArray(R"([{"t":"strings","v":["a"]}])"));
        QCOMPARE(toText(QVariant::fromValue(WindowGeometryEntry{QStringLiteral("a"), 3, 0, 0, 0, QString()})),
                 QByteArray(R"([{"t":"WindowGeometryEntry","v":{"windowId":"a","x":3}}])"));
    }

    void valueThatTheBridgeDoesNotCarry()
    {
        QVERIFY(!bridgeValueToJson(QVariant::fromValue(QUrl(QStringLiteral("file:///a")))));
        QCOMPARE(bridgeValuesToJson({1, QVariantList{QUrl()}}).error(), 1);
        QVERIFY(!bridgeValueToJson(QVariantMap{{QStringLiteral("a"), QUrl()}}));
        for (const char* const text : {"1.5",
                                       "3000000000",
                                       "[1]",
                                       "{}",
                                       R"({"t":"other","v":1})",
                                       R"({"t":"rect"})",
                                       R"({"t":"rect","v":[1,2,3]})",
                                       R"({"t":"rect","v":[1,2,3,"4"]})",
                                       R"({"t":"uint","v":-1})",
                                       R"({"t":"uint","v":4294967296})",
                                       R"({"t":"uint64","v":"-1"})",
                                       R"({"t":"uint64","v":1})",
                                       R"({"t":"int64","v":"9223372036854775808"})",
                                       R"({"t":"double","v":"1"})",
                                       R"({"t":"bytes","v":"*"})",
                                       R"({"t":"bytes","v":1})",
                                       R"({"t":"strings","v":["a",1]})",
                                       R"({"t":"strings","v":"a"})",
                                       R"({"t":"list","v":{}})",
                                       R"({"t":"list","v":[1.5]})",
                                       R"({"t":"map","v":[]})",
                                       R"({"t":"map","v":{"a":1.5}})",
                                       R"({"t":"ZoneGeometryRect","v":[]})",
                                       R"({"t":"ZoneGeometryRect","v":{"x":"1"}})",
                                       R"({"t":"ZoneGeometryList","v":{}})",
                                       R"({"t":"ZoneGeometryList","v":[{},1]})",
                                       R"({"t":"fd","v":{"token":"a","index":0}})"}) {
            QVERIFY2(!bridgeValueFromJson(parsed(text)), text);
        }
        QCOMPARE(bridgeValuesFromJson({1, 2, 1.5}).error(), 2);
        // A newer program has more fields.
        const auto rect = bridgeValueFromJson(parsed(R"({"t":"ZoneGeometryRect","v":{"x":1,"more":{}}})"));
        QCOMPARE(rect->value<ZoneGeometryRect>().x, 1);
    }

    void descriptorValue()
    {
        const BridgeDescriptor before{.token = QStringLiteral("a"), .index = 1};
        const std::optional<BridgeDescriptor> after = BridgeDescriptor::fromJson(before.toJson());
        QVERIFY(after);
        QCOMPARE(after->token, before.token);
        QCOMPARE(after->index, 1);
        for (const char* const text :
             {"1", "{}", R"({"t":"fd"})", R"({"t":"fd","v":{"index":0}})", R"({"t":"fd","v":{"token":"a"}})",
              R"({"t":"fd","v":{"token":"a","index":-1}})", R"({"t":"rect","v":{"token":"a","index":0}})"}) {
            QVERIFY2(!BridgeDescriptor::fromJson(parsed(text)), text);
        }
    }

    /// The JSON of a struct has each member that it has on D-Bus, and each one has a
    /// value of its own. So a new member, or a wrong one in the table, fails here.
    void structHasAllItsMembers()
    {
        for (const QVariant& before : structs()) {
            const QJsonObject members = bridgeValueToJson(before)->toObject().value(QLatin1StringView("v")).toObject();
            QByteArray signature = QDBusMetaType::typeToSignature(before.metaType());
            QVERIFY(signature.startsWith('(') && signature.endsWith(')'));
            signature = signature.sliced(1, signature.size() - 2);
            // A list of texts or structs is one member.
            signature.replace("as", "a");
            if (const qsizetype list = signature.indexOf("a("); list >= 0) {
                signature = signature.first(list + 1) + signature.sliced(signature.indexOf(')', list) + 1);
            }
            QVERIFY2(members.size() == signature.size(), before.typeName());
            QSet<QString> different;
            for (const QJsonValue& member : members) {
                if (!member.isBool()) {
                    different.insert(QString::fromUtf8(QJsonDocument(QJsonArray{member}).toJson()));
                }
            }
            QVERIFY2(different.size() == signature.size() - signature.count('b'), before.typeName());
        }
    }

    /// Each type goes to a host and comes back.
    void eachWireType()
    {
        QVariantList all = simpleValues() + structs() + lists();
        QCOMPARE(structs().size() + lists().size(), 37);
        connectToHost();
        const TransportReply reply = ask(QString(Interface::Tiling), QStringLiteral("echo"), all);
        QVERIFY2(reply.ok, qPrintable(reply.errorMessage));
        QCOMPARE(m_bridge->received.size(), all.size());
        QCOMPARE(reply.values.size(), all.size());
        for (qsizetype i = 0; i < all.size(); ++i) {
            QCOMPARE(m_bridge->received.at(i).metaType(), all.at(i).metaType());
            QCOMPARE(reply.values.at(i).metaType(), all.at(i).metaType());
            QCOMPARE(toText(m_bridge->received.at(i)), toText(all.at(i)));
            QCOMPARE(toText(reply.values.at(i)), toText(all.at(i)));
        }
        QCOMPARE(reply.values.at(simpleValues().size() + 22).value<DragOutcome>().emptyZones.at(0).activeOpacity,
                 0.125);
    }

    void registration()
    {
        connectToHost();
        const TransportReply reply = registerBridge();
        QVERIFY(reply.ok);
        const auto result = reply.argAt<BridgeRegistrationResult>(0);
        QCOMPARE(result.validationError(), QString());
        QCOMPARE(result.apiVersion, QStringLiteral("12"));
        QCOMPARE(result.bridgeName, QStringLiteral("kwin"));
        QVERIFY(result.sessionId != QLatin1String("REJECTED"));
        QCOMPARE(m_bridge->opened,
                 QList<QJsonObject>({{{QStringLiteral("name"), QStringLiteral("kwin")},
                                      {QStringLiteral("apiVersion"), Service::ApiVersion},
                                      {QStringLiteral("capabilities"), QJsonArray{QStringLiteral("borderless")}}}}));
        QCOMPARE(m_bridge->calls, QStringList());

        for (const char* const code : {"VERSION", "NOT_COMPOSITOR", "ACCESS_DENIED"}) {
            m_bridge->refusal = QString::fromLatin1(code);
            const TransportReply refused = registerBridge();
            QVERIFY(refused.ok);
            QCOMPARE(refused.argAt<BridgeRegistrationResult>(0).sessionId, QStringLiteral("REJECTED"));
            QCOMPARE(refused.argAt<BridgeRegistrationResult>(0).apiVersion, QStringLiteral("99"));
        }
        m_bridge->refusal = QStringLiteral("CALL_FAILED");
        QVERIFY(!registerBridge().ok);
        const TransportReply wrong =
            ask(QString(Interface::CompositorBridge), QStringLiteral("registerBridge"), {QStringLiteral("kwin")});
        QCOMPARE(wrong.errorName, QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));
    }

    void errors()
    {
        const QString unknown = QStringLiteral("org.freedesktop.DBus.Error.ServiceUnknown");
        const auto introspect = [this] {
            return ask(QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"), {});
        };
        // Without a host.
        QCOMPARE(introspect().errorName, unknown);
        QCOMPARE(ask(QString(Interface::Tiling), QStringLiteral("echo"), {}).errorName, unknown);
        connectToHost();
        QVERIFY(introspect().ok);
        QCOMPARE(m_bridge->calls, QStringList());

        // The name of the engine, and not the one of the code.
        const TransportReply reply = ask(QString(Interface::Tiling), QStringLiteral("fail"), {});
        QCOMPARE(reply.errorName, QStringLiteral("org.freedesktop.DBus.Error.UnknownProperty"));
        QCOMPARE(reply.errorMessage, QStringLiteral("no such property"));
        QVERIFY(!reply.isUnknownMethod());
        const TransportReply unsent = ask(QString(Interface::Tiling), QStringLiteral("echo"), {1, QUrl()});
        QCOMPARE(unsent.errorName, QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));
        QVERIFY2(unsent.errorMessage.contains(QLatin1String("argument 1")), qPrintable(unsent.errorMessage));

        // The host goes while a call waits.
        std::optional<TransportReply> last;
        m_transport->callAsync(nullptr, QString(Interface::Tiling), QStringLiteral("echo"), {},
                               [&last](const TransportReply& reply) {
                                   last = reply;
                               });
        m_router->stop();
        QTRY_VERIFY(last);
        QCOMPARE(last->errorName, unknown);
    }

    void timeLimit()
    {
        connectToHost();
        // The router does not run before the limit ends.
        std::optional<TransportReply> answer;
        m_bridge->duringCall = [] {
            QTest::qSleep(30);
        };
        m_transport->callAsync(
            nullptr, QString(Interface::Tiling), QStringLiteral("echo"), {},
            [&answer](const TransportReply& reply) {
                answer = reply;
            },
            1);
        QTRY_VERIFY(answer);
        QCOMPARE(answer->errorName, QStringLiteral("org.freedesktop.DBus.Error.NoReply"));
    }

    /// No callback runs inside callAsync(), and none after its context is gone.
    void callback()
    {
        int count = 0;
        const auto counts = [&count](const TransportReply&) {
            ++count;
        };
        const auto callAll = [this, &counts](QObject* context) {
            const QString tiling(Interface::Tiling);
            m_transport->callAsync(context, tiling, QStringLiteral("echo"), {}, counts);
            m_transport->callAsync(context, tiling, QStringLiteral("echo"), {QUrl()}, counts);
            m_transport->callAsync(context, tiling, QStringLiteral("echo"), {}, {});
            m_transport->callAsync(context, QStringLiteral("org.freedesktop.DBus.Introspectable"),
                                   QStringLiteral("Introspect"), {}, counts);
            m_transport->callAsync(context, QString(Interface::CompositorBridge), QStringLiteral("registerBridge"),
                                   {QStringLiteral("a"), QStringLiteral("1"), QStringList()}, counts);
            m_transport->callAsync(context, QString(Interface::CompositorBridge), QStringLiteral("registerBridge"), {},
                                   counts);
        };
        for (const bool isConnected : {false, true}) {
            if (isConnected) {
                connectToHost();
            }
            count = 0;
            callAll(this);
            QCOMPARE(count, 0);
            QTRY_COMPARE(count, 5);
            auto context = std::make_unique<QObject>();
            callAll(context.get());
            context.reset();
            // This one comes after them.
            ask(QString(Interface::Tiling), QStringLiteral("echo"), {});
            QCOMPARE(count, 5);
        }
    }

    void callWithoutAnAnswer()
    {
        const QString drag(Interface::WindowDrag);
        m_transport->sendOneWay(drag, QStringLiteral("lost"));
        connectToHost();
        m_transport->sendOneWay(drag, QStringLiteral("first"), {1});
        m_transport->callFireAndForget(this, drag, QStringLiteral("second"), {2});
        m_transport->sendOneWay(drag, QStringLiteral("third"), {QUrl()});
        QTRY_COMPARE(m_bridge->calls, QStringList({drag + QStringLiteral(".first"), drag + QStringLiteral(".second")}));
        QCOMPARE(m_bridge->received, QVariantList{2});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("failed: \"no such property\"")));
        m_transport->callFireAndForget(this, drag, QStringLiteral("fail"), {}, QStringLiteral("window"));
        QTRY_COMPARE(m_bridge->calls.size(), 3);
        ask(drag, QStringLiteral("echo"), {});
    }

    void setting()
    {
        connectToHost();
        std::optional<QVariant> value;
        m_transport->loadSettingAsync(this, QStringLiteral("innerGap"), [&value](const QVariant& loaded) {
            value = loaded;
        });
        QTRY_VERIFY(value);
        QCOMPARE(*value, QVariant(QStringLiteral("innerGap")));
        QCOMPARE(m_bridge->calls, QStringList{QString(Interface::Settings) + QStringLiteral(".getSetting")});
        std::optional<TransportReply> property;
        m_transport->getPropertyAsync(this, QString(Interface::Tiling), QStringLiteral("enabled"),
                                      [&property](const TransportReply& reply) {
                                          property = reply;
                                      });
        QTRY_VERIFY(property);
        QCOMPARE(property->values, (QVariantList{QString(Interface::Tiling), QStringLiteral("enabled")}));
    }

    void signalsOfTheHost()
    {
        const QString tiling(Interface::Tiling);
        const QString focus = QStringLiteral("focusWindowRequested");
        Receiver* const receiver = m_receiver.get();
        QVERIFY(m_transport->connectSignal(tiling, focus, receiver, SLOT(focus(QString))));
        QVERIFY(m_transport->connectSignal(tiling, focus, receiver, SLOT(focus(QString))));
        QVERIFY(m_transport->connectSignal(tiling, focus, receiver, SLOT(focusWithoutArgument())));
        QVERIFY(m_transport->connectSignal(tiling, QStringLiteral("windowsTileRequested"), receiver,
                                           SLOT(tile(PhosphorProtocol::TileRequestList))));
        QVERIFY(m_transport->connectSignal(QString(Interface::WindowTracking), QStringLiteral("applyGeometryRequested"),
                                           receiver,
                                           SLOT(geometry(QString, int, int, int, int, QString, QString, bool, int))));
        for (const auto& [name, slot] : {std::pair(focus, SLOT(number(int))), std::pair(focus, SLOT(other())),
                                         std::pair(QStringLiteral("stripChanged"), SLOT(ready()))}) {
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(".")));
            QVERIFY(!m_transport->connectSignal(tiling, name, receiver, slot));
        }
        QVERIFY(!m_transport->connectSignal(tiling, focus, nullptr, SLOT(ready())));
        QVERIFY(!m_transport->connectSignal(tiling, focus, receiver, nullptr));

        connectToHost();
        registerBridge();
        m_bridge->sendSignal(Interface::Tiling, focus, {QStringLiteral("a")});
        m_bridge->sendSignal(Interface::Tiling, QStringLiteral("other"), {});
        // The transport sends this one itself.
        m_bridge->sendSignal(Interface::LayoutRegistry, QStringLiteral("daemonReady"), {});
        TileRequestEntry request;
        request.windowId = QStringLiteral("b");
        request.x = 9;
        m_bridge->sendSignal(Interface::Tiling, QStringLiteral("windowsTileRequested"),
                             {QVariant::fromValue(TileRequestList{request})});
        m_bridge->sendSignal(Interface::WindowTracking, QStringLiteral("applyGeometryRequested"),
                             {QStringLiteral("w"), 1, 2, 3, 4, QStringLiteral("z"), QStringLiteral("s"), true, 5});
        QTRY_COMPARE(
            receiver->log,
            QStringList({QStringLiteral("focus a"), QStringLiteral("focus"), QStringLiteral("w 1 2 3 4 z s 1 5")}));
        QCOMPARE(receiver->tiles.size(), 1);
        QCOMPARE(receiver->tiles.at(0).at(0).x, 9);

        // A host with another opinion of the arguments.
        receiver->log.clear();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("other arguments")));
        m_bridge->sendSignal(Interface::Tiling, focus, {7});
        m_transport->disconnectSignal(tiling, focus, receiver, SLOT(focusWithoutArgument()));
        m_bridge->sendSignal(Interface::Tiling, focus, {QStringLiteral("c")});
        QTRY_COMPARE(receiver->log, QStringList{QStringLiteral("focus c")});

        // A slot takes the next receiver away.
        Receiver second;
        auto third = std::make_unique<Receiver>();
        for (Receiver* const one : {&second, third.get()}) {
            QVERIFY(m_transport->connectSignal(tiling, focus, one, SLOT(focus(QString))));
        }
        receiver->onFocus = [&] {
            m_transport->disconnectSignal(tiling, focus, &second, SLOT(focus(QString)));
            third.reset();
        };
        m_bridge->sendSignal(Interface::Tiling, focus, {QStringLiteral("d")});
        QTRY_COMPARE(receiver->log.size(), 2);
        ask(tiling, QStringLiteral("echo"), {});
        QCOMPARE(second.log, QStringList());
    }

    void signalsOfACallComeBeforeItsAnswer()
    {
        QVERIFY(m_transport->connectSignal(QString(Interface::Tiling), QStringLiteral("focusWindowRequested"),
                                           m_receiver.get(), SLOT(focus(QString))));
        connectToHost();
        registerBridge();
        m_bridge->duringCall = [this] {
            m_bridge->sendSignal(Interface::Tiling, QStringLiteral("focusWindowRequested"), {QStringLiteral("a")});
        };
        m_transport->callAsync(this, QString(Interface::Tiling), QStringLiteral("echo"), {},
                               [this](const TransportReply&) {
                                   m_receiver->log.append(QStringLiteral("answer"));
                               });
        QTRY_COMPARE(m_receiver->log, QStringList({QStringLiteral("focus a"), QStringLiteral("answer")}));
    }

    /// The host starts, goes and starts again.
    void hostThatRestarts()
    {
        QVERIFY(m_transport->connectSignal(QString(Interface::LayoutRegistry), QStringLiteral("daemonReady"),
                                           m_receiver.get(), SLOT(ready())));
        connect(m_transport.get(), &IpcPlacementTransport::connected, m_receiver.get(), [this] {
            m_receiver->log.append(QStringLiteral("connected"));
        });
        connect(m_transport.get(), &IpcPlacementTransport::disconnected, m_receiver.get(), [this] {
            m_receiver->log.append(QStringLiteral("disconnected"));
        });
        m_router.reset();
        m_transport->start();
        QTest::qWait(50);
        QCOMPARE(m_receiver->log, QStringList());
        QVERIFY(!m_transport->isConnected());
        QStringList expected;
        for (int i = 0; i < 2; ++i) {
            startHost();
            expected += {QStringLiteral("connected"), QStringLiteral("ready")};
            QTRY_COMPARE_WITH_TIMEOUT(m_receiver->log, expected, 10000);
            QVERIFY(m_transport->isConnected());
            QVERIFY(registerBridge().ok);
            m_router.reset();
            expected += QStringLiteral("disconnected");
            QTRY_COMPARE(m_receiver->log, expected);
            QVERIFY(!m_transport->isConnected());
        }
        startHost();
        QTRY_VERIFY_WITH_TIMEOUT(m_transport->isConnected(), 10000);
        m_transport->stop();
        QVERIFY(!m_transport->isConnected());
        QTRY_COMPARE(m_router->connectionCount(), 0);
        QCOMPARE(m_receiver->log.count(QStringLiteral("disconnected")), 2);
    }

    /// A slot of a signal inside the registration stops the transport.
    void stopBeforeTheAnswer()
    {
        const QString tiling(Interface::Tiling);
        const QString focus = QStringLiteral("focusWindowRequested");
        QVERIFY(m_transport->connectSignal(tiling, focus, m_receiver.get(), SLOT(focus(QString))));
        m_receiver->onFocus = [this] {
            m_transport->stop();
        };
        connectToHost();
        const auto sendFocus = [this, focus] {
            m_bridge->sendSignal(Interface::Tiling, focus, {QStringLiteral("a")});
        };
        m_bridge->duringOpen = sendFocus;
        QCOMPARE(registerBridge().errorName, QStringLiteral("org.freedesktop.DBus.Error.ServiceUnknown"));
        QVERIFY(!m_transport->isConnected());
        m_bridge->duringOpen = {};

        connectToHost();
        m_bridge->duringCall = sendFocus;
        QVERIFY(registerBridge().ok);
        m_transport->callAsync(nullptr, tiling, QStringLiteral("echo"), {}, {});
        QTRY_VERIFY(!m_transport->isConnected());
        m_bridge->duringCall = {};

        // A callback stops it too, and the other callbacks still come.
        connectToHost();
        QStringList answers;
        for (int i = 0; i < 2; ++i) {
            m_transport->callAsync(nullptr, tiling, QStringLiteral("echo"), {},
                                   [this, &answers](const TransportReply&) {
                                       answers.append(QStringLiteral("answer"));
                                       m_transport->stop();
                                   });
        }
        QTRY_COMPARE(answers.size(), 2);
    }

    /// What a waiting callback holds can use the transport when it goes.
    void endWithACallbackThatWaits_data()
    {
        QTest::addColumn<bool>("isConnected");
        QTest::newRow("in the client") << true;
        QTest::newRow("without a connection") << false;
    }
    void endWithACallbackThatWaits()
    {
        QFETCH(const bool, isConnected);
        if (isConnected) {
            connectToHost();
        }
        const QString tiling(Interface::Tiling);
        const QString focus = QStringLiteral("focusWindowRequested");
        IpcPlacementTransport* const transport = m_transport.get();
        QVERIFY(transport->connectSignal(tiling, focus, m_receiver.get(), SLOT(focus(QString))));
        int answers = 0;
        const auto counts = [&answers](const TransportReply&) {
            ++answers;
        };
        bool isGone = false;
        auto last = std::make_shared<QObject>();
        connect(last.get(), &QObject::destroyed, m_receiver.get(), [&] {
            QVERIFY(!transport->isConnected());
            transport->disconnectSignal(tiling, focus, m_receiver.get(), SLOT(focus(QString)));
            transport->sendOneWay(tiling, QStringLiteral("echo"));
            transport->callAsync(nullptr, tiling, QStringLiteral("echo"), {}, counts);
            transport->start();
            transport->stop();
            isGone = true;
        });
        transport->callAsync(nullptr, tiling, QStringLiteral("echo"), {}, [last, &answers](const TransportReply&) {
            ++answers;
        });
        last.reset();
        QVERIFY(!isGone);
        m_transport.reset();
        QVERIFY(isGone);
        QCoreApplication::processEvents();
        QCOMPARE(answers, 0);
    }

    /// The host refuses the picture then, and the compositor sends pixels.
    void descriptorWithoutASocket()
    {
        connectToHost();
        QVERIFY(registerBridge().ok);
        QTemporaryFile file;
        QVERIFY(file.open());
        const QVariantList args{QVariant::fromValue(QDBusUnixFileDescriptor(file.handle())), 1};
        QVERIFY(ask(QString(Interface::Overlay), QStringLiteral("echo"), args).ok);
        QCOMPARE(m_bridge->received, (QVariantList{-1, 1}));

        // A host that names a socket and has none.
        m_bridge->descriptorSocket = m_dir->filePath(QStringLiteral("none"));
        QVERIFY(registerBridge().ok);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(".")));
        QCOMPARE(ask(QString(Interface::Overlay), QStringLiteral("echo"), args).errorName,
                 QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));
        // The next host is without one again.
        m_bridge->descriptorSocket.clear();
        QVERIFY(registerBridge().ok);
        QVERIFY(ask(QString(Interface::Overlay), QStringLiteral("echo"), args).ok);
    }

    /// A picture of a window is longer than a normal line.
    void longLine()
    {
        connectToHost();
        const QByteArray pixels(1024 * 1024 * 4, '\x7f');
        const TransportReply reply = ask(QString(Interface::Overlay), QStringLiteral("echo"), {pixels});
        QVERIFY2(reply.ok, qPrintable(reply.errorMessage));
        QCOMPARE(m_bridge->received, QVariantList{pixels});
    }

    void signalTable()
    {
        QSet<QString> names;
        for (const BridgeSignal& declared : bridgeSignals()) {
            names.insert(declared.interface + declared.name);
            QCOMPARE(QMetaObject::normalizedSignature(declared.signature), QByteArray(declared.signature));
            QVERIFY(QByteArray(declared.signature).startsWith(QByteArray(declared.name.data()).append('(')));
        }
        QCOMPARE(names.size(), static_cast<qsizetype>(bridgeSignals().size()));
    }

private:
    QString socket() const
    {
        return m_dir->filePath(QStringLiteral("a.sock"));
    }
    void startHost()
    {
        m_router = std::make_unique<IpcRouter>();
        m_bridge = std::make_unique<EchoBridge>(*m_router);
        m_router->setMaxRequestLineBytes(BridgeRequestLineBytes);
        QVERIFY(m_router->registerTarget(QString(Target::Bridge), m_bridge.get()));
        QVERIFY(m_router->start(socket()));
    }
    void connectToHost()
    {
        m_transport->start();
        QTRY_VERIFY(m_transport->isConnected());
    }
    TransportReply ask(const QString& interface, const QString& method, const QVariantList& args)
    {
        std::optional<TransportReply> answer;
        m_transport->callAsync(nullptr, interface, method, args, [&answer](const TransportReply& reply) {
            answer = reply;
        });
        if (!QTest::qWaitFor([&answer] {
                return answer.has_value();
            })) {
            qFatal("no answer");
        }
        return *answer;
    }
    TransportReply registerBridge()
    {
        return ask(
            QString(Interface::CompositorBridge), QStringLiteral("registerBridge"),
            {QStringLiteral("kwin"), QString::number(Service::ApiVersion), QStringList{QStringLiteral("borderless")}});
    }

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<EchoBridge> m_bridge;
    std::unique_ptr<IpcRouter> m_router;
    std::unique_ptr<IpcPlacementTransport> m_transport;
    std::unique_ptr<Receiver> m_receiver;
};

QTEST_GUILESS_MAIN(TestPlacementIpcTransport)
#include "test_placement_ipc_transport.moc"
