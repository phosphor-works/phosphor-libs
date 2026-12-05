// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A module built into an app: phosphor_add_control_module_metadata(RESOURCE)
// puts the generated metadata, with its translations, into the app's
// resources, and ModuleMetadata::parse() reads it from there.

#include <PhosphorControl/ModuleMetadata.h>

#include <QFile>
#include <QJsonDocument>
#include <QTest>

using namespace PhosphorControl;

class TestBuiltinModule : public QObject
{
    Q_OBJECT

    static QJsonObject embedded()
    {
        QFile file(QStringLiteral(":/phosphor-control-test/modules/builtin.json"));
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        return QJsonDocument::fromJson(file.readAll()).object();
    }

private Q_SLOTS:
    /// The resource is the generated metadata: it parses with no problem,
    /// and has the rows of the extension.
    void resource_holdsTheGeneratedMetadata()
    {
        const QJsonObject json = embedded();
        QVERIFY(!json.isEmpty());
        QStringList errors;
        QStringList warnings;
        const ModuleMetadata metadata = ModuleMetadata::parse(json, QLocale(QLocale::English), &errors, &warnings);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n'))));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char('\n'))));
        QCOMPARE(metadata.id, QStringLiteral("builtin"));
        QCOMPARE(metadata.search.size(), 2);
        QCOMPARE(metadata.search.at(1).extension, QStringLiteral("panel"));
        QCOMPARE(metadata.search.at(1).anchor, QStringLiteral("pointer"));
    }

    /// The finished translations of the catalog are in the resource. The
    /// unfinished one is not, so its title stays English.
    void resource_holdsTheFinishedTranslations()
    {
        QStringList errors;
        const ModuleMetadata metadata = ModuleMetadata::parse(embedded(), QLocale(QLocale::German), &errors);
        QVERIFY(errors.isEmpty());
        QCOMPARE(metadata.name, QStringLiteral("Übersetzt"));
        QCOMPARE(metadata.pages.at(0).name, QStringLiteral("Übersetzt"));
        QCOMPARE(metadata.search.at(0).title, QStringLiteral("Geschwindigkeit"));
        QCOMPARE(metadata.search.at(0).keywords, QStringList{QStringLiteral("schnell")});
        QCOMPARE(metadata.search.at(1).title, QStringLiteral("Pointer speed"));
    }
};

QTEST_GUILESS_MAIN(TestBuiltinModule)
#include "test_builtin_module.moc"
