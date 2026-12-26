#include "studio.h"

#include "capture.h"
#include "hotkeys.h"
#include "profile.h"
#include "recorder.h"

#include <algorithm>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QImageReader>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPainterPath>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QTimer>
#include <QWindow>
#include <utility>

namespace
{
class CaptureButton final : public QPushButton
{
public:
    CaptureButton ()
    {
        setCursor ( Qt::PointingHandCursor );
        setAccessibleName ( "开始截图 Ctrl+1" );
        setFixedHeight ( 152 );
        setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Fixed );
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        QPainterPath r;
        r.addRoundedRect ( rect (), 20, 20 );
        p.setClipPath ( r );
        QLinearGradient bg ( 0, 0, width (), height () );
        bg.setColorAt ( 0, QColor ( underMouse () ? "#085c62" : "#104856" ) );
        bg.setColorAt ( 1, QColor ( isDown () ? "#026355" : "#008e84" ) );
        p.fillPath ( r, bg );
        p.save ();
        p.translate ( width () - 96, 80 );
        p.rotate ( -14 );
        p.setPen ( QPen ( QColor ( 199, 255, 237, 42 ), 1.3 ) );
        for ( int i = 0; i < 12; ++i )
            p.drawRoundedRect (
                QRectF ( -59 - i * 9, -43 - i * 9, 118 + i * 18, 86 + i * 18 ),
                18 + i * 4,
                18 + i * 4
            );
        p.setBrush ( QColor ( 195, 255, 239, 34 ) );
        p.setPen ( QPen ( QColor ( "#76f9d4" ), 2.5 ) );
        p.drawRoundedRect ( QRectF ( -48, -32, 96, 64 ), 11, 11 );
        p.setBrush ( Qt::white );
        for ( int x : { -44, 44 } )
            for ( int y : { -29, 29 } )
                p.drawEllipse ( QPoint ( x, y ), 4, 4 );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( "#f9ffd2" ) );
        p.drawPolygon ( QPolygonF{ { 7, 5 }, { 20, 47 }, { 26, 32 }, { 40, 48 }, { 49, 40 }, { 33, 25 }, { 50, 21 } } );
        p.restore ();
        QFont f = font ();
        f.setPixelSize ( 25 );
        f.setBold ( true );
        p.setFont ( f );
        p.setPen ( Qt::white );
        p.drawText ( 24, 55, "开始截图" );
        f.setPixelSize ( 13 );
        f.setBold ( false );
        p.setFont ( f );
        p.setPen ( QColor ( "#c5f4eb" ) );
        p.drawText ( 25, 83, "框选区域，标注或提取文字" );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( 255, 255, 255, 40 ) );
        p.drawRoundedRect ( 24, 102, 75, 28, 8, 8 );
        p.setPen ( Qt::white );
        p.drawText ( QRect ( 24, 102, 75, 28 ), Qt::AlignCenter, "Ctrl + 1" );
    }
};
} // namespace
Studio::Studio ( bool withTray )
{
    setWindowTitle ( "AstraShot" );
    setObjectName ( "home" );
    setAcceptDrops ( true );
    resize ( 804, 600 );
    setMinimumSize ( 680, 460 );
    auto box = new QVBoxLayout ( this );
    box->setContentsMargins ( 26, 20, 26, 20 );
    box->setSpacing ( 14 );
    auto header = new QHBoxLayout;
    auto logo   = label ( "" );
    logo->setPixmap ( glyph ( Logo ).pixmap ( 36, 36 ) );
    header->addWidget ( logo );
    header->addWidget ( label ( "AstraShot", "title" ) );
    header->addStretch ();
    header->addWidget ( label (
        Capture::usesPortal ()           ? "Wayland · 系统授权"
        : qApp->platformName () == "xcb" ? "X11 · 当前屏幕"
                                         : "本地模式",
        "badge"
    ) );
    auto record = button (
        "录屏",
        Record,
        "",
        [ this ]
        {
            openRecorder ();
        }
    );
    record->setToolTip ( "短录屏  Ctrl+G" );
    record->setIcon ( glyph ( Record, "#d94b4f" ) );
    record->setFixedHeight ( 34 );
    record->setStyleSheet ( "padding:4px 11px;" );
    header->addWidget ( record );
    groupButton = button (
        "贴图分组",
        Palette,
        "",
        [ this ]
        {
            groupManager ();
        }
    );
    groupButton->setFixedHeight ( 34 );
    groupButton->setStyleSheet ( "padding:4px 10px;" );
    header->addWidget ( groupButton );
    updateGroup ();
    auto delay = actionButton (
        Timer,
        "延时截图",
        [ this ]
        {
            startCapture ( QSettings ().value ( "delay", 3 ).toInt () );
        }
    );
    header->addWidget ( delay );
    header->addWidget ( actionButton (
        Settings,
        "偏好设置",
        [ this ]
        {
            settings ();
        }
    ) );
    box->addLayout ( header );
    auto quick = new QHBoxLayout;
    quick->setSpacing ( 14 );
    auto mainButton = new CaptureButton;
    connect (
        mainButton,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            startCapture ();
        }
    );
    quick->addWidget ( mainButton, 5 );
    auto shortcuts = new QVBoxLayout;
    shortcuts->setSpacing ( 7 );
    auto add = [ & ] ( QString caption, Icon shape, auto fn )
    {
        auto b = button ( caption, shape, "", fn );
        b->setFixedHeight ( 46 );
        b->setStyleSheet ( "text-align:left;padding-left:17px;border-radius:13px;font-weight:600;" );
        shortcuts->addWidget ( b );
    };
    add (
        "  剪贴板贴图      Ctrl + 2",
        Pin,
        [ this ]
        {
            clipboardPin ();
        }
    );
    add (
        "  打开图片          Ctrl + O",
        Open,
        [ this ]
        {
            const auto paths = selectImages ( this, false );
            if ( !paths.isEmpty () )
                open ( paths.first () );
        }
    );
    add (
        "  拼接长图          Ctrl + L",
        Join,
        [ this ]
        {
            startLong ();
        }
    );
    quick->addLayout ( shortcuts, 3 );
    box->addLayout ( quick );
    auto heading = new QHBoxLayout;
    heading->addWidget ( label ( "最近截图", "section" ) );
    count = label ( "", "muted" );
    heading->addWidget ( count );
    heading->addStretch ();
    clear = actionButton (
        Trash,
        "清空本地历史",
        [ this ]
        {
            if ( QMessageBox::question ( this, "清空历史", "删除本地截图历史？另存的文件会保留。" )
                 == QMessageBox::Yes )
            {
                trimHistory ( 0 );
                refresh ();
            }
        }
    );
    heading->addWidget ( clear );
    box->addLayout ( heading );
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable ( true );
    list = new QWidget;
    list->setObjectName ( "home" );
    items = new QVBoxLayout ( list );
    items->setSpacing ( 8 );
    items->setContentsMargins ( 0, 0, 4, 0 );
    scroll->setWidget ( list );
    box->addWidget ( scroll, 1 );
    auto foot = new QHBoxLayout;
    foot->addWidget ( label ( "可拖入图片编辑    ·    截图时按 C 取色，按 Ctrl+T 贴图", "hint" ) );
    foot->addStretch ();
    foot->addWidget ( label ( "AstraShot  " + QCoreApplication::applicationVersion (), "hint" ) );
    box->addLayout ( foot );
    new QShortcut (
        QKeySequence ( "Ctrl+G" ),
        this,
        [ this ]
        {
            openRecorder ();
        }
    );
    new QShortcut (
        QKeySequence ( "Ctrl+1" ),
        this,
        [ this ]
        {
            startCapture ();
        }
    );
    new QShortcut (
        QKeySequence ( "Ctrl+2" ),
        this,
        [ this ]
        {
            clipboardPin ();
        }
    );
    auto pinAction = [ this ] ( const QString& keys, auto execute )
    {
        auto shortcut = new QShortcut ( QKeySequence ( keys ), this );
        shortcut->setContext ( Qt::ApplicationShortcut );
        connect (
            shortcut,
            &QShortcut::activated,
            this,
            [ this, execute ]
            {
                if ( isActiveWindow () || ( groupPanel && groupPanel->isActiveWindow () )
                     || qobject_cast<PinWindow*> ( qApp->activeWindow () ) )
                    execute ();
            }
        );
    };
    pinAction (
        "Ctrl+3",
        [ this ]
        {
            restorePin ();
        }
    );
    pinAction (
        "Ctrl+Shift+2",
        [ this ]
        {
            togglePins ();
        }
    );
    pinAction (
        "Alt+2",
        [ this ]
        {
            closeUnlocked ();
        }
    );
    new QShortcut (
        QKeySequence ( "Ctrl+L" ),
        this,
        [ this ]
        {
            startLong ();
        }
    );
    new QShortcut (
        QKeySequence ( "Ctrl+O" ),
        this,
        [ this ]
        {
            auto files = selectImages ( this, false );
            if ( !files.empty () )
                open ( files.first () );
        }
    );
    new QShortcut (
        QKeySequence ( "Ctrl+," ),
        this,
        [ this ]
        {
            settings ();
        }
    );
