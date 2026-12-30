// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "tilingalgorithmscontroller.h"

#include "tilingmodulelogging.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorPlacementControlCore/AlgorithmScaffold.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorRules/RuleStoreWatcher.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/LuauTileAlgorithm.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingParams.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDate>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QRect>
#include <QSaveFile>
#include <QScreen>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>

namespace PhosphorPlacementTiling {

namespace {

using CD = PhosphorEngineRuntime::ConfigDefaults;

constexpr QLatin1String kCopySuffix{" (Copy)"};

bool isBareBaseName(QStringView name)
{
    if (name.isEmpty()) {
        return false;
    }
    for (const QChar ch : name) {
        const char16_t u = ch.unicode();
        const bool ok =
            (u >= u'A' && u <= u'Z') || (u >= u'a' && u <= u'z') || (u >= u'0' && u <= u'9') || u == u'_' || u == u'-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

QString slugifyAlgorithmName(QStringView name)
{
    QString out;
    out.reserve(name.size());
    bool started = false;
    bool pendingHyphen = false;
    for (const QChar ch : name) {
        const char16_t raw = ch.unicode();
        char16_t lowered = raw;
        if (raw >= u'A' && raw <= u'Z') {
            lowered = static_cast<char16_t>(raw + (u'a' - u'A'));
        } else if (raw >= 0x80) {
            lowered = ch.toLower().unicode();
        }
        const bool isLetter = lowered >= u'a' && lowered <= u'z';
        const bool isDigit = lowered >= u'0' && lowered <= u'9';
        if (!started) {
            if (isLetter) {
                started = true;
                out.append(QChar(lowered));
            }
            continue;
        }
        if (isLetter || isDigit) {
            if (pendingHyphen) {
                out.append(QLatin1Char('-'));
                pendingHyphen = false;
            }
            out.append(QChar(lowered));
        } else {
            pendingHyphen = true;
        }
    }
    return out;
}

QSet<QString> existingAlgorithmBaseNames()
{
    QSet<QString> names;
    const QStringList dirs =
        QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, PhosphorEngineRuntime::scriptedAlgorithmSubdir(),
                                  QStandardPaths::LocateDirectory);
    for (const QString& dirPath : dirs) {
        const QStringList entries = QDir(dirPath).entryList({QStringLiteral("*.luau")}, QDir::Files);
        for (const QString& entry : entries) {
            names.insert(QFileInfo(entry).completeBaseName());
        }
    }
    return names;
}

QString findUniqueAlgorithmPath(const QString& dir, const QString& baseName,
                                const PhosphorTiles::AlgorithmRegistry* registry)
{
    const QSet<QString> existing = existingAlgorithmBaseNames();
    auto taken = [&](const QString& candidate) {
        return (registry != nullptr && registry->algorithm(candidate) != nullptr) || existing.contains(candidate);
    };
    const QString prefix = dir.endsWith(QLatin1Char('/')) ? dir : (dir + QLatin1Char('/'));
    if (!taken(baseName)) {
        return prefix + baseName + QStringLiteral(".luau");
    }
    for (int i = 1; i <= 999; ++i) {
        const QString candidate = baseName + QLatin1Char('-') + QString::number(i);
        if (!taken(candidate)) {
            return prefix + candidate + QStringLiteral(".luau");
        }
    }
    return QString();
}

bool writeFileAtomic(const QString& destPath, const QByteArray& content)
{
    QSaveFile out(destPath);
    if (!out.open(QIODevice::WriteOnly)) {
        return false;
    }
    return out.write(content) == content.size() && out.commit();
}

bool readBoundedScript(const QString& path, QByteArray& outBytes, bool& tooLarge)
{
    tooLarge = false;
    outBytes.clear();
    const QString canonicalPath = QFileInfo(path).canonicalFilePath();
    if (canonicalPath.isEmpty()) {
        return false;
    }
    QFile src(canonicalPath);
    if (!src.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray bytes = src.read(PhosphorTiles::AutotileDefaults::MaxScriptSizeBytes + 1);
    if (src.error() != QFileDevice::NoError) {
        return false;
    }
    if (bytes.size() > PhosphorTiles::AutotileDefaults::MaxScriptSizeBytes) {
        tooLarge = true;
        return false;
    }
    outBytes = bytes;
    return true;
}

QString capabilityGroupFor(const PhosphorTiles::TilingAlgorithm* algo)
{
    if (algo == nullptr) {
        return tilingTr("Other");
    }
    if (algo->producesOverlappingZones()) {
        return tilingTr("Overlapping");
    }
    if (algo->supportsMasterCount()) {
        return tilingTr("Main and stack");
    }
    if (algo->supportsSplitRatio()) {
        return tilingTr("Dynamic split");
    }
    return tilingTr("Fixed layout");
}

bool shouldShowZoneNumber(const QString& mode, int index, int total)
{
    if (mode == QLatin1String("none")) {
        return false;
    }
    if (mode == QLatin1String("first")) {
        return index == 0;
    }
    if (mode == QLatin1String("last")) {
        return index == total - 1;
    }
    if (mode == QLatin1String("firstAndLast")) {
        return index == 0 || index == total - 1;
    }
    return true;
}

QVariantList buildAlgorithmPreviewZones(PhosphorTiles::TilingAlgorithm* algo, const QVariantMap& savedCustom)
{
    QVariantList zones;
    if (algo == nullptr) {
        return zones;
    }
    const int previewW = 1600;
    const int previewH = 900;
    const QRect previewRect(0, 0, previewW, previewH);
    PhosphorTiles::TilingState state(QStringLiteral("preview"));
    state.setMasterCount(PhosphorTiles::AutotileDefaults::DefaultMasterCount);
    state.setSplitRatio(
        std::clamp(algo->defaultSplitRatio(), CD::autotileSplitRatioMin(), CD::autotileSplitRatioMax()));

    const int count = std::max(1, std::min(algo->defaultMaxWindows(), CD::autotileMaxWindowsMax()));
    PhosphorTiles::TilingParams params = PhosphorTiles::TilingParams::forPreview(count, previewRect, &state);
    params.customParams = savedCustom;

    const QVector<QRect> rects = algo->calculateZones(params);
    const QString numberMode = algo->zoneNumberDisplay();
    zones.reserve(rects.size());
    for (int i = 0; i < rects.size(); ++i) {
        const QRect& r = rects.at(i);
        QVariantMap entry;
        entry.insert(QStringLiteral("x"), std::clamp(static_cast<double>(r.x()) / previewW, 0.0, 1.0));
        entry.insert(QStringLiteral("y"), std::clamp(static_cast<double>(r.y()) / previewH, 0.0, 1.0));
        entry.insert(QStringLiteral("w"), std::clamp(static_cast<double>(r.width()) / previewW, 0.0, 1.0));
        entry.insert(QStringLiteral("h"), std::clamp(static_cast<double>(r.height()) / previewH, 0.0, 1.0));
        if (shouldShowZoneNumber(numberMode, i, rects.size())) {
            entry.insert(QStringLiteral("label"), QString::number(i + 1));
        }
        zones.append(entry);
    }
    return zones;
}

} // namespace

TilingAlgorithmsController::TilingAlgorithmsController(PhosphorEngineRuntime::Settings& settings,
                                                       PhosphorPlacementControlCore::PlacementControlSession& session,
                                                       PhosphorTiles::AlgorithmRegistry& algorithmRegistry,
                                                       PhosphorTiles::ScriptedAlgorithmLoader& scriptLoader,
                                                       QObject* parent)
    : PhosphorControl::PageController(scopedTilingPageId(QStringLiteral("tiling-algorithms")), parent)
    , m_settings(settings)
    , m_session(session)
    , m_ipc(session.ipcClient())
    , m_algorithmRegistry(algorithmRegistry)
    , m_scriptLoader(scriptLoader)
    , m_layoutRegistry(std::make_unique<PhosphorZones::LayoutRegistry>(session.ruleStore(), CD::layoutsSubdir()))
{
    m_layoutRegistry->loadLayouts();
    m_layoutRegistry->loadAssignments();

    connect(&m_scriptLoader, &PhosphorTiles::ScriptedAlgorithmLoader::algorithmsChanged, this,
            &TilingAlgorithmsController::rebuildAlgorithmList);
    connect(m_layoutRegistry.get(), &PhosphorZones::LayoutRegistry::layoutSettingsChanged, this,
            &TilingAlgorithmsController::rebuildAlgorithmList);
    connect(&m_settings, &PhosphorEngineRuntime::Settings::defaultAutotileAlgorithmChanged, this,
            &TilingAlgorithmsController::defaultAlgorithmIdChanged);
    connect(&m_settings, &PhosphorEngineRuntime::Settings::autotilePerAlgorithmSettingsChanged, this,
            &TilingAlgorithmsController::rebuildAlgorithmList);

    if (PhosphorRules::RuleStoreWatcher* watcher = m_session.ruleStoreWatcher()) {
        watcher->start();
    }
    if (PhosphorRules::RuleStore* store = m_session.ruleStore()) {
        connect(store, &PhosphorRules::RuleStore::rulesChanged, this, [this](bool) {
            m_layoutRegistry->loadAssignments();
            refreshScreensAndAssignments();
        });
    }

    if (m_ipc) {
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::ready, this,
                &TilingAlgorithmsController::refreshScreensAndAssignments);
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::connectedChanged, this,
                [this](bool connected) {
                    if (!connected) {
                        ++m_refreshGen;
                    }
                });
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::disconnected, this, [this](const QString&) {
            ++m_refreshGen;
            refreshScreensAndAssignments();
        });
        m_layoutsChangedSub =
            m_ipc->subscribe(PhosphorPlacementIpc::Target::Layouts, PhosphorPlacementIpc::Event::Changed);
        m_assignmentsChangedSub =
            m_ipc->subscribe(PhosphorPlacementIpc::Target::Assignments, PhosphorPlacementIpc::Event::Changed);
        connect(m_ipc, &PhosphorPlacementControlCore::PlacementIpcClient::eventReceived, this,
                [this](const QString& target, const QString& signalName, const QJsonArray&) {
                    if (signalName != PhosphorPlacementIpc::Event::Changed) {
                        return;
                    }
                    if (target == PhosphorPlacementIpc::Target::Layouts) {
                        m_scriptLoader.scanAndRegister();
                        m_layoutRegistry->loadLayouts();
                        rebuildAlgorithmList();
                    } else if (target == PhosphorPlacementIpc::Target::Assignments) {
                        m_layoutRegistry->loadAssignments();
                        refreshScreensAndAssignments();
                    }
                });
    }

