// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "stores/shadersetstore.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QVariantList>

#include <functional>

namespace PhosphorPlacementSettings {

/**
 * @brief The sets of the Library page.
 *
 * A set that the page saves holds up to three parts: the animations, the
 * decorations and the overlays. It is a ShaderSetStore of its own, whose entry
 * paths start with the part, for example "animations.window.appearance.open"
 * or "decorations.window". One file thus holds the entries of each part in the
 * form that the store of that part writes.
 *
 * Earlier versions saved sets of one part, each kind in a folder of its own.
 * Those files stay where they are, and the page lists them as sets with one
 * part. An import of such a file puts it in the folder of its kind.
 *
 * A row has an `id`, which names the folder and the file. Two sets of two
 * folders can have the same name.
 */
class LibrarySets : public QObject
{
    Q_OBJECT

public:
    /// The stores of the three parts. This object borrows them.
    struct Parts
    {
        ShaderSetStore* animations = nullptr;
        ShaderSetStore* decorations = nullptr;
        ShaderSetStore* overlays = nullptr;
    };

    /// @p setsDir gives the folder of the sets that this object saves.
    LibrarySets(const Parts& parts, std::function<QString()> setsDir, QObject* parent = nullptr);

    /// The sets, sorted by name:
    /// `{ id, name, active, animations: bool, surfaces: int, overlays: int }`.
    /// `surfaces` and `overlays` are the numbers of entries of the part.
    Q_INVOKABLE QVariantList availableSets() const;

    /// Stage the values of a set, like any other edit.
    Q_INVOKABLE bool applySet(const QString& id);

    /// The stored name of the saved set that @p name would replace, or an empty
    /// string. A set of an earlier version is never replaced.
    Q_INVOKABLE QString existingSetName(const QString& name) const;

    /// Save the current values as a set. With @p overwrite false, a name that
    /// is in use is refused. A set that is replaced keeps its description.
    Q_INVOKABLE bool saveCurrentAsSet(const QString& name, bool overwrite = false);

    Q_INVOKABLE bool removeSet(const QString& id);

    /// True when renameSet() accepts @p newName for the set @p id.
    Q_INVOKABLE bool canRenameSet(const QString& id, const QString& newName) const;
    Q_INVOKABLE bool renameSet(const QString& id, const QString& newName);

    /// Copy the file of a set to @p destLocalPath, a local path.
    Q_INVOKABLE bool exportSet(const QString& id, const QString& destLocalPath);

    /// Import a set file of this version or of an earlier one.
    Q_INVOKABLE bool importSet(const QString& sourcePathOrUrl);

Q_SIGNALS:
    void setsChanged();
    void toastRequested(const QString& text);

private:
    struct Part
    {
        QString key; ///< The first part of an entry path and of a row id.
        ShaderSetStore* store;
    };
    struct Entry
    {
        ShaderSetStore* store = nullptr;
        QString name;
        QString description;
    };

    /// The store and the name of the row @p id. The store is null for an id
    /// that names no set.
    Entry find(const QString& id) const;

    /// The store that imports a file with the content @p root. For a file that
    /// no store accepts, it is the store of its kind, so that the message of
    /// that store gives the correct reason.
    ShaderSetStore* storeFor(const QJsonObject& root) const;

    ShaderSetStore::Config combinedConfig(std::function<QString()> setsDir) const;

    QList<Part> m_parts; ///< In the order of a file.
    ShaderSetStore* m_combined = nullptr;
};

} // namespace PhosphorPlacementSettings