#ifdef Q_OS_LINUX
    if ( withTray )
    {
        globalKeys = new GlobalKeys ( this );
        connect (
            globalKeys,
            &GlobalKeys::activated,
            this,
            [ this ] ( const QString& command )
            {
                if ( !QApplication::activeModalWidget () )
                    invoke ( command );
            }
        );
        QTimer::singleShot ( 0, globalKeys, &GlobalKeys::restore );
    }
#endif
    if ( withTray && QSystemTrayIcon::isSystemTrayAvailable () )
        trayMenu ();
    refresh ();
}
void Studio::trayMenu ()
{
    tray = new QSystemTrayIcon ( glyph ( Logo ), this );
    tray->setToolTip ( "AstraShot" );
    rebuildMenu ();
    connect (
        tray,
        &QSystemTrayIcon::activated,
        this,
        [ this ] ( auto reason )
        {
            if ( reason == QSystemTrayIcon::Trigger )
                startCapture ();
            if ( reason == QSystemTrayIcon::MiddleClick )
                clipboardPin ();
        }
    );
    tray->show ();
}
void Studio::rebuildMenu ()
{
    if ( !tray )
        return;
    auto previous   = tray->contextMenu ();
    auto menu       = new QMenu ( this );
    auto showAction = [] ( const QString& action, bool fallback = false )
    {
        auto obj = PixProfile::values ().value ( "Action." + action + "#s.win" ).toObject ().value ( "v" ).toObject ();
        return obj.value ( "showOnTray" ).toBool ( fallback );
    };
    menu->addAction (
        glyph ( Focus ),
        "开始截图",
        [ this ]
        {
            startCapture ();
        }
    );
    if ( showAction ( "Custom screenshot", true ) )
        menu->addAction (
            glyph ( Timer ),
            "延时截图",
            [ this ]
            {
                startCapture ( QSettings ().value ( "delay", 3 ).toInt () );
            }
        );
    if ( showAction ( "Screenshot and copy" ) )
        menu->addAction (
            glyph ( Copy ),
            "截图并复制",
            [ this ]
            {
                startCapture ( 0, nullptr, true );
            }
        );
    if ( showAction ( "Pin", true ) )
        menu->addAction (
            glyph ( Pin ),
            "剪贴板贴图",
            [ this ]
            {
                clipboardPin ();
            }
        );
    groupMenu ( menu );
    if ( showAction ( "Restore last closed", true ) )
    {
        auto restore = menu->addAction (
            glyph ( Undo ),
            "恢复本组上次关闭的贴图",
            [ this ]
            {
                restorePin ();
            }
        );
        connect (
            menu,
            &QMenu::aboutToShow,
            this,
            [ this, restore ]
            {
                restore->setEnabled ( lastClosed () >= 0 );
            }
        );
    }
    auto toggle = menu->addAction (
        glyph ( Eye ),
        "显示本组贴图",
        [ this ]
        {
            togglePins ();
        }
    );
    connect (
        menu,
        &QMenu::aboutToShow,
        this,
        [ this, toggle ]
        {
            const auto active = currentPins ();
            toggle->setVisible ( !active.isEmpty () );
            toggle->setText (
                std::any_of (
                    active.cbegin (),
                    active.cend (),
                    [] ( auto w )
                    {
                        return !w->isVisible ();
                    }
                )
                    ? "显示本组贴图"
                    : "隐藏本组贴图"
            );
        }
    );
    if ( showAction ( "Close all pin window", true ) )
        menu->addAction (
            glyph ( Close ),
            "关闭本组未锁定的贴图",
            [ this ]
            {
                closeUnlocked ();
            }
        );
    menu->addAction (
        glyph ( Join ),
        "拼接长图",
        [ this ]
        {
            startLong ();
        }
    );
    auto stopScroll = menu->addAction (
        glyph ( Stop ),
        "停止自动拼接",
        [ this ]
        {
            if ( longWindow )
            {
                longWindow->finishScroll ();
                longWindow->showNormal ();
                longWindow->raise ();
            }
        }
    );
    stopScroll->setVisible ( false );
    connect (
        menu,
        &QMenu::aboutToShow,
        this,
        [ this, stopScroll ]
        {
            stopScroll->setVisible ( longWindow && longWindow->autoActive () );
        }
    );
    menu->addAction (
        glyph ( Record, "#d94b4f" ),
        "短录屏",
        [ this ]
        {
            openRecorder ();
        }
    );
    auto stop = menu->addAction (
        glyph ( Stop ),
        "停止录制",
        [ this ]
        {
            if ( recorder )
                recorder->stop ();
        }
    );
    stop->setVisible ( false );
    connect (
        menu,
        &QMenu::aboutToShow,
        this,
        [ this, stop ]
        {
            stop->setVisible ( recorder && recorder->isRecording () );
        }
    );
    menu->addSeparator ();
    menu->addAction (
        "最近截图",
        [ this ]
        {
            showHome ();
        }
    );
    menu->addAction (
        "偏好设置",
        [ this ]
        {
            showHome ();
            settings ();
        }
    );
    menu->addAction ( "退出", qApp, &QApplication::quit );
    tray->setContextMenu ( menu );
    if ( previous )
        previous->deleteLater ();
}
void Studio::showHome ()
{
    showNormal ();
    raise ();
    activateWindow ();
}
void Studio::closeEvent ( QCloseEvent* e )
{
    if ( tray && QSettings ().value ( "resident", true ).toBool () )
    {
        hide ();
        e->ignore ();
    }
    else
    {
        e->accept ();
        qApp->quit ();
    }
}
void Studio::invoke ( const QString& command )
{
    if ( command == "capture" )
        startCapture ();
    else if ( command == "record" )
        openRecorder ();
    else if ( command == "pin" )
        clipboardPin ();
    else if ( command == "stitch" )
        startLong ();
    else if ( command == "tray" && tray )
        return;
    else if ( command == "settings" )
    {
        showHome ();
        QTimer::singleShot (
            0,
            this,
            [ this ]
            {
                settings ();
            }
        );
    }
    else if ( QFileInfo ( command ).isAbsolute () )
        open ( command );
    else
        showHome ();
}
void Studio::open ( const QString& file )
{
    auto image = loadPicture ( file );
    if ( image.isNull () )
    {
        showHome ();
        QMessageBox::warning ( this, "无法打开图片", "图片无法读取或格式不受支持。" );
        return;
    }
    editor ( image, true );
}
void Studio::dragEnterEvent ( QDragEnterEvent* e )
{
    if ( e->mimeData ()->hasUrls () )
        e->acceptProposedAction ();
}
void Studio::dropEvent ( QDropEvent* e )
{
    auto urls = e->mimeData ()->urls ();
    if ( !urls.isEmpty () && urls.first ().isLocalFile () )
    {
        e->acceptProposedAction ();
        open ( urls.first ().toLocalFile () );
    }
}
void Studio::startCapture ( int seconds, LongWindow* join, bool copyOnSelect )
{
    if ( busy || active )
        return;
    if ( longWindow && longWindow->autoActive () )
    {
        startLong ();
        return;
    }
    if ( recorder )
    {
        openRecorder ();
        return;
    }
    busy               = true;
    const bool restore = isVisible ();
    hide ();
    if ( join )
        join->hide ();
    auto capture = new Capture ( this );
    connect (
        capture,
        &Capture::finished,
        this,
        [ this, capture, restore, copyOnSelect, join = QPointer<LongWindow> ( join ) ] ( QImage frame, QString error )
        {
            busy = false;
            capture->deleteLater ();
            if ( join )
            {
                if ( restore )
                    show ();
                join->show ();
                join->raise ();
                if ( !frame.isNull () )
                    join->captured ( frame );
            }
            else if ( !frame.isNull () )
            {
                if ( restore )
                    show ();
                editor ( frame, false, copyOnSelect );
            }
            else if ( restore || !tray || !error.isEmpty () )
                showHome ();
            if ( !error.isEmpty () )
                QMessageBox::warning ( join ? static_cast<QWidget*> ( join.data () ) : this, "截图未完成", error );
        }
    );
    QTimer::singleShot ( 220 + seconds * 1000, capture, &Capture::request );
}