    refreshScreensAndAssignments();
    rebuildAlgorithmList();
}

TilingAlgorithmsController::~TilingAlgorithmsController()
{
    if (m_ipc) {
        if (m_layoutsChangedSub != 0) {
            m_ipc->unsubscribe(m_layoutsChangedSub);
        }
        if (m_assignmentsChangedSub != 0) {
            m_ipc->unsubscribe(m_assignmentsChangedSub);
        }
    }
}

QString TilingAlgorithmsController::defaultAlgorithmId() const
{
    return m_settings.defaultAutotileAlgorithm();
}

QString TilingAlgorithmsController::algorithmsDirectory() const
{
    return m_scriptLoader.userAlgorithmDir();
}

void TilingAlgorithmsController::refresh()
{
    clearError();
    m_scriptLoader.scanAndRegister();
    m_layoutRegistry->loadLayouts();
    m_layoutRegistry->loadAssignments();
    refreshScreensAndAssignments();
    rebuildAlgorithmList();
}

QString TilingAlgorithmsController::createAlgorithm(const QString& name, const QString& baseTemplate)
{
    namespace Scaffold = PhosphorPlacementControlCore::AlgorithmScaffold;
    clearError();
    const QString trimmed = PhosphorEngineRuntime::clampName(Scaffold::sanitizeMetadataString(name).trimmed());
    if (trimmed.isEmpty()) {
        setError(tilingTr("Enter a name for the new algorithm."));
        return QString();
    }

    QString slug = slugifyAlgorithmName(trimmed);
    if (slug.isEmpty()) {
        slug = QStringLiteral("custom-algorithm");
    }

    const QString dirPath = algorithmsDirectory();
    if (dirPath.isEmpty() || !QDir().mkpath(dirPath)) {
        setError(tilingTr("Could not open the user algorithms folder."));
        return QString();
    }

    const QString destPath = findUniqueAlgorithmPath(dirPath, slug, &m_algorithmRegistry);
    if (destPath.isEmpty()) {
        setError(tilingTr("Too many algorithms share this name. Remove some and try again."));
        return QString();
    }
    const QString newId = QFileInfo(destPath).completeBaseName();

    const QString year = QString::number(QDate::currentDate().year());
    // REUSE-IgnoreStart: the SPDX tags below are data that this file writes into generated scripts.
    const QString copyrightLine = QStringLiteral("-- SPDX-FileCopyrightText: %1 User").arg(year);
    const QString blankHeader = copyrightLine + QStringLiteral("\n-- SPDX-License-Identifier: GPL-3.0-or-later\n");
    // REUSE-IgnoreEnd

    QString content;
    if (baseTemplate.isEmpty() || baseTemplate == QLatin1String("blank")) {
        Scaffold::Capabilities caps;
        caps.masterCount = true;
        caps.splitRatio = true;
        content = Scaffold::buildBlankScaffold(blankHeader, trimmed, newId, caps);
    } else {
        if (!isBareBaseName(baseTemplate)) {
            setError(tilingTr("The selected template could not be used."));
            return QString();
        }
        QString templatePath = scriptedFilePath(baseTemplate);
        if (templatePath.isEmpty()) {
            templatePath = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                                                  PhosphorEngineRuntime::scriptedAlgorithmSubdir() + QLatin1Char('/')
                                                      + baseTemplate + QStringLiteral(".luau"));
        }
        if (templatePath.isEmpty()) {
            setError(tilingTr("The selected template file could not be found."));
            return QString();
        }
        QByteArray bytes;
        bool tooLarge = false;
        if (!readBoundedScript(templatePath, bytes, tooLarge)) {
            setError(tooLarge ? tilingTr("The selected template file is too large to load.")
                              : tilingTr("Could not read the selected template."));
            return QString();
        }
        const QString raw = QString::fromUtf8(bytes);
        content = Scaffold::spliceTemplate(raw, copyrightLine, trimmed, newId);
        if (content.isEmpty()) {
            setError(tilingTr("Could not rewrite the template metadata."));
            return QString();
        }
    }

    if (!writeFileAtomic(destPath, content.toUtf8())) {
        setError(tilingTr("Could not write the new algorithm file."));
        return QString();
    }

    m_scriptLoader.scanAndRegister();
    rebuildAlgorithmList();
    Q_EMIT filesWritten();
    return newId;
}

