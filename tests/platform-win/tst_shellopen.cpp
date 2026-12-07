#include "accio/platform/ShellOpen.h"

// Private seam of the module; the test target has no include path to modules/platform-win/src.
#include "../../modules/platform-win/src/ShellOpen_p.h"

#include <windows.h>

#include <QFile>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

using accio::platform::OpenResult;
using accio::platform::detail::setShellBackend;
using accio::platform::detail::ShellBackend;

namespace {

// Fake shell: counts calls, remembers the path and answers with a chosen Win32 error code.
struct Fake {
    static inline int openCalls = 0;
    static inline int showCalls = 0;
    static inline std::filesystem::path lastPath;
    static inline std::uint32_t openError = 0;
    static inline std::uint32_t showError = 0;

    static std::uint32_t open(const std::filesystem::path &p)
    {
        ++openCalls;
        lastPath = p;
        return openError;
    }
    static std::uint32_t show(const std::filesystem::path &p)
    {
        ++showCalls;
        lastPath = p;
        return showError;
    }
    static void reset()
    {
        openCalls = 0;
        showCalls = 0;
        lastPath.clear();
        openError = 0;
        showError = 0;
    }
};

QString q(const std::filesystem::path &p)
{
    const std::wstring &s = p.native();
    return QString::fromWCharArray(s.data(), static_cast<qsizetype>(s.size()));
}

} // namespace

// None of these tests starts a real program or an Explorer window: the shell calls are always
// replaced by the fake, and the missing-file cases return before any shell call.
class TstShellOpen : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        Fake::reset();
        m_previous = setShellBackend(ShellBackend{&Fake::open, &Fake::show});
    }
    void cleanup() { setShellBackend(m_previous); }

    void missingFileIsNotFoundWithoutShellCall();
    void openOk();
    void openNoAssociation();
    void openOtherErrorFails();
    void openShellNotFoundMapsToNotFound();
    void showOk();
    void showFailure();

private:
    ShellBackend m_previous{};
};

void TstShellOpen::missingFileIsNotFoundWithoutShellCall()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const std::filesystem::path missing = (dir.path() + QStringLiteral("/no-such-file.txt")).toStdWString();

    QCOMPARE(accio::platform::openWithDefaultApp(missing), OpenResult::NotFound);
    QCOMPARE(accio::platform::showInFolder(missing), OpenResult::NotFound);
    QCOMPARE(Fake::openCalls, 0);
    QCOMPARE(Fake::showCalls, 0);
}

void TstShellOpen::openOk()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString name = dir.path() + QStringLiteral("/a.txt");
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();
    const std::filesystem::path path = name.toStdWString();

    QCOMPARE(accio::platform::openWithDefaultApp(path), OpenResult::Ok);
    QCOMPARE(Fake::openCalls, 1);
    QCOMPARE(Fake::showCalls, 0);
    QCOMPARE(q(Fake::lastPath), q(path));
}

void TstShellOpen::openNoAssociation()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString name = dir.path() + QStringLiteral("/a.unknownext");
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    Fake::openError = ERROR_NO_ASSOCIATION;
    QCOMPARE(accio::platform::openWithDefaultApp(name.toStdWString()), OpenResult::NoAssociation);
    QCOMPARE(Fake::openCalls, 1);
}

void TstShellOpen::openOtherErrorFails()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString name = dir.path() + QStringLiteral("/a.txt");
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    Fake::openError = ERROR_ACCESS_DENIED;
    QCOMPARE(accio::platform::openWithDefaultApp(name.toStdWString()), OpenResult::Failed);
    QCOMPARE(Fake::openCalls, 1);
}

void TstShellOpen::openShellNotFoundMapsToNotFound()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString name = dir.path() + QStringLiteral("/a.txt");
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    // The file existed at the check but the shell could not find it (deleted in between).
    Fake::openError = ERROR_FILE_NOT_FOUND;
    QCOMPARE(accio::platform::openWithDefaultApp(name.toStdWString()), OpenResult::NotFound);
    Fake::openError = ERROR_PATH_NOT_FOUND;
    QCOMPARE(accio::platform::openWithDefaultApp(name.toStdWString()), OpenResult::NotFound);
}

void TstShellOpen::showOk()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString name = dir.path() + QStringLiteral("/a.txt");
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();
    const std::filesystem::path path = name.toStdWString();

    QCOMPARE(accio::platform::showInFolder(path), OpenResult::Ok);
    QCOMPARE(Fake::showCalls, 1);
    QCOMPARE(Fake::openCalls, 0);
    QCOMPARE(q(Fake::lastPath), q(path));
}

void TstShellOpen::showFailure()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString name = dir.path() + QStringLiteral("/a.txt");
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();

    Fake::showError = ERROR_GEN_FAILURE;
    QCOMPARE(accio::platform::showInFolder(name.toStdWString()), OpenResult::Failed);
    QCOMPARE(Fake::showCalls, 1);
}

QTEST_APPLESS_MAIN(TstShellOpen)
#include "tst_shellopen.moc"
