#include "accio/core/Category.h"

#include <QSet>
#include <QString>
#include <QTest>

using accio::core::Category;

class TstCategory : public QObject
{
    Q_OBJECT

private slots:
    void numericValuesAreStable();
    void idsAreUniqueAndNotEmpty();
};

void TstCategory::numericValuesAreStable()
{
    // These values are stored in the database (D47); a change here breaks existing indexes.
    QCOMPARE(static_cast<int>(Category::Folder), 0);
    QCOMPARE(static_cast<int>(Category::Image), 1);
    QCOMPARE(static_cast<int>(Category::Video), 2);
    QCOMPARE(static_cast<int>(Category::Audio), 3);
    QCOMPARE(static_cast<int>(Category::Document), 4);
    QCOMPARE(static_cast<int>(Category::Archive), 5);
    QCOMPARE(static_cast<int>(Category::Other), 6);
    QCOMPARE(accio::core::kCategoryCount, 7);
}

void TstCategory::idsAreUniqueAndNotEmpty()
{
    QSet<QString> ids;
    for (int i = 0; i < accio::core::kCategoryCount; ++i) {
        const auto id = accio::core::categoryId(static_cast<Category>(i));
        QVERIFY(!id.empty());
        ids.insert(QString::fromLatin1(id.data(), static_cast<qsizetype>(id.size())));
    }
    QCOMPARE(ids.size(), accio::core::kCategoryCount);
}

QTEST_APPLESS_MAIN(TstCategory)
#include "tst_category.moc"