QString TilingAlgorithmsController::duplicateAlgorithm(const QString& algorithmId)
{
    namespace Scaffold = PhosphorPlacementControlCore::AlgorithmScaffold;
    clearError();
    PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry.algorithm(algorithmId);
    const QString sourcePath = scriptedFilePath(algorithmId);
    if (algo == nullptr || sourcePath.isEmpty()) {
        setError(tilingTr("The selected algorithm file could not be found."));
        return QString();
    }

    const QString dirPath = algorithmsDirectory();
    if (dirPath.isEmpty() || !QDir().mkpath(dirPath)) {
        setError(tilingTr("Could not open the user algorithms folder."));
        return QString();
    }

    const QString baseName = QFileInfo(sourcePath).completeBaseName() + QStringLiteral("-copy");
    const QString destPath = findUniqueAlgorithmPath(dirPath, baseName, &m_algorithmRegistry);
    if (destPath.isEmpty()) {
        setError(tilingTr("Too many copies of this algorithm already exist."));
        return QString();
    }
    const QString newId = QFileInfo(destPath).completeBaseName();

    QByteArray bytes;
    bool tooLarge = false;
    if (!readBoundedScript(sourcePath, bytes, tooLarge)) {
        setError(tooLarge ? tilingTr("That algorithm file is too large to duplicate.")
                          : tilingTr("Could not read the source algorithm file."));
        return QString();
    }
    const QString raw = QString::fromUtf8(bytes);

    QString baseCopyName = Scaffold::sanitizeMetadataString(algo->name()).trimmed();
    while (baseCopyName.endsWith(kCopySuffix)) {
        baseCopyName.chop(kCopySuffix.size());
    }
    const QString newName = baseCopyName + kCopySuffix;
    const QString rewritten = Scaffold::rewriteMetadataNameId(raw, newName, newId);
    if (rewritten.isEmpty()) {
        setError(tilingTr("Could not rewrite the algorithm metadata."));
        return QString();
    }

    if (!writeFileAtomic(destPath, rewritten.toUtf8())) {
        setError(tilingTr("Could not save the duplicated algorithm."));
        return QString();
    }

    m_scriptLoader.scanAndRegister();
    rebuildAlgorithmList();
    Q_EMIT filesWritten();
    return newId;
}

