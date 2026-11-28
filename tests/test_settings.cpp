#include <QtTest>

#include "settings.h"

class TestSettings : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_dir.path());
    }

    void init()
    {
        raw().clear();
    }

    void defaultsWhenEmpty()
    {
        const Settings s = Settings::load();
        QCOMPARE(s.color, QColor(0xE5, 0x39, 0x35));
        QCOMPARE(s.thickness, 4);
        QVERIFY(s.saveDirectory.isEmpty());
        QCOMPARE(s.filenameTemplate, defaultFilenameTemplate);
        QVERIFY(s.showTrayIcon);
    }

    void roundTrip()
    {
        Settings s;
        s.color = QColor(0x1E, 0x88, 0xE5);
        s.thickness = 12;
        s.saveDirectory = m_dir.filePath(QStringLiteral("screenshots"));
        s.filenameTemplate = QStringLiteral("Shot_<###>");
        s.showTrayIcon = false;
        QVERIFY(s.saveChanges(Settings{}));
        const Settings loaded = Settings::load();
        QCOMPARE(loaded.color, QColor(0x1E, 0x88, 0xE5));
        QCOMPARE(loaded.thickness, 12);
        QCOMPARE(loaded.saveDirectory, s.saveDirectory);
        QCOMPARE(loaded.filenameTemplate, s.filenameTemplate);
        QVERIFY(!loaded.showTrayIcon);
        s.showTrayIcon = true;
        QVERIFY(s.saveChanges(loaded));
        QVERIFY(Settings::load().showTrayIcon);
    }

    void staleCapturePreservesTrayChanges()
    {
        const Settings previous = Settings::load();
        Settings tray = previous;
        tray.color = QColor(0x1E, 0x88, 0xE5);
        tray.saveDirectory = m_dir.filePath(QStringLiteral("screenshots"));
        tray.filenameTemplate = QStringLiteral("Shot_<###>");
        tray.showTrayIcon = false;
        QVERIFY(tray.saveChanges(previous));

        Settings capture = previous;
        capture.thickness = 12;
        QVERIFY(capture.saveChanges(previous));

        const Settings loaded = Settings::load();
        QCOMPARE(loaded.color, tray.color);
        QCOMPARE(loaded.thickness, capture.thickness);
        QCOMPARE(loaded.saveDirectory, tray.saveDirectory);
        QCOMPARE(loaded.filenameTemplate, tray.filenameTemplate);
        QVERIFY(!loaded.showTrayIcon);
    }

    void invalidValuesFallBack()
    {
        {
            QSettings r = raw();
            r.setValue(QStringLiteral("color"), QStringLiteral("not-a-color"));
            r.setValue(QStringLiteral("thickness"), 999);
            r.setValue(QStringLiteral("saveDirectory"), QStringLiteral("relative/path"));
        }
        Settings s = Settings::load();
        QCOMPARE(s.color, QColor(0xE5, 0x39, 0x35));
        QCOMPARE(s.thickness, 40);
        QVERIFY(s.saveDirectory.isEmpty());

        {
            QSettings r = raw();
            r.setValue(QStringLiteral("color"), QStringLiteral("#12345g"));
            r.setValue(QStringLiteral("thickness"), QStringLiteral("abc"));
        }
        s = Settings::load();
        QCOMPARE(s.color, QColor(0xE5, 0x39, 0x35));
        QCOMPARE(s.thickness, 4);

        raw().setValue(QStringLiteral("thickness"), 0);
        QCOMPARE(Settings::load().thickness, 1);
    }

private:
    static QSettings raw() { return QSettings(QStringLiteral("pinch"), QStringLiteral("pinch")); }
    QTemporaryDir m_dir;
};

QTEST_MAIN(TestSettings)
#include "test_settings.moc"
