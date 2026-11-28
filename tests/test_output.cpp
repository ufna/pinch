#include <QtTest>

#include "i18n.h"
#include "output.h"
#include "settings.h"

#include <sys/stat.h>
#include <unistd.h>

namespace {
QByteArray readAll(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

void writeRaw(const QString& path, const QByteArray& data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

void makeSymlink(const QString& target, const QString& link)
{
    QCOMPARE(::symlink(QFile::encodeName(target).constData(), QFile::encodeName(link).constData()), 0);
}

QStringList leftovers(const QString& dir)
{
    return QDir(dir).entryList({QStringLiteral(".pinch-*")}, QDir::Files | QDir::Hidden);
}

const QDateTime kNow(QDate(2026, 9, 30), QTime(14, 5, 33));
}

class TestOutput : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { installTranslations(*QCoreApplication::instance(), QLocale(QStringLiteral("en_US"))); }
    void pngRoundTrip()
    {
        QImage image(20, 10, QImage::Format_RGB32);
        for (int y = 0; y < 10; ++y)
            for (int x = 0; x < 20; ++x)
                image.setPixel(x, y, qRgb(x * 10, y * 20, 7));
        const QByteArray png = encodePng(image);
        QVERIFY(png.startsWith("\x89PNG"));
        QCOMPARE(QImage::fromData(png, "PNG").convertToFormat(QImage::Format_RGB32), image);
    }

    void writesNewFileWithMode0600()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("a.png"));
        const WriteResult r = writeFileAtomic(path, "data", WriteMode::NoReplace);
        QCOMPARE(r.status, WriteResult::Ok);
        QCOMPARE(readAll(path), QByteArray("data"));
        struct stat st {};
        QCOMPARE(::stat(QFile::encodeName(path).constData(), &st), 0);
        QCOMPARE(int(st.st_mode & 0777), 0600);
        QVERIFY(leftovers(dir.path()).isEmpty());
    }

    void noReplaceKeepsExistingFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("a.png"));
        writeRaw(path, "old");
        const WriteResult r = writeFileAtomic(path, "new", WriteMode::NoReplace);
        QCOMPARE(r.status, WriteResult::Exists);
        QCOMPARE(readAll(path), QByteArray("old"));
        QVERIFY(leftovers(dir.path()).isEmpty());
    }

    void noReplaceDoesNotFollowDanglingSymlink()
    {
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("target"));
        const QString link = dir.filePath(QStringLiteral("a.png"));
        makeSymlink(target, link);
        const WriteResult r = writeFileAtomic(link, "new", WriteMode::NoReplace);
        QCOMPARE(r.status, WriteResult::Exists);
        QVERIFY(!QFile::exists(target));
        QVERIFY(QFileInfo(link).isSymLink());
        QVERIFY(leftovers(dir.path()).isEmpty());
    }

    void replaceSwapsSymlinkNotTarget()
    {
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("secret"));
        const QString link = dir.filePath(QStringLiteral("a.png"));
        writeRaw(target, "secret");
        makeSymlink(target, link);
        const WriteResult r = writeFileAtomic(link, "new", WriteMode::Replace);
        QCOMPARE(r.status, WriteResult::Ok);
        QVERIFY(!QFileInfo(link).isSymLink());
        QCOMPARE(readAll(link), QByteArray("new"));
        QCOMPARE(readAll(target), QByteArray("secret"));
    }

    void replaceOverwritesRegularFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("a.png"));
        writeRaw(path, "old");
        QCOMPARE(writeFileAtomic(path, "new", WriteMode::Replace).status, WriteResult::Ok);
        QCOMPARE(readAll(path), QByteArray("new"));
    }

    void missingDirectoryIsError()
    {
        QTemporaryDir dir;
        const WriteResult r = writeFileAtomic(dir.filePath(QStringLiteral("no/such/a.png")), "x", WriteMode::NoReplace);
        QCOMPARE(r.status, WriteResult::Error);
        QVERIFY(!r.error.isEmpty());
        QVERIFY2(r.error.contains(dir.filePath(QStringLiteral("no/such"))), qPrintable(r.error));
        // Текст берётся из таблицы: тест не зависит от языка системы. Ключ, не найденный в таблице, вернулся бы как есть.
        QVERIFY2(r.error != QLatin1String("error.save.create_temp"), qPrintable(r.error));
        QVERIFY2(r.error.startsWith(qtTrId("error.save.create_temp").section(QLatin1String("%1"), 0, 0)), qPrintable(r.error));
    }

    void quickSaveFileNames()
    {
        QCOMPARE(suggestedScreenshotName(defaultFilenameTemplate, {}, kNow),
                 QStringLiteral("Screenshot_20260930_140533.png"));
        QCOMPARE(suggestedScreenshotName(QStringLiteral("Capture_<yy>-<MM>-<dd>_<hh>-<mm>-<ss>.png"), {}, kNow),
                 QStringLiteral("Capture_26-09-30_02-05-33.png"));
        QVERIFY(isValidFilenameTemplate(defaultFilenameTemplate));
        QVERIFY(!isValidFilenameTemplate(QStringLiteral("../<yyyy>")));
        QVERIFY(!isValidFilenameTemplate(QStringLiteral("<title>")));
    }

    void quickSaveAvoidsCollision()
    {
        QTemporaryDir dir;
        writeRaw(dir.filePath(QStringLiteral("Screenshot_20260930_140533.png")), "old");
        QImage image(4, 4, QImage::Format_RGB32);
        image.fill(Qt::red);
        QString saved;
        const WriteResult r = quickSave(image, dir.path(), defaultFilenameTemplate, kNow, &saved);
        QCOMPARE(r.status, WriteResult::Ok);
        QCOMPARE(saved, dir.filePath(QStringLiteral("Screenshot_20260930_140533-1.png")));
        QCOMPARE(readAll(dir.filePath(QStringLiteral("Screenshot_20260930_140533.png"))), QByteArray("old"));
        QVERIFY(!QImage(saved).isNull());
    }

    void sequenceContinuesFromHighestMatchingNumber()
    {
        QTemporaryDir dir;
        writeRaw(dir.filePath(QStringLiteral("Shot_007.png")), "existing");
        writeRaw(dir.filePath(QStringLiteral("Other_099.png")), "unrelated");
        writeRaw(dir.filePath(QStringLiteral("Shot_099.jpg")), "different format");
        const QString pattern = QStringLiteral("Shot_<###>");
        QCOMPARE(suggestedScreenshotName(pattern, dir.path(), kNow), QStringLiteral("Shot_008.png"));

        QImage image(4, 4, QImage::Format_RGB32);
        image.fill(Qt::red);
        QString saved;
        QCOMPARE(quickSave(image, dir.path(), pattern, kNow, &saved).status, WriteResult::Ok);
        QCOMPARE(saved, dir.filePath(QStringLiteral("Shot_008.png")));
        QCOMPARE(suggestedScreenshotName(pattern, dir.path(), kNow), QStringLiteral("Shot_009.png"));
    }
};

QTEST_MAIN(TestOutput)
#include "test_output.moc"