void Studio::editor ( QImage image, bool selectAll, bool copyOnSelect )
{
    if ( image.isNull () || active )
        return;
    const bool restore = isVisible ();
    hide ();
    auto c          = new Canvas ( image, selectAll );
    active          = c;
    c->copyOnSelect = copyOnSelect;
    connect (
        c,
        &Canvas::requested,
        this,
        [ this, c, selectAll, archived = selectAll ] ( Output action ) mutable
        {
            if ( action == Output::Record )
            {
                openRecorder ( selectAll ? QRect () : c->area (), selectAll ? QSize () : c->sourceSize (), true );
                c->close ();
                return;
            }
            auto result = c->result ();
            if ( result.isNull () )
                return;
            if ( action == Output::Long )
            {
                startLong ( result, c->area (), c->sourceSize () );
                c->close ();
                return;
            }
            if ( !archived )
            {
                QString error;
                archived = PixProfile::autoSave ( result, error );
                if ( !archived )
                    QMessageBox::warning ( c, "自动保存失败", error );
            }
            if ( action == Output::OCR )
            {
                recognize ( result, c );
                return;
            }
            if ( action == Output::Formula )
            {
                recognizeFormula ( result, c );
                return;
            }
            if ( output ( c, action, result ) )
                c->close ();
        }
    );
    connect (
        c,
        &QObject::destroyed,
        this,
        [ this, restore ]
        {
            active = nullptr;
            if ( !recorder && !longWindow && ( restore || !tray ) )
                show ();
        }
    );
    if ( auto screen = QGuiApplication::screenAt ( QCursor::pos () ) )
        c->setScreen ( screen );
    c->showFullScreen ();
    c->activateWindow ();
}
void Studio::openRecorder ( QRect region, QSize original, bool fromCanvas )
{
    if ( recorder )
    {
        recorder->showNormal ();
        recorder->raise ();
        recorder->activateWindow ();
        return;
    }
    if ( busy || ( active && !fromCanvas ) )
        return;
    bool restore = isVisible () || fromCanvas || !tray;
    hide ();
    auto panel = new Recorder ( region, original );
    recorder   = panel;
    connect (
        panel,
        &Recorder::statusChanged,
        this,
        [ this ] ( const QString& text )
        {
            if ( tray )
                tray->setToolTip ( "AstraShot · " + text );
        }
    );
    connect (
        panel,
        &QObject::destroyed,
        this,
        [ this, restore ]
        {
            recorder = nullptr;
            if ( tray )
                tray->setToolTip ( "AstraShot" );
            if ( restore && !active )
                showHome ();
        }
    );
    connect ( qApp, &QCoreApplication::aboutToQuit, panel, &Recorder::reject );
    panel->show ();
    panel->raise ();
    panel->activateWindow ();
}
void Studio::startLong ( QImage first, QRect crop, QSize full )
{
    if ( longWindow )
    {
        longWindow->showNormal ();
        longWindow->raise ();
        longWindow->activateWindow ();
        return;
    }
    const bool restore = isVisible () || active || !tray;
    hide ();
    auto w     = new LongWindow ( first, crop, full );
    longWindow = w;
    connect (
        w,
        &LongWindow::scrollStatus,
        this,
        [ this ] ( const QString& status )
        {
            if ( tray )
                tray->setToolTip ( status.isEmpty () ? QString ( "AstraShot" ) : "AstraShot · " + status );
        }
    );
    connect (
        w,
        &LongWindow::captureNext,
        this,
        [ this, w ]
        {
            startCapture ( 3, w );
        }
    );
    connect (
        w,
        &LongWindow::edit,
        this,
        [ this, restore ] ( QImage frame )
        {
            if ( restore )
                show ();
            editor ( frame, true );
        }
    );
    connect (
        w,
        &LongWindow::action,
        this,
        [ this, w, archived = false ] ( Output a, const QImage& frame ) mutable
        {
            QString error;
            if ( !archived && !( archived = PixProfile::autoSave ( frame, error ) ) )
                QMessageBox::warning ( w, "自动保存失败", error );
            output ( w, a, frame );
        }
    );
    connect (
        w,
        &QObject::destroyed,
        this,
        [ this, restore ]
        {
            longWindow = nullptr;
            if ( tray )
                tray->setToolTip ( "AstraShot" );
            if ( restore && !active )
                show ();
        }
    );
    w->show ();
}
bool Studio::output ( QWidget* parent, Output action, QImage frame )
{
    if ( frame.isNull () )
        return false;
    switch ( action )
    {
    case Output::Save:
    case Output::QuickSave:
        if ( !saveAs ( parent, frame, action == Output::QuickSave ) )
            return false;
        break;
    case Output::Pin:
        pin ( frame );
        break;
    case Output::Copy:
        qApp->clipboard ()->setImage ( frame );
        break;
    case Output::OCR:
        recognize ( frame, parent );
        return true;
    case Output::Formula:
        recognizeFormula ( frame, parent );
        return true;
    default:
        return false;
    }
    if ( !remember ( frame ) )
        QMessageBox::warning ( parent, "历史记录", "操作已完成，但无法写入本地历史。" );
    refresh ();
    return true;
}

