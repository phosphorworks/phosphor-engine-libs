// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "matchexpressiontreemodel.h"

#include <QByteArray>
#include <QHash>
#include <QVarLengthArray>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace PhosphorPlacementSettings {

namespace {

const QString& kindWireString(uint8_t kindValue)
{
    static const std::array<QString, 4> kKinds = {
        QStringLiteral("leaf"),
        QStringLiteral("all"),
        QStringLiteral("any"),
        QStringLiteral("none"),
    };
    return kKinds[kindValue < kKinds.size() ? kindValue : 1u];
}

struct PendingComposite
{
    int32_t nodeIndex = 0;
    QVariantList children;
};

} // namespace

MatchExpressionTreeModel::MatchExpressionTreeModel(QObject* parent)
    : QAbstractItemModel(parent)
{
}

MatchExpressionTreeModel::~MatchExpressionTreeModel() = default;

void MatchExpressionTreeModel::setMatchJson(const QVariantMap& json)
{
    if (m_json == json) {
        return;
    }
    // Full reset because the tree structure may change arbitrarily, such as a
    // composite kind flip or child count change. Rebuilding the flat arena is
    // simpler and safer than emitting per-row signals.
    beginResetModel();
    m_json = json;
    buildFlatTree(json);
    endResetModel();
    Q_EMIT matchJsonChanged();
}

void MatchExpressionTreeModel::buildFlatTree(const QVariantMap& rootJson)
{
    static const QString kKeyField = QStringLiteral("field");
    static const QString kKeyOp = QStringLiteral("op");
    static const QString kKeyValue = QStringLiteral("value");
    static const QString kKeyAny = QStringLiteral("any");
    static const QString kKeyNone = QStringLiteral("none");
    static const QString kKeyAll = QStringLiteral("all");

    m_nodes.clear();
    m_leaves.clear();
    m_ancestorFlagsCache.clear();

    QVarLengthArray<PendingComposite, 16> queue;

    const auto appendNode = [&](const QVariantMap& map, int32_t parentIndex, int32_t row, int32_t depth,
                                bool isLastChild) {
        const int32_t nodeIdx = static_cast<int32_t>(m_nodes.size());
        NodeMeta meta;
        meta.parentIndex = parentIndex;
        meta.row = row;
        meta.depth = depth;
        meta.isLastChild = isLastChild;

        if (const auto fieldIt = map.constFind(kKeyField); fieldIt != map.constEnd()) {
            meta.kind = NodeKind::Leaf;
            meta.leafIndex = static_cast<int32_t>(m_leaves.size());
            LeafPayload leaf;
            leaf.fieldWire = fieldIt.value().toString();
            if (const auto opIt = map.constFind(kKeyOp); opIt != map.constEnd()) {
                leaf.opWire = opIt.value().toString();
            }
            if (const auto valIt = map.constFind(kKeyValue); valIt != map.constEnd()) {
                leaf.value = valIt.value();
            }
            m_leaves.push_back(std::move(leaf));
            m_nodes.push_back(meta);
            return;
        }

        // Composite: pick the first recognized group key so a hand-edited JSON
        // with multiple group keys folds onto one deterministic shape.
        QVariantList children;
        if (const auto anyIt = map.constFind(kKeyAny); anyIt != map.constEnd()) {
            meta.kind = NodeKind::Any;
            children = anyIt.value().toList();
        } else if (const auto noneIt = map.constFind(kKeyNone); noneIt != map.constEnd()) {
            meta.kind = NodeKind::None;
            children = noneIt.value().toList();
        } else {
            meta.kind = NodeKind::All;
            if (const auto allIt = map.constFind(kKeyAll); allIt != map.constEnd()) {
                children = allIt.value().toList();
            }
        }
        m_nodes.push_back(meta);
        if (!children.isEmpty()) {
            queue.append(PendingComposite{nodeIdx, std::move(children)});
        }
    };

    appendNode(rootJson, -1, 0, 0, true);

    for (qsizetype q = 0; q < queue.size(); ++q) {
        const int32_t parentIdx = queue[q].nodeIndex;
        const int32_t childDepth = m_nodes[static_cast<std::size_t>(parentIdx)].depth + 1;
        const int32_t firstChild = static_cast<int32_t>(m_nodes.size());
        const QVariantList kids = std::move(queue[q].children);
        const int32_t kidCount = static_cast<int32_t>(kids.size());

        m_nodes[static_cast<std::size_t>(parentIdx)].firstChild = firstChild;
        m_nodes[static_cast<std::size_t>(parentIdx)].childCount = kidCount;
        const std::size_t needed = m_nodes.size() + static_cast<std::size_t>(kidCount);
        if (needed > m_nodes.capacity()) {
            m_nodes.reserve(std::max(needed, m_nodes.capacity() * 2));
        }

        for (int32_t i = 0; i < kidCount; ++i) {
            appendNode(kids.at(i).toMap(), parentIdx, i, childDepth, i == kidCount - 1);
        }
    }
}

int32_t MatchExpressionTreeModel::nodeIndexOf(const QModelIndex& index) const noexcept
{
    if (!index.isValid() || index.model() != this) {
        return -1;
    }
    const quintptr id = index.internalId();
    if (id == 0 || id > m_nodes.size()) {
        return -1;
    }
    return static_cast<int32_t>(id - 1);
}