bool TilingAlgorithmsController::deleteAlgorithm(const QString& algorithmId)
{
    clearError();
    if (algorithmId.isEmpty()) {
        setError(tilingTr("No algorithm is selected to delete."));
        return false;
    }

    PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry.algorithm(algorithmId);
    if (algo == nullptr || !algo->isUserScript()) {
        setError(tilingTr("Included algorithms cannot be deleted."));
        return false;
    }

    const QString filePath = scriptedFilePath(algorithmId);
    if (filePath.isEmpty()) {
        setError(tilingTr("The algorithm file could not be found."));
        return false;
    }

    const QString rawUserDir = QFileInfo(algorithmsDirectory()).canonicalFilePath();
    const QString userDirPrefix = rawUserDir + QLatin1Char('/');
    const QString canonicalPath = QFileInfo(filePath).canonicalFilePath();
    if (rawUserDir.isEmpty() || canonicalPath.isEmpty() || !canonicalPath.startsWith(userDirPrefix)) {
        setError(tilingTr("Only algorithms inside your user folder can be deleted."));
        return false;
    }

    if (!QFile::remove(canonicalPath)) {
        setError(tilingTr("Could not delete the algorithm file."));
        return false;
    }

    m_scriptLoader.scanAndRegister();
    if (m_algorithmRegistry.algorithm(algorithmId) == nullptr && m_settings.defaultAutotileAlgorithm() == algorithmId) {
        m_settings.setDefaultAutotileAlgorithm(QString(PhosphorZones::NoTilingAlgorithm));
    }
    rebuildAlgorithmList();
    Q_EMIT filesWritten();
    return true;
}