void Studio::restorePin ()
{
    const auto index = lastClosed ();
    if ( index < 0 )
        return;
    auto item     = recentlyClosed.takeAt ( index );
    auto restored = pin ( item.image, std::move ( item.words ), item.title );
    if ( restored )
        restored->restoreView ( item.view );
}
void Studio::togglePins ()
{
    const auto active = currentPins ();
    if ( active.isEmpty () )
        return;
    const bool reveal = std::any_of (
        active.cbegin (),
        active.cend (),
        [] ( auto w )
        {
            return !w->isVisible ();
        }
    );
    if ( !reveal && !tray && !isVisible () )
        showHome ();
    for ( auto w : active )
    {
        w->stopPassing ();
        w->setVisible ( reveal );
    }
    emit groupsChanged ();
}
void Studio::closeUnlocked ()
{
    const auto snapshot = currentPins ();
    for ( auto w : snapshot )
        if ( !w->isLocked () )
            w->close ();
}
PinWindow* Studio::pin ( QImage image, PinWords words, QString caption )
{
    if ( image.isNull () )
        return nullptr;
    auto w = new PinWindow ( image, std::move ( words ) );
    if ( !caption.isEmpty () )
        w->setCaption ( caption );
    const auto& g = groups[ group ];
    w->assignGroup ( group, g.name, g.color, g.locked );
    pins.append ( w );
    connect (
        w,
        &PinWindow::closing,
        this,
        [ this, w ] ( const QImage& frame )
        {
            recentlyClosed.append ( { w->groupId (), frame, w->textPositions (), w->caption (), w->view () } );
            qint64 bytes = 0;
            for ( const auto& item : std::as_const ( recentlyClosed ) )
                bytes += item.image.sizeInBytes ();
            while ( recentlyClosed.size () > 1 && ( recentlyClosed.size () > 24 || bytes > 128LL * 1024 * 1024 ) )
                bytes -= recentlyClosed.takeFirst ().image.sizeInBytes ();
            pins.removeAll ( w );
            emit groupsChanged ();
        }
    );
    connect (
        w,
        &PinWindow::groups,
        this,
        [ this, w ]
        {
            groupManager ( w );
        }
    );
    connect ( w, &PinWindow::restore, this, &Studio::restorePin );
    connect ( w, &PinWindow::statusChanged, this, &Studio::groupsChanged );
    connect (
        w,
        &PinWindow::cycle,
        this,
        [ this, w ] ( int direction )
        {
            const auto active = currentPins ();
            auto       index  = active.indexOf ( w );
            if ( index < 0 )
                return;
            for ( qsizetype step = 1; step < active.size (); ++step )
            {
                auto next = active.at ( ( index + direction * step + active.size () ) % active.size () );
                if ( next->isVisible () && !next->passesInput () )
                {
                    next->raise ();
                    next->activateWindow ();
                    break;
                }
            }
        }
    );
    connect (
        w,
        &PinWindow::isolate,
        this,
        [ this, w ]
        {
            const auto active        = currentPins ();
            const bool othersVisible = std::any_of (
                active.cbegin (),
                active.cend (),
                [ w ] ( auto p )
                {
                    return p != w && p->isVisible ();
                }
            );
            for ( auto p : active )
                if ( p != w )
                {
                    p->stopPassing ();
                    p->setVisible ( !othersVisible );
                }
            emit groupsChanged ();
        }
    );
    connect (
        w,
        &QObject::destroyed,
        this,
        [ this ]
        {
            if ( !tray && !active && !busy )
                show ();
        }
    );
    connect (
        w,
        &PinWindow::action,
        this,
        [ this, w ] ( Output action, QImage frame )
        {
            output ( w, action, frame );
        }
    );
    connect (
        w,
        &PinWindow::edit,
        this,
        [ this ] ( QImage frame )
        {
            editor ( frame, true );
        }
    );
    w->show ();
    emit groupsChanged ();
    return w;
}
void Studio::clipboardPin ()
{
    if ( pasteWindow )
    {
        pasteWindow->raise ();
        pasteWindow->activateWindow ();
        return;
    }
    if ( !qApp->platformName ().startsWith ( "wayland" ) || qApp->focusWindow () )
    {
        readClipboard ();
        return;
    }
    // The compositor offers the selection to the keyboard-focused client.
    // Wait for the enter event before asking Qt for any clipboard data.
    auto prompt = new QDialog ( this, Qt::Dialog | Qt::FramelessWindowHint );
    pasteWindow = prompt;
    prompt->setWindowTitle ( "AstraShot · 剪贴板贴图" );
    prompt->setAttribute ( Qt::WA_DeleteOnClose );
    auto row = new QHBoxLayout ( prompt );
    row->setContentsMargins ( 12, 10, 12, 10 );
    auto paste = button (
        "贴出剪贴板内容",
        Pin,
        "primary",
        [ this, prompt ]
        {
            if ( !prompt->isVisible () || prompt->property ( "reading" ).toBool () )
                return;
            prompt->setProperty ( "reading", true );
            readClipboard ();
            prompt->accept ();
        }
    );
    row->addWidget ( paste );
    row->addWidget ( actionButton (
        Close,
        "取消",
        [ prompt ]
        {
            prompt->reject ();
        }
    ) );
    connect (
        prompt,
        &QDialog::rejected,
        this,
        [ this ]
        {
            if ( !tray && pins.isEmpty () )
                showHome ();
        }
    );
    connect (
        qApp,
        &QGuiApplication::focusWindowChanged,
        prompt,
        [ paste, prompt ] ( QWindow* window )
        {
            if ( !window || window != prompt->windowHandle () )
                return;
            QTimer::singleShot (
                0,
                prompt,
                [ paste, prompt ]
                {
                    if ( prompt->isVisible () && prompt->isActiveWindow () )
                        paste->click ();
                }
            );
        }
    );
    prompt->show ();
    prompt->activateWindow ();
}
void Studio::readClipboard ()
{
    auto image = qApp->clipboard ()->image ();
    if ( image.isNull () )
    {
        const auto mime = qApp->clipboard ()->mimeData ();
        if ( mime && mime->hasUrls () )
        {
            const auto files = mime->urls ();
            if ( !files.isEmpty () && files.first ().isLocalFile () )
                image = loadPicture ( files.first ().toLocalFile () );
        }
    }
    PinWords words;
    if ( image.isNull () )
    {
        auto text = qApp->clipboard ()->text ();
        if ( text.trimmed ().isEmpty () )
        {
            showHome ();
            QMessageBox::information ( this, "剪贴板", "请先复制一张图片、一段文字或一个色值。" );
            return;
        }
        image = pinColorCard ( text, font (), &words );
        if ( image.isNull () )
            image = pinNote ( text, font (), &words );
        if ( image.isNull () )
        {
            showHome ();
            QMessageBox::information ( this, "文字过长", "请缩短需要贴出的文字。" );
            return;
        }
    }
    image.setDevicePixelRatio ( 1 );
    pin ( image, std::move ( words ) );
}

