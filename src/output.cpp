#include "output.h"

#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QStandardPaths>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <unistd.h>

namespace {
QString sysText(int err)
{
    return QString::fromLocal8Bit(std::strerror(err));
}

bool writeAll(int fd, const QByteArray& data)
{
    const char* p = data.constData();
    qsizetype left = data.size();
    while (left > 0) {
        const ssize_t n = ::write(fd, p, static_cast<size_t>(left));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        p += n;
        left -= n;
    }
    return true;
}

const QRegularExpression sequenceToken(QStringLiteral("<(#+)>"));
const QRegularExpression dateToken(QStringLiteral("<(yyyy|yy|MM|dd|HH|hh|mm|ss)>"));

QString filenameStem(QString name)
{
    name = name.trimmed();
    if (name.endsWith(QLatin1String(".png"), Qt::CaseInsensitive))
        name.chop(4);
    return name;
}

QString datedStem(const QString& nameTemplate, const QDateTime& timestamp)
{
    QString stem = filenameStem(nameTemplate);
    auto matches = dateToken.globalMatch(stem);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const QString field = match.captured(1);
        const QString value = field == QLatin1String("hh")
            ? timestamp.toString(QStringLiteral("hhAP")).chopped(2)
            : timestamp.toString(field);
        stem.replace(match.captured(), value);
    }
    return stem;
}

// Нумерация начинается после наибольшего номера из файлов с тем же шаблоном.
quint64 nextFileNumber(const QString& stem, const QDir& dir)
{
    auto tokens = sequenceToken.globalMatch(stem);
    if (!tokens.hasNext())
        return 0;
    QString pattern = QRegularExpression::escape(stem);
    while (tokens.hasNext()) {
        const auto match = tokens.next();
        pattern.replace(QRegularExpression::escape(match.captured()),
                        QStringLiteral("(\\d{%1,})").arg(match.capturedLength(1)));
    }
    const QRegularExpression numbered(QStringLiteral("^%1\\.png$").arg(pattern));
    quint64 highest = 0;
    for (const QString& file : dir.entryList(QDir::Files | QDir::Hidden)) {
        const auto match = numbered.match(file);
        const quint64 number = match.captured(1).toULongLong();
        if (number <= std::numeric_limits<quint64>::max() - 100)
            highest = qMax(highest, number);
    }
    return highest + 1;
}

QString screenshotName(QString stem, quint64 number, int attempt)
{
    if (number != 0) {
        auto tokens = sequenceToken.globalMatch(stem);
        while (tokens.hasNext()) {
            const auto match = tokens.next();
            stem.replace(match.captured(), QString::number(number + attempt)
                             .rightJustified(match.capturedLength(1), QLatin1Char('0')));
        }
    } else if (attempt > 0) {
        stem += QLatin1Char('-') + QString::number(attempt);
    }
    return stem + QStringLiteral(".png");
}
}

QByteArray encodePng(const QImage& image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
        return {};
    return bytes;
}

WriteResult writeFileAtomic(const QString& path, const QByteArray& data, WriteMode mode)
{
    const QFileInfo info(path);
    const QByteArray target = QFile::encodeName(info.absoluteFilePath());
    QByteArray temp = QFile::encodeName(info.absolutePath() + QStringLiteral("/.pinch-XXXXXX"));

    // mkostemp создаёт файл с O_CREAT | O_EXCL и правами 0600.
    const int fd = ::mkostemp(temp.data(), O_CLOEXEC);
    if (fd < 0) {
        const int err = errno; // до построения сообщения: порядок вычисления аргументов не определён
        return {WriteResult::Error,
                qtTrId("error.save.create_temp")
                    .arg(info.absolutePath(), sysText(err))};
    }

    bool ok = writeAll(fd, data);
    int err = ok ? 0 : errno;
    if (ok && ::fsync(fd) != 0) {
        ok = false;
        err = errno;
    }
    if (::close(fd) != 0 && ok) {
        ok = false;
        err = errno;
    }
    if (!ok) {
        ::unlink(temp.constData());
        return {WriteResult::Error,
                qtTrId("error.save.write").arg(info.absoluteFilePath(), sysText(err))};
    }

    // Переименование подменяет запись в каталоге и не следует по симлинку на месте target.
    const int rc = mode == WriteMode::NoReplace
        ? ::renameat2(AT_FDCWD, temp.constData(), AT_FDCWD, target.constData(), RENAME_NOREPLACE)
        : ::rename(temp.constData(), target.constData());
    if (rc != 0) {
        err = errno;
        ::unlink(temp.constData());
        if (err == EEXIST)
            return {WriteResult::Exists, qtTrId("error.save.exists").arg(info.absoluteFilePath())};
        return {WriteResult::Error,
                qtTrId("error.save.rename").arg(info.absoluteFilePath(), sysText(err))};
    }
    return {WriteResult::Ok, {}};
}

bool isValidFilenameTemplate(const QString& nameTemplate)
{
    QString stem = filenameStem(nameTemplate);
    if (stem.trimmed().isEmpty() || stem.contains(QLatin1Char('/')) || stem.contains(QChar::Null))
        return false;
    stem.remove(dateToken).remove(sequenceToken);
    return !stem.contains(QLatin1Char('<')) && !stem.contains(QLatin1Char('>'));
}

QString suggestedScreenshotName(const QString& nameTemplate, const QString& dir, const QDateTime& timestamp)
{
    const QString stem = datedStem(nameTemplate, timestamp);
    const quint64 number = dir.isEmpty() ? 1 : nextFileNumber(stem, QDir(dir));
    return screenshotName(stem, number, 0);
}

WriteResult quickSave(const QImage& image, const QString& dir, const QString& nameTemplate,
                      const QDateTime& timestamp, QString* savedPath)
{
    const QByteArray png = encodePng(image);
    if (png.isEmpty())
        return {WriteResult::Error, qtTrId("error.save.encode")};
    const QDir directory(dir);
    const QString stem = datedStem(nameTemplate, timestamp);
    const quint64 number = nextFileNumber(stem, directory);
    for (int attempt = 0; attempt < 100; ++attempt) {
        const QString path = directory.filePath(screenshotName(stem, number, attempt));
        const WriteResult r = writeFileAtomic(path, png, WriteMode::NoReplace);
        if (r.status == WriteResult::Exists)
            continue;
        if (r.status == WriteResult::Ok && savedPath)
            *savedPath = path;
        return r;
    }
    return {WriteResult::Error, qtTrId("error.save.names_exhausted")};
}

QString screenshotsDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + QStringLiteral("/Screenshots");
}

void copyToClipboard(const QImage& image)
{
    QGuiApplication::clipboard()->setImage(image, QClipboard::Clipboard);
}