bool TilingAlgorithmsController::importAlgorithm(const QString& filePathOrUrl)
{
    clearError();
    const QString path = toLocalFilePath(filePathOrUrl);
    if (path.isEmpty()) {
        setError(tilingTr("Choose a local algorithm file to import."));
        return false;
    }

    const QFileInfo source(path);
    if (!source.exists() || !source.isFile()) {
        setError(tilingTr("Could not read the algorithm file."));
        return false;
    }
    if (source.suffix().compare(QLatin1String("luau"), Qt::CaseInsensitive) != 0) {
        setError(tilingTr("Only Luau algorithm files (.luau) can be imported."));
        return false;
    }
    if (!isBareBaseName(source.completeBaseName())) {
        setError(tilingTr("Algorithm file names may contain only letters, digits, hyphens, and underscores."));
        return false;
    }
    if (source.size() > PhosphorTiles::AutotileDefaults::MaxScriptSizeBytes) {
        setError(tilingTr("That algorithm file is too large to load."));
        return false;
    }

    const QString dirPath = algorithmsDirectory();
    if (dirPath.isEmpty() || !QDir().mkpath(dirPath)) {
        setError(tilingTr("Could not open the user algorithms folder."));
        return false;
    }
    const QString prefix = dirPath.endsWith(QLatin1Char('/')) ? dirPath : (dirPath + QLatin1Char('/'));
    QString destPath = prefix + source.completeBaseName() + QStringLiteral(".luau");
    const QFileInfo destInfo(destPath);
    if (destInfo.exists() && source.canonicalFilePath() == destInfo.canonicalFilePath()) {
        m_scriptLoader.scanAndRegister();
        rebuildAlgorithmList();
        return true;
    }
    if (destInfo.exists()) {
        destPath = findUniqueAlgorithmPath(dirPath, source.completeBaseName(), nullptr);
        if (destPath.isEmpty()) {
            setError(tilingTr("Too many algorithms share this name. Remove some and try again."));
            return false;
        }
    }

    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) {
        setError(tilingTr("Could not read the algorithm file."));
        return false;
    }
    const QByteArray bytes = in.read(PhosphorTiles::AutotileDefaults::MaxScriptSizeBytes + 1);
    if (in.error() != QFileDevice::NoError) {
        setError(tilingTr("Could not read the algorithm file."));
        return false;
    }
    if (bytes.size() > PhosphorTiles::AutotileDefaults::MaxScriptSizeBytes) {
        setError(tilingTr("That algorithm file is too large to load."));
        return false;
    }
    in.close();

    if (!writeFileAtomic(destPath, bytes)) {
        setError(tilingTr("Could not copy the algorithm file."));
        return false;
    }

    m_scriptLoader.scanAndRegister();
    rebuildAlgorithmList();
    Q_EMIT filesWritten();
    return true;
}

bool TilingAlgorithmsController::exportAlgorithm(const QString& algorithmId, const QString& filePathOrUrl)
{
    clearError();
    const QString destPath = toLocalFilePath(filePathOrUrl);
    const QString sourcePath = scriptedFilePath(algorithmId);
    if (destPath.isEmpty() || sourcePath.isEmpty()) {
        setError(tilingTr("Could not export the algorithm."));
        return false;
    }

    QByteArray bytes;
    bool tooLarge = false;
    if (!readBoundedScript(sourcePath, bytes, tooLarge)) {
        setError(tooLarge ? tilingTr("That algorithm file is too large to export.")
                          : tilingTr("Could not read the algorithm file for export."));
        return false;
    }

    if (!writeFileAtomic(destPath, bytes)) {
        setError(tilingTr("Could not write the exported algorithm file."));
        return false;
    }
    return true;
}