void Studio::refresh ()
{
    while ( auto item = items->takeAt ( 0 ) )
    {
        if ( auto w = item->widget () )
        {
            w->hide ();
            w->deleteLater ();
        }
        delete item;
    }
    auto files = historyFiles ();
    count->setText ( QString ( "  %1" ).arg ( files.size () ) );
    clear->setEnabled ( !files.isEmpty () );
    if ( files.isEmpty () )
    {
        auto card = new QFrame;
        card->setObjectName ( "card" );
        auto inner = new QVBoxLayout ( card );
        inner->addStretch ();
        auto art = label ( "" );
        art->setPixmap ( glyph ( History, "#17a18f" ).pixmap ( 38, 38 ) );
        inner->addWidget ( art, 0, Qt::AlignCenter );
        inner->addWidget ( label ( "还没有截图", "section" ), 0, Qt::AlignCenter );
        inner->addWidget (
            label (
                QSettings ().value ( "history", 20 ).toInt () > 0 ? "复制、保存或贴出的截图会显示在这里"
                                                                  : "已关闭本地历史，可在偏好设置中重新开启",
                "muted"
            ),
            0,
            Qt::AlignCenter
        );
        inner->addStretch ();
        items->addWidget ( card, 1 );
        return;
    }
    for ( const auto& file : files )
    {
        auto card = new QFrame;
        card->setObjectName ( "card" );
        auto row = new QHBoxLayout ( card );
        row->setContentsMargins ( 10, 9, 14, 9 );
        row->setSpacing ( 12 );
        QImageReader reader ( file );
        auto         size = reader.size ();
        reader.setScaledSize ( size.scaled ( 176, 106, Qt::KeepAspectRatio ) );
        auto thumb = new QPushButton;
        thumb->setIcon ( QPixmap::fromImage ( reader.read () ) );
        thumb->setIconSize ( QSize ( 88, 53 ) );
        thumb->setFixedSize ( 98, 59 );
        thumb->setCursor ( Qt::PointingHandCursor );
        thumb->setToolTip ( "打开标注" );
        thumb->setStyleSheet ( "border:none;background:#eaf0f3;border-radius:8px;padding:2px;" );
        connect (
            thumb,
            &QPushButton::clicked,
            this,
            [ this, file ]
            {
                open ( file );
            }
        );
        row->addWidget ( thumb );
        auto desc = new QVBoxLayout;
        desc->setSpacing ( 3 );
        desc->addWidget ( label ( QFileInfo ( file ).lastModified ().toString ( "MM 月 dd 日    HH:mm:ss" ) ) );
        desc->addWidget (
            label ( QString ( "%1 × %2 px    ·    PNG" ).arg ( size.width () ).arg ( size.height () ), "muted" )
        );
        row->addLayout ( desc, 1 );
        row->addWidget ( actionButton (
            Pen,
            "编辑",
            [ this, file ]
            {
                open ( file );
            }
        ) );
        row->addWidget ( actionButton (
            Scan,
            "提取文字",
            [ this, file ]
            {
                recognize ( loadPicture ( file ), this );
            }
        ) );
        row->addWidget ( actionButton (
            Pin,
            "贴图",
            [ this, file ]
            {
                auto i = loadPicture ( file );
                if ( !i.isNull () )
                    pin ( i );
            }
        ) );
        row->addWidget ( actionButton (
            Copy,
            "复制",
            [ file ]
            {
                qApp->clipboard ()->setImage ( loadPicture ( file ) );
            }
        ) );
        row->addWidget ( actionButton (
            Save,
            "另存为",
            [ this, file ]
            {
                saveAs ( this, loadPicture ( file ), false );
            }
        ) );
        row->addWidget ( actionButton (
            Trash,
            "从历史中移除",
            [ this, file ]
            {
                QFile::remove ( file );
                refresh ();
            }
        ) );
        items->addWidget ( card );
    }
    items->addStretch ();
}

