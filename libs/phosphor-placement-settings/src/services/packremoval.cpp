// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "packremoval.h"

#include "packowner.h"
#include "packtrash.h"
#include "placementi18n.h"
#include "rules/rulecontroller.h"

#include <QStringList>

namespace PhosphorPlacementSettings {

namespace {

QString idOf(const QVariantMap& effect)
{
    return effect.value(QLatin1String("id")).toString();
}

QString typeOf(const QVariantMap& effect)
{
    return effect.value(QLatin1String("type")).toString();
}

std::optional<PackTrash::OtherPack> otherPack(const PackPlace& place)
{
    return PackTrash::otherPack(place.folder, place.userFolder, place.searchPaths, place.isOverlay);
}

} // namespace

PackRemoval::PackRemoval(RuleController* rules, QObject* parent)
    : QObject(parent)
    , m_rules(rules)
{
}

QString PackRemoval::question(QObject* bridge, const QVariantMap& effect) const
{
    const auto* owner = dynamic_cast<const IPackOwner*>(bridge);
    const QString id = idOf(effect);
    const QString type = typeOf(effect);
    const std::optional<PackPlace> place = owner ? owner->ownPack(id, type) : std::nullopt;
    if (!place) {
        return {};
    }
    QStringList sentences{PlacementI18n::tr("The pack goes to the trash.")};
    if (const auto other = otherPack(*place)) {
        sentences.append((other->isUserPack ? PlacementI18n::tr("The pack “%1” takes its place.")
                                            : PlacementI18n::tr("The included pack “%1” takes its place."))
                             .arg(other->name));
        return sentences.join(QLatin1Char(' '));
    }

    QStringList toNone;
    QStringList toRest;
    for (const PackUse& use : owner->packUses(id, type)) {
        (use.hasOthers ? toRest : toNone).append(use.label);
    }
    const qsizetype settingsToNone = toNone.size();
    const qsizetype settingsToRest = toRest.size();
    if (const auto family = owner->ruleFamily(type); family && m_rules) {
        for (const PackUse& use : m_rules->packUses(*family, id)) {
            (use.hasOthers ? toRest : toNone).append(use.label);
        }
    }
    // A rule starts the sentence when it is the only place.
    const auto placeText = [](const QStringList& labels, qsizetype settings) {
        if (labels.size() == 1) {
            return settings == 1 ? labels.first() : PlacementI18n::tr("Rule “%1”").arg(labels.first());
        }
        QStringList list = labels.first(settings);
        for (const QString& rule : labels.sliced(settings)) {
            list.append(PlacementI18n::tr("rule “%1”").arg(rule));
        }
        return list.join(QStringLiteral(", "));
    };
    if (!toNone.isEmpty()) {
        sentences.append((toNone.size() == 1 ? PlacementI18n::tr("%1 goes on with “None”.")
                                             : PlacementI18n::tr("These places go on with “None”: %1."))
                             .arg(placeText(toNone, settingsToNone)));
    }
    if (!toRest.isEmpty()) {
        sentences.append((toRest.size() == 1 ? PlacementI18n::tr("%1 goes on without it.")
                                             : PlacementI18n::tr("These places go on without it: %1."))
                             .arg(placeText(toRest, settingsToRest)));
    }
    return sentences.join(QLatin1Char(' '));
}

bool PackRemoval::remove(QObject* bridge, const QVariantMap& effect)
{
    auto* owner = dynamic_cast<IPackOwner*>(bridge);
    const QString id = idOf(effect);
    const QString type = typeOf(effect);
    const std::optional<PackPlace> place = owner ? owner->ownPack(id, type) : std::nullopt;
    if (!place) {
        return false;
    }
    const PackTrash::Result result = PackTrash::moveToTrash(place->folder, place->userFolder);
    if (result != PackTrash::Result::Success) {
        Q_EMIT toastRequested(PackTrash::errorMessage(result, place->name));
        return false;
    }
    // Only the registry knows whether it takes another pack with this id.
    if (owner->rescanForPack(id, type)) {
        return true;
    }
    owner->dropPack(id, type);
    if (const auto family = owner->ruleFamily(type); family && m_rules) {
        m_rules->dropPack(*family, id);
    }
    return true;
}

} // namespace PhosphorPlacementSettings
