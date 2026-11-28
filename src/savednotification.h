#pragma once

#include <QObject>
#include <QString>

class SavedNotification : public QObject {
    Q_OBJECT
public:
    void show(const QString& filePath);
    bool isActive() const { return !m_filePath.isEmpty(); }

signals:
    void dismissed();

private slots:
    void actionInvoked(uint id, const QString& action);
    void notificationClosed(uint id, uint reason);

private:
    void finish();

    QString m_filePath;
    uint m_id = 0;
};