QModelIndex MatchExpressionTreeModel::index(int row, int column, const QModelIndex& parentIndex) const
{
    if (!hasIndex(row, column, parentIndex)) {
        return {};
    }
    if (!parentIndex.isValid()) {
        if (m_nodes.empty() || row != 0) {
            return {};
        }
        return createIndex(row, column, quintptr{1});
    }
    const int32_t parentIdx = nodeIndexOf(parentIndex);
    if (parentIdx < 0) {
        return {};
    }
    const NodeMeta& parentMeta = m_nodes[static_cast<std::size_t>(parentIdx)];
    if (row < 0 || row >= parentMeta.childCount) {
        return {};
    }
    const int32_t childIdx = parentMeta.firstChild + row;
    return createIndex(row, column, static_cast<quintptr>(childIdx) + 1);
}

QModelIndex MatchExpressionTreeModel::parent(const QModelIndex& child) const
{
    const int32_t childIdx = nodeIndexOf(child);
    if (childIdx < 0) {
        return {};
    }
    const int32_t parentIdx = m_nodes[static_cast<std::size_t>(childIdx)].parentIndex;
    if (parentIdx < 0) {
        return {};
    }
    const NodeMeta& parentMeta = m_nodes[static_cast<std::size_t>(parentIdx)];
    return createIndex(parentMeta.row, 0, static_cast<quintptr>(parentIdx) + 1);
}

int MatchExpressionTreeModel::rowCount(const QModelIndex& parentIndex) const
{
    if (!parentIndex.isValid()) {
        return m_nodes.empty() ? 0 : 1;
    }
    const int32_t nodeIdx = nodeIndexOf(parentIndex);
    return nodeIdx >= 0 ? m_nodes[static_cast<std::size_t>(nodeIdx)].childCount : 0;
}

int MatchExpressionTreeModel::columnCount(const QModelIndex& parentIndex) const
{
    Q_UNUSED(parentIndex);
    return 1;
}

QVariant MatchExpressionTreeModel::data(const QModelIndex& index, int role) const
{
    const int32_t nodeIdx = nodeIndexOf(index);
    if (nodeIdx < 0) {
        return {};
    }
    const NodeMeta& meta = m_nodes[static_cast<std::size_t>(nodeIdx)];
    switch (role) {
    case KindRole:
        return kindWireString(static_cast<uint8_t>(meta.kind));
    case FieldWireRole:
        return meta.leafIndex >= 0 ? m_leaves[static_cast<std::size_t>(meta.leafIndex)].fieldWire : QString();
    case OpWireRole:
        return meta.leafIndex >= 0 ? m_leaves[static_cast<std::size_t>(meta.leafIndex)].opWire : QString();
    case ValueRole:
        return meta.leafIndex >= 0 ? m_leaves[static_cast<std::size_t>(meta.leafIndex)].value : QVariant();
    case IsLastChildRole:
        return meta.isLastChild;
    case DepthRole:
        return meta.depth;
    case AncestorIsLastChildRole: {
        if (meta.depth <= 0) {
            static const QVariantList kEmptyFlags;
            return kEmptyFlags;
        }
        if (m_ancestorFlagsCache.empty()) {
            m_ancestorFlagsCache.resize(m_nodes.size());
        }
        QVariantList& cached = m_ancestorFlagsCache[static_cast<std::size_t>(nodeIdx)];
        if (cached.size() != meta.depth) {
            cached.resize(meta.depth);
            int32_t cur = nodeIdx;
            for (int32_t d = meta.depth - 1; d >= 0; --d) {
                const NodeMeta& n = m_nodes[static_cast<std::size_t>(cur)];
                cached[d] = n.isLastChild;
                cur = n.parentIndex;
            }
        }
        return cached;
    }
    case HasChildrenRole:
        return meta.childCount > 0;
    case Qt::DisplayRole:
        if (meta.kind == NodeKind::Leaf && meta.leafIndex >= 0) {
            const LeafPayload& leaf = m_leaves[static_cast<std::size_t>(meta.leafIndex)];
            return QStringLiteral("%1 %2 %3").arg(leaf.fieldWire, leaf.opWire, leaf.value.toString());
        }
        return kindWireString(static_cast<uint8_t>(meta.kind));
    default:
        return {};
    }
}

QHash<int, QByteArray> MatchExpressionTreeModel::roleNames() const
{
    static const QHash<int, QByteArray> kRoleNames = {
        {KindRole, QByteArrayLiteral("kind")},
        {FieldWireRole, QByteArrayLiteral("fieldWire")},
        {OpWireRole, QByteArrayLiteral("opWire")},
        {ValueRole, QByteArrayLiteral("value")},
        {IsLastChildRole, QByteArrayLiteral("isLastChild")},
        {DepthRole, QByteArrayLiteral("depth")},
        {AncestorIsLastChildRole, QByteArrayLiteral("ancestorIsLastChild")},
        {HasChildrenRole, QByteArrayLiteral("hasChildrenRow")},
        {Qt::DisplayRole, QByteArrayLiteral("display")},
    };
    return kRoleNames;
}

} // namespace PhosphorPlacementSettings
