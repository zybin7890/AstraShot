#pragma once
#include "pin_window.h"
#include "platform_snap.h"

#include <memory>
#include <optional>
#include <QMenu>
#include <QPointer>
#include <QSystemTrayIcon>

class Recorder;
class GlobalKeys;
class Collage;
class QLockFile;
class SettingsCenter;
class HistoryGallery;

class Studio final : public QWidget
{
    Q_OBJECT
    Q_CLASSINFO ( "D-Bus Interface", "org.astra.AstraShot" )
public:
    explicit Studio ( bool withTray = true );
    void startPinSession ();
    void open ( const QString& file );
    void editor ( QImage image, bool selectAll, Output onSelect = Output::Edit );
    void startLong ( QImage first = {}, QRect crop = {}, QSize full = {} );
signals:
    void groupsChanged ();
public slots:
    void invoke ( const QString& command );

protected:
    bool eventFilter ( QObject*, QEvent* ) override;
    void closeEvent ( QCloseEvent* ) override;
    void dragEnterEvent ( QDragEnterEvent* ) override;
    void dropEvent ( QDropEvent* ) override;

private:
    GlobalKeys*              globalKeys = nullptr;
    QSystemTrayIcon*         tray       = nullptr;
    QPointer<Canvas>         active;
    PlatformSnapSnapshot     pendingSnap;
    QList<CropRecord>        recentCrops;
    QPointer<LongWindow>     longWindow;
    QPointer<Collage>        collage;
    bool                     captureForCollage = false;
    void                     openCollage ( const QImage& first = {} );
    QPointer<Recorder>       recorder;
    QPointer<QDialog>        pasteWindow;
    QPointer<SettingsCenter> settingsCenter;
    QPointer<HistoryGallery> historyGallery;
    void                     openSettings ( int page = 0 );
    void                     openHistoryGallery ();
    void                     openRecorder ( QRect region = {}, QSize original = {}, bool fromCanvas = false );
    QVBoxLayout*             items;
    QWidget*                 list;
    QLabel*                  count;
    QPushButton*             clear;
    bool                     busy = false;
    void startCapture ( int seconds = 0, LongWindow* join = nullptr, Output onSelect = Output::Edit );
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
    QMap<int, Group>           groups{ { 0, { "默认分组", QColor ( "#3b82f6" ) } } };
    int                        group = 0, nextGroup = 1;
    QList<Closed>              recentlyClosed;
    std::shared_ptr<QLockFile> pinSessionLock;
    struct PinSnapshot
    {
        QList<Closed> open, closed;
    };
    std::optional<PinSnapshot> exiting;
    void                       snapshotPins ();
    void                       savePinSession ();
    void                       trimClosedPins ();
    void                       pinPreferences ( QWidget* parent );
    QList<QPointer<PinWindow>> pins;
    QPointer<QDialog>          groupPanel;
    QPushButton*               groupButton = nullptr;
    QList<PinWindow*>          currentPins () const;
    int                        lastClosed () const;
    void                       chooseGroup ( int id );
    void                       updateGroup ();
    void                       groupManager ( PinWindow* selected = nullptr, bool moveToNew = false );
    void                       connectSelection ( PinWindow* pin );
    QList<PinWindow*>          selectedPinsFor ( PinWindow* pin ) const;
    QPointer<PinWindow>        lastPin;
    void                       exitPassing ();
    void                       groupMenu ( QMenu* menu );
    void                       restorePin ();
    void                       togglePins ();
    void                       closeUnlocked ();
    void                       rebuildMenu ();
    void                       refresh ();
    void                       settings ();
    void                       clipboardPin ();
    void                       readClipboard ( bool replacing = false );
    bool                       pinFiles ( const QStringList& paths, bool editSingle = false );
    bool                       tryAnimation ( const QString& file );
    bool                       showAnimation ( DynamicPin* movie );
    PinWindow*                 pin ( QImage image, PinWords words = {}, QString caption = {}, bool reveal = true );
    void                       showHome ();
    bool                       staysInTray () const;
    bool                       output ( QWidget* sender, Output action, QImage image );
    void                       trayMenu ();
};
