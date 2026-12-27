#pragma once
#include "windows.h"

#include <QMenu>
#include <QPointer>
#include <QSystemTrayIcon>

class Recorder;
class GlobalKeys;

class Studio final : public QWidget
{
    Q_OBJECT
    Q_CLASSINFO ( "D-Bus Interface", "org.astra.AstraShot" )
public:
    explicit Studio ( bool withTray = true );
    void open ( const QString& file );
    void editor ( QImage image, bool selectAll, bool copyOnSelect = false );
    void startLong ( QImage first = {}, QRect crop = {}, QSize full = {} );
signals:
    void groupsChanged ();
public slots:
    void invoke ( const QString& command );

protected:
    void closeEvent ( QCloseEvent* ) override;
    void dragEnterEvent ( QDragEnterEvent* ) override;
    void dropEvent ( QDropEvent* ) override;

private:
    GlobalKeys*          globalKeys = nullptr;
    QSystemTrayIcon*     tray       = nullptr;
    QPointer<Canvas>     active;
    QList<CropRecord>    recentCrops;
    QPointer<LongWindow> longWindow;
    QPointer<Recorder>   recorder;
    QPointer<QDialog>    pasteWindow;
    void                 openRecorder ( QRect region = {}, QSize original = {}, bool fromCanvas = false );
    QVBoxLayout*         items;
    QWidget*             list;
    QLabel*              count;
    QPushButton*         clear;
    bool                 busy = false;
    void                 startCapture ( int seconds = 0, LongWindow* join = nullptr, bool copyOnSelect = false );
    struct Group
    {
        QString name;
        QColor  color;
        bool    locked = false;
    };
    struct Closed
    {
        int      group;
        QImage   image;
        PinWords words;
        QString  title;
        PinView  view;
    };
    QMap<int, Group>           groups{ { 0, { "默认分组", QColor ( "#00877d" ) } } };
    int                        group = 0, nextGroup = 1;
    QList<Closed>              recentlyClosed;
    QList<QPointer<PinWindow>> pins;
    QPointer<QDialog>          groupPanel;
    QPushButton*               groupButton = nullptr;
    QList<PinWindow*>          currentPins () const;
    int                        lastClosed () const;
    void                       chooseGroup ( int id );
    void                       updateGroup ();
    void                       groupManager ( PinWindow* selected = nullptr );
    void                       exitPassing ();
    void                       groupMenu ( QMenu* menu );
    void                       restorePin ();
    void                       togglePins ();
    void                       closeUnlocked ();
    void                       rebuildMenu ();
    void                       refresh ();
    void                       settings ();
    void                       clipboardPin ();
    void                       readClipboard ();
    PinWindow*                 pin ( QImage image, PinWords words = {}, QString caption = {} );
    void                       showHome ();
    bool                       staysInTray () const;
    bool                       output ( QWidget* sender, Output action, QImage image );
    void                       trayMenu ();
};
