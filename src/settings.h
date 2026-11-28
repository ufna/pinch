#pragma once

#include <QColor>
#include <QString>

inline const QString defaultFilenameTemplate = QStringLiteral("Screenshot_<yyyy><MM><dd>_<HH><mm><ss>");

// Настройки между запусками: ~/.config/pinch/pinch.conf.
struct Settings {
    QColor color = QColor(0xE5, 0x39, 0x35);
    int thickness = 4;
    QString saveDirectory; // пустая строка означает системную папку снимков
    QString filenameTemplate = defaultFilenameTemplate;
    bool showTrayIcon = true;

    // Невалидные значения заменяются значениями по умолчанию, толщина прижимается к 1..40.
    static Settings load();
    static QString fileName();
    bool saveChanges(const Settings& previous) const;
};
