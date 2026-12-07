// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The test isolation (cmake/PhosphorTestIsolation.cmake) gives each test a
// HOME of its own. QStandardPaths::setTestModeEnabled(true) ignores
// XDG_*_HOME and writes to $HOME/.qttest, so without that HOME a test in test
// mode writes into the user's real ~/.qttest.

#include <QDir>
#include <QStandardPaths>
#include <QTest>

#include <pwd.h>
#include <unistd.h>

class TestIsolatedHome : public QObject
{
    Q_OBJECT

private:
    // The home folder of the user from the password database, which the
    // environment does not change.
    static QString realHome()
    {
        const passwd* entry = getpwuid(getuid());
        if (!entry || !entry->pw_dir) {
            return QString();
        }
        return QDir(QString::fromLocal8Bit(entry->pw_dir)).canonicalPath();
    }

private Q_SLOTS:
    void homeIsNotTheRealHome()
    {
        const QString real = realHome();
        if (real.isEmpty()) {
            QSKIP("The password database has no home folder for this user");
        }
        const QString home = QDir(QDir::homePath()).canonicalPath();
        QVERIFY2(!home.isEmpty(), "HOME does not exist");
        QVERIFY2(home != real, qPrintable(QStringLiteral("HOME is the real home folder: ") + home));
    }

    void testModeWritesOutsideTheRealHome()
    {
        const QString real = realHome();
        if (real.isEmpty()) {
            QSKIP("The password database has no home folder for this user");
        }
        QStandardPaths::setTestModeEnabled(true);
        const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        QVERIFY2(!data.startsWith(real + QStringLiteral("/.qttest")),
                 qPrintable(QStringLiteral("The test mode writes to the real ~/.qttest: ") + data));
    }
};

QTEST_GUILESS_MAIN(TestIsolatedHome)
#include "test_isolated_home.moc"