void Studio::settings ()
{
    QSettings prefs;
    QDialog   dialog ( this );
    dialog.setWindowTitle ( "偏好设置" );
    dialog.resize ( 504, 440 );
    auto col = new QVBoxLayout ( &dialog );
    col->setContentsMargins ( 24, 22, 24, 22 );
    col->setSpacing ( 14 );
    col->addWidget ( label ( "偏好设置", "title" ) );
    auto form = new QFormLayout;
    form->setHorizontalSpacing ( 20 );
    form->setVerticalSpacing ( 12 );
    auto number = [ & ] ( QString title, QString key, int min, int max, int initial, QString unit )
    {
        auto box = new QSpinBox;
        box->setRange ( min, max );
        box->setSuffix ( unit );
        box->setValue ( prefs.value ( key, initial ).toInt () );
        form->addRow ( title, box );
        return box;
    };
    auto delay   = number ( "延时截图", "delay", 1, 30, 3, " 秒" );
    auto history = number ( "历史上限", "history", 0, 100, 20, " 张" );
    history->setSpecialValueText ( "不记录" );
    auto opacity = number ( "贴图不透明度", "opacity", 15, 100, 100, " %" );
    auto lang    = new QComboBox;
    lang->addItem ( "简体中文 + English", "chi_sim+eng" );
    lang->addItem ( "简体中文", "chi_sim" );
    lang->addItem ( "English", "eng" );
    lang->setCurrentIndex ( qMax ( 0, lang->findData ( prefs.value ( "language", "chi_sim+eng" ) ) ) );
    form->addRow ( "识别语言", lang );
    auto path   = new QHBoxLayout;
    auto folder = new QLineEdit (
        prefs.value ( "folder", QStandardPaths::writableLocation ( QStandardPaths::PicturesLocation ) ).toString ()
    );
    path->addWidget ( folder );
    path->addWidget ( actionButton (
        Open,
        "选择目录",
        [ & ]
        {
            auto dir = QFileDialog::getExistingDirectory ( &dialog, "快速保存目录", folder->text () );
            if ( !dir.isEmpty () )
                folder->setText ( dir );
        }
    ) );
    form->addRow ( "快速保存", path );
    col->addLayout ( form );
    auto lens = new QCheckBox ( "框选时显示像素放大镜" );
    lens->setChecked ( prefs.value ( "lens", true ).toBool () );
    auto resident = new QCheckBox ( "关闭主窗口后保留托盘" );
    resident->setChecked ( prefs.value ( "resident", true ).toBool () );
    resident->setEnabled ( tray != nullptr );
    col->addWidget ( lens );
    col->addWidget ( resident );
    auto portalOptions = new QCheckBox ( "截图前显示系统的屏幕和窗口选择器" );
    portalOptions->setChecked ( prefs.value ( "portalOptions", false ).toBool () );
    portalOptions->setVisible ( Capture::usesPortal () );
    col->addWidget ( portalOptions );
    auto hotkeyRow = new QHBoxLayout;
    hotkeyRow->addWidget ( label ( "Ctrl + Shift + S  快速保存", "muted" ) );
    hotkeyRow->addStretch ();
    if ( globalKeys )
        hotkeyRow->addWidget ( button (
            "全局快捷键",
            Settings,
            "",
            [ & ]
            {
                globalKeys->settings ( &dialog );
            }
        ) );
    col->addLayout ( hotkeyRow );
    auto profileLine = label (
        PixProfile::values ().isEmpty () ? "可从 PixPinConfig.json 迁移标注和保存偏好。"
        : PixProfile::values ().value ( "Save.AutoSave.enable" ).toBool ()
            ? "已导入 PixPin · 自动保存到图片目录下的 AstraShot/AutoSave"
            : "已导入 PixPin 标注和保存偏好",
        "muted"
    );
    profileLine->setWordWrap ( true );
    col->addWidget ( profileLine );
    auto buttons = new QHBoxLayout;
    buttons->addWidget ( button (
        "导入 PixPin",
        Open,
        "",
        [ & ]
        {
            auto path = QFileDialog::getOpenFileName ( &dialog, "导入 PixPin 配置", {}, "PixPin 配置 (*.json)" );
            if ( path.isEmpty () )
                return;
            QString error;
            if ( !PixProfile::importFile ( path, error ) )
            {
                QMessageBox::warning ( &dialog, "导入失败", error );
                return;
            }
            theme ();
            rebuildMenu ();
            profileLine->setText (
                PixProfile::values ().value ( "Save.AutoSave.enable" ).toBool ()
                    ? "已导入 PixPin · 自动保存到图片目录下的 AstraShot/AutoSave"
                    : "已导入 PixPin · 下次截图时生效"
            );
        }
    ) );
    buttons->addStretch ();
    buttons->addWidget ( button (
        "取消",
        Close,
        "",
        [ & ]
        {
            dialog.reject ();
        }
    ) );
    buttons->addWidget ( button (
        "保存设置",
        Check,
        "primary",
        [ & ]
        {
            if ( !QDir::isAbsolutePath ( folder->text () ) )
            {
                QMessageBox::warning ( &dialog, "无效目录", "请选择绝对路径。" );
                return;
            }
            int n = history->value ();
            if ( n > 0 && historyFiles ().size () > n
                 && QMessageBox::question ( &dialog, "减少历史上限", "将删除超出上限的较早记录，继续吗？" )
                        != QMessageBox::Yes )
                return;
            prefs.setValue ( "delay", delay->value () );
            prefs.setValue ( "history", n );
            prefs.setValue ( "opacity", opacity->value () );
            prefs.setValue ( "folder", folder->text () );
            prefs.setValue ( "language", lang->currentData () );
            prefs.setValue ( "lens", lens->isChecked () );
            prefs.setValue ( "resident", resident->isChecked () );
            prefs.setValue ( "portalOptions", portalOptions->isChecked () );
            if ( n > 0 )
                trimHistory ( n );
            dialog.accept ();
        }
    ) );
    col->addLayout ( buttons );
    if ( dialog.exec () == QDialog::Accepted )
        refresh ();
}
