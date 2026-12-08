#include "accio/ui/LicenseDocuments.h"

#include <QStringList>
#include <QTest>
#include <QtGlobal>

using accio::ui::LicenseDocuments;

class TstLicenseDocuments : public QObject
{
    Q_OBJECT

private slots:
    void qtVersionNotEmpty();
    void loadsAllBundledDocuments_data();
    void loadsAllBundledDocuments();
    void unknownKeysReturnEmpty();
};

void TstLicenseDocuments::qtVersionNotEmpty()
{
    LicenseDocuments docs;
    QVERIFY(!docs.qtVersion().isEmpty());
    QCOMPARE(docs.qtVersion(), QString::fromLatin1(qVersion()));
}

void TstLicenseDocuments::loadsAllBundledDocuments_data()
{
    QTest::addColumn<QString>("key");
    QTest::addColumn<QStringList>("expectedSubstrings");

    QTest::newRow("apache") << QStringLiteral("apache")
                            << QStringList{QStringLiteral("Apache License"),
                                           QStringLiteral("Version 2.0")};
    QTest::newRow("notice") << QStringLiteral("notice")
                            << QStringList{QStringLiteral("AccioDesk"),
                                           QStringLiteral("Qt 6"),
                                           QStringLiteral("Accio Inter"),
                                           QStringLiteral("Vazirmatn"),
                                           QStringLiteral("Phosphor Icons"),
                                           QStringLiteral("SQLite")};
    QTest::newRow("inter") << QStringLiteral("inter")
                           << QStringList{QStringLiteral("SIL OPEN FONT LICENSE"),
                                          QStringLiteral("Inter")};
    QTest::newRow("vazirmatn") << QStringLiteral("vazirmatn")
                               << QStringList{QStringLiteral("SIL OPEN FONT LICENSE"),
                                              QStringLiteral("Vazirmatn")};
    QTest::newRow("phosphor") << QStringLiteral("phosphor")
                              << QStringList{QStringLiteral("MIT License"),
                                             QStringLiteral("Phosphor")};
}

void TstLicenseDocuments::loadsAllBundledDocuments()
{
    QFETCH(QString, key);
    QFETCH(QStringList, expectedSubstrings);

    LicenseDocuments docs;
    const QString text = docs.textFor(key);
    QVERIFY(!text.isEmpty());
    QVERIFY(!text.contains(QLatin1Char('\r')));

    for (const QString &needle : expectedSubstrings)
        QVERIFY2(text.contains(needle), qPrintable(QStringLiteral("Missing: ") + needle));
}

void TstLicenseDocuments::unknownKeysReturnEmpty()
{
    LicenseDocuments docs;
    QVERIFY(docs.textFor(QString()).isEmpty());
    QVERIFY(docs.textFor(QStringLiteral("unknown")).isEmpty());
    QVERIFY(docs.textFor(QStringLiteral("../LICENSE")).isEmpty());
    QVERIFY(docs.textFor(QStringLiteral(":/licenses/LICENSE")).isEmpty());
}

QTEST_APPLESS_MAIN(TstLicenseDocuments)
#include "tst_licensedocuments.moc"