void TilingAlgorithmsController::setDefaultAlgorithm(const QString& algorithmId)
{
    clearError();
    if (m_settings.defaultAutotileAlgorithm() == algorithmId) {
        return;
    }
    m_settings.setDefaultAutotileAlgorithm(algorithmId);
}

void TilingAlgorithmsController::clearDefaultAlgorithm()
{
    setDefaultAlgorithm(QString(PhosphorZones::NoTilingAlgorithm));
}

void TilingAlgorithmsController::setAlgorithmHidden(const QString& algorithmId, bool hidden)
{
    clearError();
    if (algorithmId.isEmpty()) {
        return;
    }
    m_layoutRegistry->rereadLayoutSettingsAfterFailure();
    QJsonObject overrides = m_layoutRegistry->loadAutotileOverrides(algorithmId);
    if (hidden) {
        overrides.insert(PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true);
    } else {
        overrides.remove(PhosphorZones::ZoneJsonKeys::HiddenFromSelector);
    }
    if (!m_layoutRegistry->saveAutotileOverrides(algorithmId, overrides)) {
        setError(tilingTr("Could not update algorithm visibility."));
        return;
    }
    rebuildAlgorithmList();
    Q_EMIT filesWritten();
}

void TilingAlgorithmsController::assignToScreen(const QString& algorithmId, const QString& screenName)
{
    clearError();
    if (algorithmId.isEmpty() || screenName.isEmpty() || m_algorithmRegistry.algorithm(algorithmId) == nullptr) {
        return;
    }
    const QString prefixedId = PhosphorLayout::LayoutId::makeAutotileId(algorithmId);
    if (m_ipc && m_ipc->isConnected()) {
        const QJsonArray changes{QJsonObject{
            {QStringLiteral("screen"), screenName},
            {QStringLiteral("mode"), QString::fromLatin1(PhosphorPlacementIpc::Mode::Tiling)},
            {QStringLiteral("layout"), prefixedId},
        }};
        m_ipc->call(PhosphorPlacementIpc::Target::Assignments, QLatin1StringView("apply"), QJsonArray{changes, false},
                    this, [this](const PhosphorIpc::IpcReply& reply) {
                        if (reply.isError()) {
                            setError(tilingTr("Could not apply the screen assignment to the placement host."));
                            return;
                        }
                        m_layoutRegistry->loadAssignments();
                        refreshScreensAndAssignments();
                        Q_EMIT filesWritten();
                    });
        return;
    }
    if (!m_layoutRegistry->assignLayoutById(screenName, 0, QString(), prefixedId)) {
        setError(tilingTr("Could not save the screen assignment."));
        return;
    }
    refreshScreensAndAssignments();
    Q_EMIT filesWritten();
}

QString TilingAlgorithmsController::screenLabel(const QString& screenId) const
{
    const QString label = m_screenLabels.value(screenId);
    return label.isEmpty() ? screenId : label;
}

