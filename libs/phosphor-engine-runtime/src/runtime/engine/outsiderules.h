// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleStore.h>

#include <QFileInfo>
#include <QList>
#include <QSet>
#include <QString>
#include <QUuid>

#include <optional>
#include <utility>

namespace PhosphorEngineRuntime {

/// The rules that another program saved and the runtime has not read: the host holds the reload, or the watcher has
/// not reported them yet. A screen id or a desktop number moves in the rules of the runtime, and it must move in these
/// rules too, or they name what no longer exists. The runtime reads them later.
///
/// Make one before the runtime writes its own moved rules, and call move() after that write. The write merges by the id
/// of a rule, and a rule of a context gets a new id when it moves. So the write alone would drop the edit of another
/// program.
class OutsideRules
{
public:
    explicit OutsideRules(PhosphorRules::RuleStore* store)
        : m_store(store)
    {
        if (!store) {
            return;
        }
        // An earlier save can have failed. Its rules are not a change of another program. This can fail again, for
        // example after the file was broken. The rules in the file must move also then.
        const bool isSaved = store->setAllRules(store->ruleSet().rules());
        const PhosphorRules::RuleStore file(store->filePath());
        // A file that is gone, empty or broken does not replace the rules of the runtime at a reload either.
        const bool isEmptyFile = file.ruleSet().isEmpty() && (file.blankFile() || !QFileInfo::exists(file.filePath()));
        // A store that refuses to write will not write the moved rules either, so they move here, also in an equal
        // file.
        const bool isRefused = store->loadFailed();
        // A failure that can pass, for example a busy file. The file does not have the last changes of the runtime, so
        // its rules must not replace them. The next write merges both.
        m_isUnsaved = !isSaved && !isRefused;
        if (!m_isUnsaved && !file.loadFailed() && !isEmptyFile
            && (isRefused || file.ruleSet().rules() != store->ruleSet().rules())) {
            m_path = file.filePath();
            m_rules = file.ruleSet().rules();
            m_ownRules = store->ruleSet().rules();
        }
    }

    /// @p transform gives the moved rules, or std::nullopt when no rule moves.
    template<typename Transform>
    void move(const Transform& transform) const
    {
        if (m_isUnsaved) {
            moveAfterTheMerge(transform);
            return;
        }
        if (!m_rules) {
            return;
        }
        const auto moved = [&transform](const QList<PhosphorRules::Rule>& rules) {
            const std::optional<QList<PhosphorRules::Rule>> result = transform(rules);
            return result.value_or(rules);
        };
        QList<PhosphorRules::Rule> rules = moved(*m_rules);
        QSet<QUuid> known;
        for (const QList<PhosphorRules::Rule>& list : {rules, *m_rules, m_ownRules, moved(m_ownRules)}) {
            for (const PhosphorRules::Rule& rule : list) {
                known.insert(rule.id);
            }
        }
        // The write of the runtime merged its own rules into the file, also ones that the other program removed.
        // A rule that is in neither list is new since then, so it stays.
        PhosphorRules::RuleStore file(m_path);
        for (const PhosphorRules::Rule& rule : file.ruleSet().rules()) {
            if (!known.contains(rule.id)) {
                rules.append(rule);
            }
        }
        write(file, rules);
    }

private:
    /// The merge of the write saw moved and unmoved numbers together, so nothing tells which part of a rule has moved.
    /// The file thus gets the rules of the runtime as they are, and an edit or a removal of these rules by the other
    /// program is lost. The rules that the runtime does not know have not moved, so they move here. A setting whose
    /// screen and desktop the runtime also has a setting for is such a rule of the runtime, because both have one id.
    template<typename Transform>
    void moveAfterTheMerge(const Transform& transform) const
    {
        QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
        // The runtime writes nothing when none of its own rules moves. The file can then still have a rule that the
        // runtime deleted.
        if (!m_store->setAllRules(rules)) {
            warnUnmoved(m_store->filePath());
            return;
        }
        QSet<QUuid> known;
        for (const PhosphorRules::Rule& rule : std::as_const(rules)) {
            known.insert(rule.id);
        }
        PhosphorRules::RuleStore file(m_store->filePath());
        QList<PhosphorRules::Rule> waiting;
        for (const PhosphorRules::Rule& rule : file.ruleSet().rules()) {
            if (!known.contains(rule.id)) {
                waiting.append(rule);
            }
        }
        const QList<PhosphorRules::Rule> moved = transform(waiting).value_or(waiting);
        for (const PhosphorRules::Rule& rule : moved) {
            if (!known.contains(rule.id)) {
                rules.append(rule);
            }
        }
        write(file, rules);
    }

    static void write(PhosphorRules::RuleStore& file, const QList<PhosphorRules::Rule>& rules)
    {
        if (!file.setAllRules(rules)) {
            warnUnmoved(file.filePath());
        }
    }

    static void warnUnmoved(const QString& path)
    {
        qCWarning(lcDaemon) << "Could not move the screens and desktops in the rules of another program in" << path;
    }

    PhosphorRules::RuleStore* m_store = nullptr;
    bool m_isUnsaved = false;
    QString m_path;
    std::optional<QList<PhosphorRules::Rule>> m_rules;
    QList<PhosphorRules::Rule> m_ownRules;
};

} // namespace PhosphorEngineRuntime
