#pragma once

#include <QObject>
#include <QString>

// Abstract folder picker so tests can inject a fake without D-Bus portals.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    virtual void pickDirectory(const QString &title, const QString &currentFolder) = 0;

signals:
    void directoryPicked(const QString &path);
    void cancelled();
    void failed(const QString &message);
};
