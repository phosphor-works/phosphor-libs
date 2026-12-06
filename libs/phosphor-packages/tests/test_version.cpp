// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPackages/Version.h>

#include <QTest>

using namespace PhosphorPackages;

namespace {
Version v(const char* text)
{
    return *Version::parse(QLatin1String(text));
}
} // namespace

class TestVersion : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void parsesVersionsAndTags()
    {
        QCOMPARE(v("1.2.3"), (Version{1, 2, 3}));
        QCOMPARE(Version::fromTag(QStringLiteral("v0.3.10")), std::optional<Version>(Version{0, 3, 10}));
        for (const char* bad : {"1.2", "01.2.3", "1.2.3-beta", "v1.2.3", "1.2.3.4", "", "1234567.0.0", " 1.2.3"})
            QVERIFY2(!Version::parse(QLatin1String(bad)), bad);
        QVERIFY(!Version::fromTag(QStringLiteral("1.2.3")));
        QVERIFY(v("0.10.0") > v("0.9.9"));
        QCOMPARE(v("2.0.1").tag(), QStringLiteral("v2.0.1"));
    }

    void rangesContain_data()
    {
        QTest::addColumn<QString>("range");
        QTest::addColumn<QString>("in");
        QTest::addColumn<QString>("out");
        QTest::newRow("any") << "*" << "0.0.0 9.9.9" << "";
        QTest::newRow("exact") << "1.2.3" << "1.2.3" << "1.2.4 1.2.2";
        QTest::newRow("equals") << "=1.2.3" << "1.2.3" << "1.3.0";
        QTest::newRow("partial") << "1.2" << "1.2.0 1.2.99" << "1.3.0 1.1.9";
        QTest::newRow("major") << "1" << "1.0.0 1.99.0" << "2.0.0 0.9.0";
        QTest::newRow("caret") << "^1.2.3" << "1.2.3 1.9.0" << "2.0.0 1.2.2";
        QTest::newRow("caret zero") << "^0.3" << "0.3.0 0.3.9" << "0.4.0 0.2.9";
        QTest::newRow("caret zero patch") << "^0.3.1" << "0.3.1 0.3.9" << "0.4.0 0.3.0";
        QTest::newRow("caret zero zero") << "^0.0.3" << "0.0.3" << "0.0.4 0.0.2";
        QTest::newRow("tilde") << "~1.2.3" << "1.2.3 1.2.9" << "1.3.0";
        QTest::newRow("tilde major") << "~1" << "1.0.0 1.5.0" << "2.0.0";
        QTest::newRow("bounds") << ">=1.2.3 <2.0.0" << "1.2.3 1.9.9" << "2.0.0 1.2.2";
        QTest::newRow("exclusive") << ">1.2.3 <=1.4" << "1.2.4 1.4.9" << "1.2.3 1.5.0";
        QTest::newRow("greater partial") << ">1.2" << "1.3.0" << "1.2.9";
        QTest::newRow("empty") << ">=2.0.0 <1.0.0" << "" << "1.5.0 2.0.0 0.5.0";
    }
    void rangesContain()
    {
        QFETCH(QString, range);
        QFETCH(QString, in);
        QFETCH(QString, out);
        QString error;
        const auto parsed = VersionRange::parse(range, &error);
        QVERIFY2(parsed, qPrintable(error));
        for (const QString& version : in.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            QVERIFY2(parsed->contains(*Version::parse(version)), qPrintable(version));
        for (const QString& version : out.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            QVERIFY2(!parsed->contains(*Version::parse(version)), qPrintable(version));
    }

    void refusesBadRanges()
    {
        for (const char* bad :
             {"", "^", "^x", "1.2.3.4", ">= 1.0.0", "* 1.0.0", "1.0.0 || 2.0.0", "~>1.0", "1 2 3 4 5", "^01.0.0"}) {
            QString error;
            QVERIFY2(!VersionRange::parse(QLatin1String(bad), &error), bad);
            QVERIFY(!error.isEmpty());
        }
    }

    void picksTheHighestContainedVersion()
    {
        const auto range = VersionRange::parse(QStringLiteral("^0.3"));
        QCOMPARE(range->highest({v("0.2.0"), v("0.3.1"), v("0.3.4"), v("0.4.0")}), std::optional<Version>(v("0.3.4")));
        QVERIFY(!range->highest({v("1.0.0")}));
    }
};

QTEST_GUILESS_MAIN(TestVersion)
#include "test_version.moc"
