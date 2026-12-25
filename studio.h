#pragma once
#include "windows.h"
#include <QPointer>
#include <QSystemTrayIcon>
#include <QMenu>

class Recorder;
class GlobalKeys;

class Studio final : public QWidget {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.astra.AstraShot")
public:
    explicit Studio(bool withTray=true);
    void open(const QString &file);
    void editor(QImage image,bool selectAll,bool copyOnSelect=false);
    void startLong(QImage first={},QRect crop={},QSize full={});
public slots:
    void invoke(const QString &command);
protected:
    void closeEvent(QCloseEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
private:
    GlobalKeys *globalKeys=nullptr;
    QSystemTrayIcon *tray=nullptr;
    QPointer<Canvas> active;
    QPointer<LongWindow> longWindow;
    QPointer<Recorder> recorder;
    QPointer<QDialog> pasteWindow;
    void openRecorder(QRect region={},QSize original={},bool fromCanvas=false);
    QVBoxLayout *items;
    QWidget *list;
    QLabel *count;
    QPushButton *clear;
    bool busy=false;
    void startCapture(int seconds=0,LongWindow *join=nullptr,bool copyOnSelect=false);
    QImage lastPin;
    PinWords lastWords;
    QString lastTitle;
    QList<QPointer<PinWindow>> pins;
    void restorePin();
    void togglePins();
    void closeUnlocked();
    void rebuildMenu();
    void refresh();
    void settings();
    void clipboardPin();
    void readClipboard();
    void pin(QImage image,PinWords words={},QString caption={});
    void showHome();
    bool output(QWidget *sender,Output action,QImage image);
    void trayMenu();
};
