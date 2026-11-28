#include "settings.h"
#include "output.h"

#include <QDir>
#include <QSettings>

namespace {
QSettings store()
{
    return QSettings(QStringLiteral("pinch"), QStringLiteral("pinch"));
}

// Принимает только «#rrggbb».
bool parseColor(const QString& text, QColor* color)
{
    if (text.size() != 7 || !text.startsWith(QLatin1Char('#')))
        return false;
    bool ok = false;
    const uint rgb = text.mid(1).toUInt(&ok, 16);
    if (!ok)
        return false;
    *color = QColor::fromRgb(QRgb(rgb | 0xff000000u));
    return true;
}
}

Settings Settings::load()
{
    Settings result;
    const QSettings s = store();
    QColor color;
    if (parseColor(s.value(QStringLiteral("color")).toString(), &color))
        result.color = color;
    bool ok = false;
    const int thickness = s.value(QStringLiteral("thickness")).toInt(&ok);
    if (ok)
        result.thickness = qBound(1, thickness, 40);
    const QString directory = s.value(QStringLiteral("saveDirectory")).toString();
    if (!directory.isEmpty() && QDir::isAbsolutePath(directory))
        result.saveDirectory = QDir::cleanPath(directory);
    const QString filenameTemplate = s.value(QStringLiteral("filenameTemplate")).toString().trimmed();
    if (isValidFilenameTemplate(filenameTemplate))
        result.filenameTemplate = filenameTemplate;
    result.showTrayIcon = s.value(QStringLiteral("showTrayIcon"), true).toBool();
    return result;
}

QString Settings::fileName()
{
    return store().fileName();
}

bool Settings::saveChanges(const Settings& previous) const
{
    if (color == previous.color && thickness == previous.thickness && saveDirectory == previous.saveDirectory
        && filenameTemplate == previous.filenameTemplate && showTrayIcon == previous.showTrayIcon)
        return true;

    // Трей и захват работают в разных процессах: записываем только изменённые ключи.
    QSettings s = store();
    if (color != previous.color)
        s.setValue(QStringLiteral("color"), color.name());
    if (thickness != previous.thickness)
        s.setValue(QStringLiteral("thickness"), thickness);
    if (saveDirectory != previous.saveDirectory)
        s.setValue(QStringLiteral("saveDirectory"), saveDirectory);
    if (filenameTemplate != previous.filenameTemplate)
        s.setValue(QStringLiteral("filenameTemplate"), filenameTemplate);
    if (showTrayIcon != previous.showTrayIcon)
        s.setValue(QStringLiteral("showTrayIcon"), showTrayIcon);
    s.sync();
    return s.status() == QSettings::NoError;
}
