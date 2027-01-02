// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

namespace PhosphorPlacementSettings {

class RuleController;

/**
 * @brief Deletes a shader pack of the user, for the dialog of the Library page.
 *
 * The folder goes to the trash at once. Then each setting and each rule that
 * names the pack goes on with "None", or with the rest of its chain. This is a
 * staged edit, which waits for Apply. When another pack has the same id, the
 * settings go on with that pack, and nothing is staged.
 *
 * A saved set, a saved profile and the presets of the pack do not change. The
 * settings of another program that uses the same pack folder are not known here.
 */
class PackRemoval : public QObject
{
    Q_OBJECT

public:
    /// Borrows @p rules. It can be null.
    explicit PackRemoval(RuleController* rules, QObject* parent = nullptr);

    /// The text of the question for @p effect, a row of `availableShaderEffects()`
    /// of @p bridge: where the pack goes, and what happens to its uses. Empty
    /// for a pack that the user cannot delete.
    Q_INVOKABLE QString question(QObject* bridge, const QVariantMap& effect) const;

    /// Delete the pack. After a failure, toastRequested() tells the reason and
    /// no setting changes.
    Q_INVOKABLE bool remove(QObject* bridge, const QVariantMap& effect);

Q_SIGNALS:
    void toastRequested(const QString& text);

private:
    RuleController* m_rules;
};

} // namespace PhosphorPlacementSettings