void TilingAlgorithmsController::openAlgorithmsFolder()
{
    const QString dir = algorithmsDirectory();
    if (dir.isEmpty()) {
        return;
    }
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void TilingAlgorithmsController::openInTextEditor(const QString& algorithmId)
{
    const QString path = scriptedFilePath(algorithmId);
    if (path.isEmpty()) {
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void TilingAlgorithmsController::clearError()
{
    if (!m_lastError.isEmpty()) {
        m_lastError.clear();
        Q_EMIT lastErrorChanged();
    }
}

void TilingAlgorithmsController::apply()
{
    Q_EMIT applyResult(true, QString());
}

void TilingAlgorithmsController::discard()
{
    Q_EMIT discardResult(true, QString());
}

void TilingAlgorithmsController::resetToDefaults()
{
    // Library pages have no settings to reset.
}

void TilingAlgorithmsController::rebuildAlgorithmList()
{
    QVariantList rows;
    const QStringList ids = m_algorithmRegistry.availableAlgorithms();
    const QVariantMap perAlgo = m_settings.autotilePerAlgorithmSettings();
    rows.reserve(ids.size());

    for (const QString& id : ids) {
        PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry.algorithm(id);
        if (algo == nullptr) {
            continue;
        }
        const QJsonObject overrides = m_layoutRegistry->loadAutotileOverrides(id);
        const bool hidden = overrides.value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector).toBool(false);
        const QVariantMap savedCustom =
            perAlgo.value(id).toMap().value(PhosphorTiles::AutotileJsonKeys::CustomParams).toMap();

        QVariantMap row;
        row.insert(QStringLiteral("id"), id);
        row.insert(QStringLiteral("name"), algo->name());
        row.insert(QStringLiteral("description"), algo->description());
        row.insert(QStringLiteral("isUserScript"), algo->isUserScript());
        row.insert(QStringLiteral("isScripted"), algo->isScripted());
        row.insert(QStringLiteral("canDelete"), algo->isUserScript());
        row.insert(QStringLiteral("hiddenFromSelector"), hidden);
        row.insert(QStringLiteral("supportsSplitRatio"), algo->supportsSplitRatio());
        row.insert(QStringLiteral("supportsMasterCount"), algo->supportsMasterCount());
        row.insert(QStringLiteral("supportsMemory"), algo->supportsMemory());
        row.insert(QStringLiteral("supportsScriptState"), algo->supportsScriptState());
        row.insert(QStringLiteral("supportsCustomParams"), algo->supportsCustomParams());
        row.insert(QStringLiteral("producesOverlappingZones"), algo->producesOverlappingZones());
        row.insert(QStringLiteral("defaultMaxWindows"), algo->defaultMaxWindows());
        row.insert(QStringLiteral("capabilityGroup"), capabilityGroupFor(algo));
        row.insert(QStringLiteral("sourcePath"), scriptedFilePath(id));
        row.insert(QStringLiteral("inUseScreens"), m_inUseByAlgoId.value(id));
        row.insert(QStringLiteral("previewZones"), buildAlgorithmPreviewZones(algo, savedCustom));
        rows.append(row);
    }

    if (m_algorithms == rows) {
        return;
    }
    m_algorithms = std::move(rows);
    Q_EMIT algorithmsChanged();
}

void TilingAlgorithmsController::refreshScreensAndAssignments()
{
    const quint64 gen = ++m_refreshGen;

    QStringList detectedScreens;
    QHash<QString, QString> detectedLabels;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr) {
        for (const QScreen* screen : QGuiApplication::screens()) {
            if (screen == nullptr) {
                continue;
            }
            QString screenId = PhosphorScreens::ScreenIdentity::identifierFor(screen);
            if (screenId.isEmpty()) {
                screenId = screen->name();
            }
            if (!screenId.isEmpty() && !detectedScreens.contains(screenId)) {
                detectedScreens.append(screenId);
                detectedLabels.insert(screenId, screen->name().isEmpty() ? screenId : screen->name());
            }
        }
    }

    auto resolveLocalInUse = [this](const QStringList& screens) {
        QHash<QString, QStringList> inUse;
        for (const QString& screen : screens) {
            const PhosphorZones::AssignmentEntry entry = m_layoutRegistry->assignmentEntryForScreen(screen);
            if (entry.mode != PhosphorZones::AssignmentEntry::Autotile || entry.tilingAlgorithm.isEmpty()
                || entry.tilingAlgorithm == PhosphorZones::NoTilingAlgorithm) {
                continue;
            }
            inUse[entry.tilingAlgorithm].append(screen);
        }
        return inUse;
    };

    auto applyResult = [this](const QStringList& screens, const QHash<QString, QString>& labels,
                              QHash<QString, QStringList> inUse) {
        const bool screensOrLabelsChanged = (m_screens != screens) || (m_screenLabels != labels);
        m_screenLabels = labels;
        if (m_screens != screens) {
            m_screens = screens;
            Q_EMIT screensChanged();
        } else if (screensOrLabelsChanged) {
            Q_EMIT screensChanged();
        }
        if (m_inUseByAlgoId != inUse) {
            m_inUseByAlgoId = std::move(inUse);
            rebuildAlgorithmList();
        }
    };

    if (!m_ipc || !m_ipc->isConnected()) {
        applyResult(detectedScreens, detectedLabels, resolveLocalInUse(detectedScreens));
        return;
    }

    m_ipc->call(
        PhosphorPlacementIpc::Target::Screens, QLatin1StringView("list"), {}, this,
        [this, gen, detectedScreens, detectedLabels, resolveLocalInUse,
         applyResult](const PhosphorIpc::IpcReply& reply) {
            if (gen != m_refreshGen) {
                return;
            }
            QStringList screens = detectedScreens;
            QHash<QString, QString> labels = detectedLabels;
            if (!reply.isError() && reply.result.isArray()) {
                const QList<PhosphorPlacementIpc::ScreenInfo> monitors =
                    PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::ScreenInfo>(reply.result.toArray());
                QStringList ipcScreens;
                QHash<QString, QString> ipcLabels;
                for (const PhosphorPlacementIpc::ScreenInfo& monitor : monitors) {
                    if (!monitor.parts.isEmpty()) {
                        for (const PhosphorPlacementIpc::ScreenPart& part : monitor.parts) {
                            if (!part.screen.isEmpty() && !ipcScreens.contains(part.screen)) {
                                ipcScreens.append(part.screen);
                                const QString label = !part.name.isEmpty() ? part.name : part.screen;
                                ipcLabels.insert(part.screen, label);
                            }
                        }
                        continue;
                    }
                    if (!monitor.screen.isEmpty() && !ipcScreens.contains(monitor.screen)) {
                        ipcScreens.append(monitor.screen);
                        const QString label = !monitor.name.isEmpty()
                            ? monitor.name
                            : (!monitor.output.isEmpty() ? monitor.output : monitor.screen);
                        ipcLabels.insert(monitor.screen, label);
                    }
                }
                if (!ipcScreens.isEmpty()) {
                    screens = std::move(ipcScreens);
                    labels = std::move(ipcLabels);
                }
            }

            if (!m_ipc || !m_ipc->isConnected()) {
                applyResult(screens, labels, resolveLocalInUse(screens));
                return;
            }

            m_ipc->call(
                PhosphorPlacementIpc::Target::Assignments, QLatin1StringView("states"), {}, this,
                [this, gen, screens, labels, resolveLocalInUse, applyResult](const PhosphorIpc::IpcReply& statesReply) {
                    if (gen != m_refreshGen) {
                        return;
                    }
                    if (statesReply.isError() || !statesReply.result.isArray()) {
                        applyResult(screens, labels, resolveLocalInUse(screens));
                        return;
                    }
                    const QList<PhosphorPlacementIpc::ScreenStateInfo> states =
                        PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::ScreenStateInfo>(
                            statesReply.result.toArray());
                    QHash<QString, QStringList> inUse;
                    for (const PhosphorPlacementIpc::ScreenStateInfo& state : states) {
                        if (state.screen.isEmpty() || state.mode == PhosphorPlacementIpc::Mode::Off
                            || state.assignedMode != PhosphorPlacementIpc::Mode::Tiling) {
                            continue;
                        }
                        QString algoId =
                            !state.activeAlgorithmId.isEmpty() ? state.activeAlgorithmId : state.algorithmId;
                        if (algoId.isEmpty() || algoId == PhosphorZones::NoTilingAlgorithm) {
                            continue;
                        }
                        if (!inUse[algoId].contains(state.screen)) {
                            inUse[algoId].append(state.screen);
                        }
                    }
                    applyResult(screens, labels, std::move(inUse));
                });
        });
}

void TilingAlgorithmsController::setError(const QString& message)
{
    if (m_lastError != message) {
        m_lastError = message;
        Q_EMIT lastErrorChanged();
    }
}

QString TilingAlgorithmsController::scriptedFilePath(const QString& algorithmId) const
{
    if (algorithmId.isEmpty()) {
        return QString();
    }
    PhosphorTiles::TilingAlgorithm* algo = m_algorithmRegistry.algorithm(algorithmId);
    auto* scripted = qobject_cast<PhosphorTiles::LuauTileAlgorithm*>(algo);
    if (scripted == nullptr) {
        return QString();
    }
    const QString path = scripted->filePath();
    if (path.isEmpty() || !QFile::exists(path)) {
        return QString();
    }
    return path;
}

QString TilingAlgorithmsController::toLocalFilePath(const QString& pathOrUrl)
{
    const QString trimmed = pathOrUrl.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    const QUrl url(trimmed);
    QString localPath;
    if (!url.scheme().isEmpty()) {
        if (!url.isLocalFile()) {
            return QString();
        }
        localPath = url.toLocalFile();
    } else {
        localPath = trimmed;
    }
    return PhosphorEngineRuntime::Utils::sanitizeIOPath(localPath);
}

} // namespace PhosphorPlacementTiling
