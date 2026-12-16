// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementdbus_export.h"

#include <QDBusAbstractAdaptor>
#include <QJsonObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace PhosphorEngineRuntime {
class RuleService;
} // namespace PhosphorEngineRuntime

namespace PhosphorPlacementDBus {

/**
 * @brief The D-Bus binding of PhosphorEngineRuntime::RuleService: org.phosphor_works.Placement.Rules
 *
 * Every method, property and signal here is one the interface XML names, with
 * the signature it pins; each one's behavior is documented on the
 * PhosphorEngineRuntime::RuleService member of the same name. The binding forwards and relays
 * the service's signals.
 */
class PHOSPHORPLACEMENTDBUS_EXPORT RuleAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.phosphor_works.Placement.Rules")

public:
    /// @param service Not owned. A call that arrives after it is gone is answered empty.
    /// @param parent The object the adaptor is exported through
    RuleAdaptor(PhosphorEngineRuntime::RuleService* service, QObject* parent);
    ~RuleAdaptor() override;

public Q_SLOTS:
    QString getAllRules();
    bool setAllRules(const QString& rulesJson);
    bool addRule(const QString& ruleJson);
    bool updateRule(const QString& ruleJson);
    bool removeRule(const QString& ruleId);
    bool setRuleEnabled(const QString& ruleId, bool enabled);
    bool setRulePriority(const QString& ruleId, int priority);
    void resetManagedDefaults();
    void reloadRules();
    bool windowRulesHeldOnRenumber();

Q_SIGNALS:
    void rulesChanged(bool persisted);

private:
    QPointer<PhosphorEngineRuntime::RuleService> m_service;
};

} // namespace PhosphorPlacementDBus
