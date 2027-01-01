#include "studio.h"

#include "capture.h"
#include "collage.h"
#include "desktopcapture.h"
#include "dynamicpin.h"
#include "hotkeys.h"
#include "platform_snap.h"
#include "windowpin.h"
#ifdef Q_OS_WIN
#include "explorerfiles.h"
#endif
#include "history_gallery.h"
#include "profile.h"
#include "recorder.h"
#include "saveoptions.h"
#include "settings_center.h"
#include "shortcut_registry.h"
#include "theme.h"
#include "videoreplay.h"

#include <algorithm>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QImageReader>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVariantAnimation>
#include <QWindow>

Studio::Studio ( bool withTray )
{
    setWindowTitle ( "AstraShot" );
    setObjectName ( "home" );
    setAcceptDrops ( true );
    resize ( 852, 582 );
    setMinimumSize ( 680, 460 );
    auto box = new QVBoxLayout ( this );
    box->setContentsMargins ( 24, 20, 24, 16 );
    box->setSpacing ( 14 );
    auto header = new QHBoxLayout;
    header->setSpacing ( 10 );
    auto logo   = label ( "" );
    logo->setPixmap ( glyph ( Logo ).pixmap ( QSize ( 36, 36 ), devicePixelRatioF () ) );
    header->addWidget ( logo );
    header->addWidget ( label ( "AstraShot", "title" ) );
    header->addStretch ();
    auto record = button (
        "录屏",
        Record,
        "",
        [ this ]
        {
            openRecorder ();
        }
    );
    record->setToolTip ( "框选录屏  Ctrl+G" );
    record->setIcon ( glyph ( Record, Theme::tokens ().danger ) );
    record->setFixedHeight ( 34 );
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
    for ( auto* action : findChildren<QPushButton*> ( "icon" ) )
        action->setFocusPolicy ( Qt::StrongFocus );
    auto quick = new QHBoxLayout;
    quick->setSpacing ( 10 );
    auto add = [ quick ] ( Icon icon, QString name, QString key, auto fn, bool primary = false )
    {
        auto b = button ( name, icon, primary ? "primary" : "quickAction", fn );
        b->setAccessibleName ( name );
        b->setToolTip ( name + "  " + key );
        b->setFixedHeight ( 58 );
        b->setIconSize ( { 20, 20 } );
        b->setProperty ( "quick", true );
        if ( !primary )
            b->setIcon ( glyph ( icon, Theme::tokens ().accentInk ) );
        b->setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Fixed );
        auto binding = label ( key, "binding" );
        binding->setParent ( b );
        binding->setAttribute ( Qt::WA_TransparentForMouseEvents );
        auto layout = new QHBoxLayout ( b );
        // Allocate the title and keycap independently, even at minimum width.
        const int title = 12 + b->iconSize ().width () + 6 + b->fontMetrics ().horizontalAdvance ( name );
        const int keyWidth = binding->fontMetrics ().horizontalAdvance ( key ) + 12;
        b->setMinimumWidth ( title + 12 + keyWidth + 10 );
        layout->setContentsMargins ( title + 8, 0, 10, 0 );
        layout->addStretch ();
        layout->addWidget ( binding, 0, Qt::AlignVCenter );
        quick->addWidget ( b, 1 );
        return binding;
    };
    add (
        Focus,
        "截图",
        "Ctrl+1",
        [ this ]
        {
            startCapture ();
        },
        true
    );
    auto pinLabel = add (
        Pin,
        "贴图",
        "Ctrl+2",
        [ this ]
        {
            clipboardPin ();
        }
    );
    add (
        Open,
        "打开图片",
        "Ctrl+O",
        [ this ]
        {
            const auto paths = selectImages ( this, false );
            if ( !paths.isEmpty () )
                open ( paths.first () );
        }
    );
    add (
        Join,
        "长截图",
        "Ctrl+L",
        [ this ]
        {
            startLong ();
        }
    );
    box->addLayout ( quick );
    auto heading = new QHBoxLayout;
    heading->setSpacing ( 8 );
    heading->addWidget ( label ( "最近截图", "subheading" ) );
    count = label ( "", "shotCount" );
    heading->addWidget ( count, 0, Qt::AlignVCenter );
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
                recentCrops.clear ();
                refresh ();
            }
        }
    );
    auto gallery = button ( "浏览全部", History, "historyLink", [ this ] { openHistoryGallery (); } );
    gallery->setIcon ( glyph ( History, Theme::tokens ().accentInk ) );
    gallery->setToolTip ( "以缩略图浏览截图历史" );
    heading->addWidget ( gallery );
    clear->setFocusPolicy ( Qt::StrongFocus );
    heading->addWidget ( clear );
    box->addLayout ( heading );
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable ( true );
    scroll->viewport ()->setAutoFillBackground ( false );
    list = new QWidget;
    list->setObjectName ( "historyList" );

    items = new QVBoxLayout ( list );
    items->setSpacing ( 0 );
    items->setContentsMargins ( 6, 6, 6, 6 );
    scroll->setWidget ( list );
    list->setAutoFillBackground ( false );
    list->setAttribute ( Qt::WA_StyledBackground );
    box->addWidget ( scroll, 1 );
    auto foot = new QHBoxLayout;
    auto drop = label ( "" );
    drop->setPixmap ( Icons::pixmap ( Image, { 16, 16 }, devicePixelRatioF (), Theme::tokens ().textMuted ) );
    foot->setSpacing ( 7 );
    foot->addWidget ( drop );
    foot->addWidget ( label ( "拖入图片即可标注", "hint" ) );
    foot->addStretch ();
    const QString platform = qApp->platformName () == "windows" ? "Windows"
                           : Capture::usesPortal ()             ? "Wayland"
                           : qApp->platformName () == "xcb"     ? "X11"
                                                                : "";
    if ( !platform.isEmpty () )
        foot->addWidget ( label ( platform, "hint" ) );
    if ( !QCoreApplication::applicationVersion ().isEmpty () )
        foot->addWidget ( label ( QCoreApplication::applicationVersion (), "hint" ) );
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
    auto pinKey = new QShortcut (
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
        return shortcut;
    };
    auto restoreKey = pinAction (
        "Ctrl+3",
        [ this ]
        {
            restorePin ();
        }
    );
    auto toggleKey = pinAction (
        "Ctrl+Shift+2",
        [ this ]
        {
            togglePins ();
        }
    );
    auto closeKey = pinAction (
        "Alt+2",
        [ this ]
        {
            closeUnlocked ();
        }
    );
    // A PixPin action cleared by the user must also stay unbound while
    // the home window or a pin is focused, including after a live import.
    auto updatePinKeys = [ pinKey, pinLabel, restoreKey, toggleKey, closeKey ]
    {
        const bool pinEnabled = !PixProfile::clearedShortcut ( "Pin" );
        pinKey->setEnabled ( pinEnabled );
        pinLabel->setVisible ( pinEnabled );
        pinLabel->parentWidget ()->setToolTip ( pinEnabled ? "贴图  Ctrl+2" : "贴图" );
        restoreKey->setEnabled ( !PixProfile::clearedShortcut ( "Restore last closed" ) );
        closeKey->setEnabled ( !PixProfile::clearedShortcut ( "Close all pin window" ) );
        toggleKey->setEnabled ( !QSettings ().value ( "keys/toggle", "Ctrl+Shift+2" ).toString ().isEmpty () );
    };
    updatePinKeys ();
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
#if defined( Q_OS_LINUX ) || defined( Q_OS_WIN )
    if ( withTray )
    {
        globalKeys = new GlobalKeys ( this );
        connect ( globalKeys, &GlobalKeys::changed, this, updatePinKeys );
        connect ( globalKeys, &GlobalKeys::changed, this, &Studio::rebuildMenu, Qt::QueuedConnection );
#ifdef Q_OS_WIN
        auto* issue = new QPushButton;
        issue->setObjectName ( "shortcutConflict" );
        issue->setFlat ( true );
        issue->setCursor ( Qt::PointingHandCursor );
        issue->hide ();
        foot->insertWidget ( 1, issue );
        connect (
            globalKeys,
            &GlobalKeys::changed,
            this,
            [ this, issue ]
            {
                const auto message = globalKeys->registrationIssue ();
                issue->setText ( message.section ( QChar ( 0xff0c ), 0, 0 ) + "  ·  快捷键设置" );
                issue->setToolTip ( message );
                issue->setVisible ( !message.isEmpty () );
            }
        );
        connect (
            issue,
            &QPushButton::clicked,
            this,
            [ this ]
            {
                globalKeys->settings ( this );
            }
        );
#endif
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
                invoke ( "activate" );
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
    auto showAction = [] ( const QString& id, const QString& action, bool fallback = false )
    {
#ifdef Q_OS_WIN
        return GlobalKeys::showOnTray ( id, fallback );
#else
        auto obj = PixProfile::values ().value ( "Action." + action + "#s.win" ).toObject ().value ( "v" ).toObject ();
        return obj.value ( "showOnTray" ).toBool ( fallback );
#endif
    };
    if ( showAction ( "capture", {}, true ) )
    {
#ifdef Q_OS_WIN
        const auto hk = ShortcutRegistry::globalKey ( "capture" );
#endif
        menu->addAction (
            glyph ( Focus ),
#ifdef Q_OS_WIN
            hk.isEmpty () ? "开始截图" : "开始截图\t" + hk,
#else
            globalKeys->trayText ( "capture" ),
#endif
            [ this ]
            {
                startCapture ();
            }
        );
    }
    if ( showAction ( "delay", "Custom screenshot", true ) )
        menu->addAction (
            glyph ( Timer ),
            "延时截图",
            [ this ]
            {
                startCapture ( QSettings ().value ( "delay", 3 ).toInt () );
            }
        );
    if ( showAction ( "copy", "Screenshot and copy" ) )
        menu->addAction (
            glyph ( Copy ),
            "截图并复制",
            [ this ]
            {
                startCapture ( 0, nullptr, Output::Copy );
            }
        );
    if ( showAction ( "pin", "Pin", true ) )
        menu->addAction (
            glyph ( Pin ),
#ifdef Q_OS_WIN
            "剪贴板贴图",
#else
            globalKeys->trayText ( "pin" ),
#endif
            [ this ]
            {
                clipboardPin ();
            }
        );
#ifdef Q_OS_WIN
    if ( showAction ( "pinSelected", "Pin selected file" ) )
        menu->addAction (
            glyph ( Open ),
            "贴图选中文件",
            [ this ]
            {
                invoke ( "pinSelected" );
            }
        );
#endif
    if ( showAction ( "switchGroup", "Switch pin group", true ) )
        groupMenu ( menu );
    if ( showAction ( "restore", "Restore last closed", true ) )
    {
        auto restore = menu->addAction (
            glyph ( Undo ),
            "恢复上次关闭的贴图",
            [ this ]
            {
                invoke ( "restore" );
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
    const bool showToggle = showAction ( "toggle", {}, true );
    auto       toggle     = menu->addAction (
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
        [ this, toggle, showToggle ]
        {
            const auto active = currentPins ();
            toggle->setVisible ( showToggle && !active.isEmpty () );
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
    if ( showAction ( "closePins", "Close all pin window", true ) )
        menu->addAction (
            glyph ( Close ),
            PixProfile::values ().isEmpty () ? "关闭本组未锁定的贴图" : "关闭本组所有贴图",
            [ this ]
            {
                invoke ( "closePins" );
            }
        );
    if ( showAction ( "toggleOthers", {} ) )
        menu->addAction (
            glyph ( Eye ),
            "隐藏或显示其他贴图",
            [ this ]
            {
                invoke ( "toggleOthers" );
            }
        );
    if ( showAction ( "toggleThrough", {} ) )
        menu->addAction (
            glyph ( Select ),
            "开关鼠标穿透",
            [ this ]
            {
                invoke ( "toggleThrough" );
            }
        );
#ifdef Q_OS_WIN
    if ( globalKeys && ( globalKeys->othersDisabled () || showAction ( "disableOthers", {} ) ) )
        menu->addAction (
            glyph ( Pause ),
            globalKeys->othersDisabled () ? "恢复其他快捷键" : "禁用其他快捷键",
            [ this ]
            {
                invoke ( "disableOthers" );
            }
        );
#endif
    menu->addAction (
        glyph ( Join ),
#ifdef Q_OS_WIN
        "长截图",
#else
        globalKeys->trayText ( "stitch" ),
#endif
        [ this ]
        {
            startLong ();
        }
    );
    menu->addAction (
        glyph ( Open ),
        "从图片拼接…",
        [ this ]
        {
            if ( longWindow )
                return startLong ();
            const auto paths = selectImages ( this, true, false );
            for ( const auto& path : paths )
            {
                const auto image = loadPicture ( path );
                if ( image.isNull () )
                    continue;
                if ( longWindow )
                    longWindow->append ( image );
                else
                    startLong ( image );
            }
        }
    );
    if ( showAction ( "collage", {}, true ) )
        menu->addAction (
            glyph ( RegionsSelect ),
            "打开拼图窗口",
            [ this ]
            {
                openCollage ();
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
#ifdef Q_OS_WIN
        "录屏",
#else
        globalKeys->trayText ( "record" ),
#endif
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
    menu->addAction (
        glyph ( Open ),
        "打开本地录屏…",
        [ this ]
        {
            VideoReplay::openLocal ( this, PixProfile::values () );
        }
    );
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
        glyph ( History ),
        "截图历史",
        [ this ]
        {
            openHistoryGallery ();
        }
    );
    menu->addAction (
        glyph ( Settings ),
        "配置",
        [ this ]
        {
            settings ();
        }
    );
    menu->addAction ( glyph ( Close ), "退出", qApp, &QApplication::quit );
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
bool Studio::staysInTray () const
{
    return tray && QSettings ().value ( "resident", true ).toBool ();
}
void Studio::closeEvent ( QCloseEvent* e )
{
    if ( staysInTray () )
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
namespace
{
class GroupSwitcher final : public QWidget
{
public:
    struct Row
    {
        int     id;
        QColor  color;
        QString name;
        int     open = 0, total = 0;
    };
    QList<Row>        rows;
    int               currentGroup = 0, candidate = 0;
    QVariantAnimation countdown;

    explicit GroupSwitcher ( Studio* parent )
        : QWidget (
              parent,
              Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus
                  | Qt::WindowTransparentForInput
          )
    {
        setObjectName ( "pinGroupSwitcher" );
        setAttribute ( Qt::WA_ShowWithoutActivating );
        setAttribute ( Qt::WA_TranslucentBackground );
        setAttribute ( Qt::WA_DeleteOnClose );
        countdown.setDuration ( 1000 );
        countdown.setStartValue ( 1.0 );
        countdown.setEndValue ( 0.0 );
        connect (
            &countdown,
            &QVariantAnimation::valueChanged,
            this,
            [ this ]
            {
                update ();
            }
        );
    }
    void advance ( QMap<int, Row> options )
    {
        auto next = options.upperBound ( candidate );
        if ( next == options.end () )
            next = options.begin ();
        candidate           = next.key ();
        rows                = options.values ();
        auto        display = QGuiApplication::screenAt ( QCursor::pos () );
        const QRect area    = ( display ? display : screen () )->availableGeometry ();
        resize ( qMin ( 302, area.width () ), 54 + 43 * qMin ( 7, int ( rows.size () ) ) );
        move ( area.center () - rect ().center () );
        setAccessibleName ( "切换贴图组 · " + next->name );
        countdown.stop ();
        countdown.start ();
        show ();
        update ();
    }

private:
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        const auto pal    = palette ();
        const auto bg     = pal.base ().color ();
        const auto ink    = pal.text ().color ();
        const auto accent = pal.highlight ().color ();
        p.setPen ( bg.lightness () < 128 ? QColor ( "#4a525e" ) : QColor ( "#cbd9dd" ) );
        p.setBrush ( bg );
        p.drawRoundedRect ( rect ().adjusted ( 1, 1, -1, -1 ), 14, 14 );
        p.setPen ( ink );
        p.drawText ( 14, 6, width () - 28, 30, Qt::AlignCenter, "切换贴图组" );
        const int  n       = qMin ( 7, int ( rows.size () ) );
        const auto current = std::find_if (
            rows.cbegin (),
            rows.cend (),
            [ this ] ( const Row& r )
            {
                return r.id == candidate;
            }
        );
        const int start = qBound ( 0, int ( current - rows.cbegin () ) - n / 2, int ( rows.size () ) - n );
        for ( int i = 0; i < n; ++i )
        {
            const auto& row = rows.at ( start + i );
            const QRect box ( 10, 39 + 43 * i, width () - 20, 39 );
            const bool  selected = row.id == candidate;
            p.setPen ( Qt::NoPen );
            if ( selected )
            {
                p.setBrush ( accent );
                p.drawRoundedRect ( box, 9, 9 );
            }
            const auto color = selected ? pal.highlightedText ().color () : ink;
            if ( row.id == currentGroup )
                glyph ( Check, color ).paint ( &p, box.left () + 9, box.center ().y () - 9, 18, 18 );
            else
            {
                p.setBrush ( selected ? color : row.color );
                p.drawEllipse ( box.left () + 13, box.center ().y () - 4, 9, 9 );
            }
            p.setPen ( color );
            const auto count     = QString ( "%1 / %2" ).arg ( row.open ).arg ( row.total );
            const auto text      = box.adjusted ( 33, 0, -13, 0 );
            const int  available = qMax ( 0, text.width () - fontMetrics ().horizontalAdvance ( count ) - 12 );
            p.drawText (
                text,
                Qt::AlignVCenter | Qt::AlignLeft,
                fontMetrics ().elidedText ( row.name, Qt::ElideRight, available )
            );
            p.drawText ( text, Qt::AlignVCenter | Qt::AlignRight, count );
        }
        p.setPen ( QPen ( accent, 3, Qt::SolidLine, Qt::RoundCap ) );
        p.drawLine (
            16,
            height () - 8,
            16 + qRound ( ( width () - 32 ) * countdown.currentValue ().toReal () ),
            height () - 8
        );
    }
};
} // namespace

void Studio::invoke ( const QString& command )
{
    if ( command == "capture" )
        startCapture ();
    else if ( command == "record" )
        openRecorder ();
    else if ( command == "pin" )
        clipboardPin ();
    else if ( command == "toggle" )
        togglePins ();
    else if ( command == "restore" )
        restorePin ();
    else if ( command == "closePins" )
        closeUnlocked ();
    else if ( command == "switchGroup" )
    {
        if ( !PixProfile::values ().isEmpty () )
        {
            auto overlay = static_cast<GroupSwitcher*> ( findChild<QWidget*> ( "pinGroupSwitcher" ) );
            if ( !overlay )
            {
                overlay               = new GroupSwitcher ( this );
                overlay->currentGroup = overlay->candidate = group;
                connect (
                    &overlay->countdown,
                    &QVariantAnimation::finished,
                    overlay,
                    [ this, overlay, from = group ]
                    {
                        const int target = overlay->candidate;
                        overlay->setObjectName ( QString () );
                        overlay->close ();
                        if ( group == from && !QApplication::activeModalWidget () )
                            chooseGroup ( target );
                    }
                );
            }
            QMap<int, GroupSwitcher::Row> choices;
            for ( auto i = groups.cbegin (); i != groups.cend (); ++i )
                choices.insert ( i.key (), { i.key (), i->color, i->name } );
            for ( auto w : std::as_const ( pins ) )
                if ( w )
                {
                    auto& item = choices[ w->groupId () ];
                    ++item.open;
                    ++item.total;
                }
            for ( const auto& old : std::as_const ( recentlyClosed ) )
                ++choices[ old.group ].total;
            overlay->advance ( std::move ( choices ) );
        }
        else if ( groups.size () < 2 )
            groupManager ();
        else
        {
            auto next = groups.upperBound ( group );
            chooseGroup ( next == groups.end () ? groups.firstKey () : next.key () );
        }
    }
    else if ( command == "toggleThrough" )
    {
        // A click-through pin is transparent to widgetAt(). Check its
        // geometry first, so the same shortcut can restore mouse input.
        const auto here = QCursor::pos ();
        const auto list = currentPins ();
        for ( auto w : list )
            if ( w->isVisible () && w->passesInput () && w->rect ().contains ( w->mapFromGlobal ( here ) ) )
                return w->stopPassing ();
        if ( auto target = QApplication::widgetAt ( here ) )
            if ( auto pin = qobject_cast<PinWindow*> ( target->window () ); pin && list.contains ( pin ) )
                return pin->togglePassing ();
        exitPassing ();
    }
    else if ( command == "toggleOthers" )
    {
        auto item = qobject_cast<PinWindow*> ( qApp->activeWindow () );
        if ( !item || !pins.contains ( item ) )
            item = lastPin;
        const auto list = currentPins ();
        if ( !item || !item->isVisible () || item->groupId () != group )
        {
            item = nullptr;
            for ( auto p : list )
                if ( p->isVisible () )
                    item = p;
        }
        if ( !item )
            return;
        emit item->isolate ();
    }
#ifdef Q_OS_WIN
    else if ( command == "disableOthers" )
    {
        if ( globalKeys )
            globalKeys->setOthersDisabled ( !globalKeys->othersDisabled () );
    }
    else if ( command == "pinSelected" )
        pinFiles ( selectedExplorerFiles () );
#endif
    else if ( command == "delay" )
        startCapture ( QSettings ().value ( "delay", 3 ).toInt () );
    else if ( command == "copy" )
        startCapture ( 0, nullptr, Output::Copy );
    else if ( command == "stitch" )
        startLong ();
    else if ( command == "collage" )
        openCollage ();
    else if ( command == "tray" )
    {
        if ( !staysInTray () )
            openSettings ();
        return;
    }
    else if ( command == "activate" )
    {
        const int act = PixProfile::value ( "System.Taskbar Tray.SingleClickAction", 4 ).toInt ();
        if ( act == 0 )
            return;
        if ( act == 4 )
            openSettings ();
        else if ( act == 3 )
            openHistoryGallery ();
        else if ( act == 2 )
            clipboardPin ();
        else
            startCapture ();
    }
    else if ( command == "history" )
        openHistoryGallery ();
    else if ( command == "settings" )
        openSettings ();
    else if ( QFileInfo ( command ).isAbsolute () )
        open ( command );
    else
        openHistoryGallery ();
}
void Studio::open ( const QString& file )
{
    if ( tryAnimation ( file ) )
        return;
    auto image = loadPicture ( file );
    if ( image.isNull () )
    {
        if ( !staysInTray () )
            showHome ();
        QMessageBox::warning ( staysInTray () ? nullptr : this, "无法打开图片", "图片无法读取或格式不受支持。" );
        return;
    }
    editor ( image, true );
}
static QStringList localPaths ( const QMimeData* mime )
{
    QStringList paths;
    if ( mime && mime->hasUrls () )
        for ( const auto& url : mime->urls () )
            if ( url.isLocalFile () && !url.toLocalFile ().isEmpty () )
                paths << url.toLocalFile ();
    return paths;
}
void Studio::dragEnterEvent ( QDragEnterEvent* e )
{
    if ( e->possibleActions ().testFlag ( Qt::CopyAction ) && !localPaths ( e->mimeData () ).isEmpty () )
    {
        e->setDropAction ( Qt::CopyAction );
        e->accept ();
    }
}
void Studio::dropEvent ( QDropEvent* e )
{
    if ( e->possibleActions ().testFlag ( Qt::CopyAction ) && pinFiles ( localPaths ( e->mimeData () ), true ) )
    {
        e->setDropAction ( Qt::CopyAction );
        e->accept ();
    }
}
void Studio::startCapture ( int seconds, LongWindow* join, Output onSelect )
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
        [ this, capture, restore, onSelect, join = QPointer<LongWindow> ( join ) ] ( QImage frame, QString error )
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
                editor ( frame, false, onSelect );
                if ( active )
                {
                    active->setCapturedCursor ( capture->cursorLayer () );
                    if ( !pendingSnap.isValid () )
                        pendingSnap = PlatformSnapSnapshot::captureDesktop ( QRect ( QPoint (), frame.size () ) );
                    active->setPlatformSnap ( std::move ( pendingSnap ) );
                    pendingSnap = {};
                }
            }
            else if ( restore || !staysInTray () || !error.isEmpty () )
                showHome ();
            if ( frame.isNull () && captureForCollage && collage )
            {
                captureForCollage = false;
                collage->show ();
            }
            if ( !error.isEmpty () )
                QMessageBox::warning ( join ? static_cast<QWidget*> ( join.data () ) : this, "截图未完成", error );
        }
    );
    QTimer::singleShot (
        220 + seconds * 1000,
        capture,
        [ this, capture ]
        {
            // Capture real Win32 DWM Z-order window bounds right before the screenshot freezes the screen.
            pendingSnap = PlatformSnapSnapshot::captureDesktop ( {} );
            capture->request ();
        }
    );
}

void Studio::editor ( QImage image, bool selectAll, Output onSelect )
{
    if ( image.isNull () || active )
        return;
    const bool restore = isVisible ();
    hide ();
    auto c                 = new Canvas ( image, selectAll, selectAll ? QList<CropRecord> () : recentCrops );
    active                 = c;
    c->onSelect            = onSelect;
    const auto restoreHome = connect (
        c,
        &QObject::destroyed,
        this,
        [ this, restore ]
        {
            if ( captureForCollage )
            {
                captureForCollage = false;
                if ( collage )
                    collage->show ();
            }
            if ( !recorder && !collage && !longWindow && ( restore || !staysInTray () ) )
                show ();
        }
    );
    connect (
        c,
        &Canvas::webLinkOpened,
        this,
        [ this, c, restoreHome ]
        {
            disconnect ( restoreHome );
            if ( active == c )
                active.clear ();
        }
    );
    connect (
        c,
        &Canvas::requested,
        this,
        [ this, c, restoreHome, selectAll, archived = selectAll ] ( Output action ) mutable
        {
            if ( action == Output::WindowPin && !selectAll )
            {
                QString error;
                auto    source = WindowPin::create ( c->screen (), c->sourceSize (), c->area (), error, c );
                if ( !source )
                {
                    QMessageBox::information ( c, "窗口贴图", error );
                    return;
                }
                auto window = pin ( c->sourceRegion ( source->selection () ) );
                if ( !window )
                {
                    source->deleteLater ();
                    return;
                }
                window->setWindowSource ( source );
                disconnect ( restoreHome );
                c->close ();
                return;
            }
            if ( action == Output::Record )
            {
                const auto region = c->area ();
                const auto source = c->sourceSize ();
                c->hide ();
                if ( selectAll )
                {
                    disconnect ( restoreHome );
                    active.clear ();
                    startCapture ( 0, nullptr, Output::Record );
                }
                else
                    openRecorder ( region, source, true );
                c->close ();
                return;
            }
            auto result = c->result ();
            if ( result.isNull () )
                return;
            if ( action == Output::Collage || ( action == Output::Copy && captureForCollage && collage ) )
            {
                captureForCollage = false;
                openCollage ( result );
                c->close ();
                return;
            }
            if ( action == Output::Long )
            {
                c->hide ();
                startLong ( result, selectAll ? QRect () : c->area (), selectAll ? QSize () : c->sourceSize () );
                c->close ();
                return;
            }
            if ( !archived && action != Output::Print )
            {
                QString error;
                archived = PixProfile::autoSave ( result, error );
                if ( !archived )
                    QMessageBox::warning ( c, "自动保存失败", error );
            }
            if ( action == Output::OCR || action == Output::Translate || action == Output::CopyText
                 || action == Output::Table )
            {
                recognize ( result, c, action );
                return;
            }
            if ( action == Output::Formula )
            {
                recognizeFormula ( result, c );
                return;
            }
            if ( output ( c, action, result ) )
            {
                // Mapping the history window after the pin hides it and takes keyboard focus on Wayland.
                if ( action == Output::Pin )
                    disconnect ( restoreHome );
                const int limit = qBound ( 0, QSettings ().value ( "history", 20 ).toInt (), 100 );
                if ( !selectAll && limit > 0 )
                {
                    const auto crop = c->cropRecord ();
                    recentCrops.removeAll ( crop );
                    recentCrops.prepend ( crop );
                    if ( recentCrops.size () > limit )
                        recentCrops.removeLast ();
                }
                c->close ();
            }
        }
    );
    if ( auto screen = QGuiApplication::screenAt ( QCursor::pos () ) )
        c->setScreen ( screen );
#ifdef Q_OS_WIN
    if ( !selectAll )
        DesktopCapture::matching ( c->screen (), image.size () ).show ( c );
    else
#endif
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
    if ( !fromCanvas && region.isEmpty () )
        return startCapture ( 0, nullptr, Output::Record );
    bool restore = isVisible () || !staysInTray ();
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
    if ( fromCanvas && !region.isEmpty () )
        return panel->startSelection ();
    panel->show ();
    panel->raise ();
    panel->activateWindow ();
}
void Studio::openCollage ( const QImage& first )
{
    if ( !collage )
    {
        auto panel = new Collage;
        collage    = panel;
        connect (
            panel,
            &Collage::captureRequested,
            this,
            [ this, panel ]
            {
                if ( busy || active || recorder || ( longWindow && longWindow->autoActive () ) )
                    return;
                panel->hide ();
                captureForCollage = true;
                startCapture ();
            }
        );
        connect (
            panel,
            &Collage::action,
            this,
            [ this, panel ] ( Output request, QImage image )
            {
                if ( request == Output::Edit )
                    editor ( image, true );
                else
                    panel->outputFinished ( request, output ( panel, request, image ) );
            }
        );
        connect (
            panel,
            &QObject::destroyed,
            this,
            [ this ]
            {
                captureForCollage = false;
                if ( !active && !busy && !longWindow && !recorder && !staysInTray () && pins.isEmpty () )
                    showHome ();
            }
        );
    }
    if ( !first.isNull () )
        collage->addImage ( first );
    collage->showNormal ();
    collage->raise ();
    collage->activateWindow ();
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
    if ( first.isNull () )
        return startCapture ( 0, nullptr, Output::Long );
    const bool restore = isVisible () || !staysInTray ();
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
            if ( a != Output::Print && !archived && !( archived = PixProfile::autoSave ( frame, error ) ) )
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
    if ( crop.isEmpty () || !w->startFromSelection () )
        w->show ();
}
bool Studio::output ( QWidget* parent, Output action, QImage frame )
{
    if ( frame.isNull () )
        return false;
    switch ( action )
    {
    case Output::Print:
    {
        QPrinter printer ( QPrinter::HighResolution );
        printer.setDocName ( "AstraShot" );
        printer.setPageOrientation (
            frame.width () > frame.height () ? QPageLayout::Landscape : QPageLayout::Portrait
        );
        QPrintDialog dialog ( &printer, parent );
        if ( dialog.exec () != QDialog::Accepted )
            return false;
        if ( !printPicture ( printer, frame ) )
        {
            QMessageBox::warning ( parent, "无法打印", "请检查打印机或输出文件。" );
            return false;
        }
        break;
    }
    case Output::Save:
    case Output::QuickSave:
        if ( !saveAs ( parent, frame, action == Output::QuickSave ) )
            return false;
        break;
    case Output::Pin:
    {
        auto window = pin ( frame );
        if ( auto canvas = qobject_cast<Canvas*> ( parent ) )
            window->retainLayers ( *canvas );
        if ( PixProfile::values ().value ( "Screenshot.SaveAndCopy" ).toBool () )
            PixProfile::copyImage ( frame );
        break;
    }
    case Output::Copy:
        PixProfile::copyImage ( frame );
        break;
    case Output::OCR:
    case Output::Table:
    case Output::Translate:
    case Output::CopyText:
        recognize ( frame, parent, action );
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
    auto restored = pin ( item.image, std::move ( item.words ), item.title, false );
    if ( restored )
    {
        restored->restoreView ( item.view );
        restored->show ();
    }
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
    auto selected = currentPins ();
    if ( selected.isEmpty () )
        return;
    if ( PixProfile::values ().isEmpty () )
    {
        for ( auto w : selected )
            if ( !w->isLocked () )
                w->close ();
        return;
    }
    if ( auto prompt = findChild<QDialog*> ( "closeGroupPins" ); prompt && prompt->isVisible () )
    {
        prompt->raise ();
        return;
    }
    // Global close asks once for the whole current group, including locked
    // pins. A pin added, moved or closed while the question is open is safe.
    QList<QPointer<PinWindow>> snapshot;
    bool                       live = false;
    for ( auto w : selected )
    {
        snapshot << w;
        live |= w->isLive ();
    }
    auto closeGroup = [ this, snapshot, id = group ]
    {
        if ( group != id )
            return;
        for ( auto w : snapshot )
            if ( w && w->groupId () == id && pins.contains ( w ) )
                w->close ();
    };
    if ( !QSettings ().value ( "pins/confirmCloseAll", true ).toBool () )
        return closeGroup ();
    auto prompt = new QDialog ( this, Qt::Dialog | Qt::WindowStaysOnTopHint );
    prompt->setWindowTitle ( "关闭贴图" );
    prompt->setObjectName ( "closeGroupPins" );
    prompt->setAttribute ( Qt::WA_DeleteOnClose );
    auto column = new QVBoxLayout ( prompt );
    column->setContentsMargins ( 22, 20, 22, 20 );
    column->setSpacing ( 14 );
    column->addWidget ( label ( QString ( "关闭本组的 %1 张贴图？" ).arg ( snapshot.size () ), "section" ) );
    if ( live )
        column->addWidget ( label ( "实时窗口贴图关闭后无法恢复。", "muted" ) );
    auto row  = new QHBoxLayout;
    auto skip = new QCheckBox ( "不再提示" );
    row->addWidget ( skip );
    row->addSpacing ( 32 );
    row->addStretch ();
    auto cancel = new QPushButton ( "取消" );
    cancel->setDefault ( true );
    connect ( cancel, &QPushButton::clicked, prompt, &QDialog::reject );
    row->addWidget ( cancel );
    row->addWidget ( button (
        "全部关闭",
        Close,
        "primary",
        [ prompt ]
        {
            prompt->accept ();
        }
    ) );
    column->addLayout ( row );
    connect (
        prompt,
        &QDialog::accepted,
        this,
        [ skip, closeGroup ]
        {
            if ( skip->isChecked () )
                QSettings ().setValue ( "pins/confirmCloseAll", false );
            closeGroup ();
        }
    );
    prompt->open ();
}
PinWindow* Studio::pin ( QImage image, PinWords words, QString caption, bool reveal )
{
    if ( image.isNull () )
        return nullptr;
    auto w = new PinWindow ( image, std::move ( words ) );
    if ( !caption.isEmpty () )
        w->setCaption ( caption );
    const auto& g = groups[ group ];
    w->assignGroup ( group, g.name, g.color, g.locked );
    pins.append ( w );
    connectSelection ( w );
    connect (
        w,
        &PinWindow::closing,
        this,
        [ this, w ] ( const QImage& frame )
        {
            if ( !frame.isNull () )
                recentlyClosed.append ( { w->groupId (), frame, w->textPositions (), w->caption (), w->view () } );
            trimClosedPins ();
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
    connect ( w, &PinWindow::settingsRequested, this, &Studio::settings );
    connect ( w, &PinWindow::pasteRequested, this, &Studio::clipboardPin );
    connect (
        w,
        &PinWindow::replaceRequested,
        this,
        [ this, w ]
        {
            if ( w->isLocked () )
                return;
            const QPointer<PinWindow> previous = w;
            const auto                before   = pins;
            readClipboard ( true );
            if ( !previous || !lastPin || before.contains ( lastPin ) )
                return;
            if ( !qApp->platformName ().startsWith ( "wayland" ) )
                lastPin->move ( previous->pos () );
            previous->replaced ( PixProfile::values ().value ( "Pin.ActionOnReplace" ).toInt () == 2 );
        }
    );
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
            const auto chosen        = selectedPinsFor ( w );
            const bool othersVisible = std::any_of (
                active.cbegin (),
                active.cend (),
                [ &chosen ] ( auto p )
                {
                    return !chosen.contains ( p ) && p->isVisible ();
                }
            );
            for ( auto p : active )
                if ( !chosen.contains ( p ) )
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
            if ( !active && !busy && ( !tray || ( pins.isEmpty () && !staysInTray () ) ) )
                show ();
        }
    );
    connect (
        w,
        &PinWindow::action,
        this,
        [ this, w ] ( Output action, QImage frame )
        {
            if ( action == Output::Long )
                return startLong ( frame );
            if ( action == Output::Collage )
                return openCollage ( frame );
            output ( w, action, frame );
        }
    );
    if ( reveal )
    {
        if ( !PixProfile::values ().isEmpty () )
            for ( auto other : currentPins () )
                if ( other != w && other->isHidden () )
                    other->show ();
        w->show ();
    }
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
            if ( pins.isEmpty () && !staysInTray () )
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
void Studio::readClipboard ( bool replacing )
{
    auto paste = [ this, replacing ] ( QImage image, PinWords words = {}, QString text = {}, QString html = {} )
    {
        image.setDevicePixelRatio ( 1 );
        if ( !replacing && !PixProfile::values ().isEmpty () )
            for ( auto w : currentPins () )
                if ( w->matchesClipboard ( image, text, html ) )
                {
                    w->notifyDuplicate ();
                    lastPin = w;
                    emit groupsChanged ();
                    return;
                }
        if ( auto w = pin ( std::move ( image ), std::move ( words ) ); w && !text.isEmpty () )
            w->setNote ( text, html );
    };
    const auto mime  = qApp->clipboard ()->mimeData ();
    const auto paths = localPaths ( mime );
    // A saved image may carry a file URL alongside its already edited clipboard pixels.
    if ( paths.size () == 1 && mime->hasImage ()
         && QImageReader::supportedImageFormats ().contains (
             QFileInfo ( paths.first () ).suffix ().toLower ().toLatin1 ()
         ) )
    {
        if ( tryAnimation ( paths.first () ) )
            return;
        auto frame = qApp->clipboard ()->image ();
        if ( !frame.isNull () )
        {
            paste ( std::move ( frame ) );
            return;
        }
    }
    if ( pinFiles ( paths ) )
        return;
    if ( mime && !mime->hasUrls () )
    {
        for ( const auto& type : { "image/gif", "image/apng", "image/webp", "image/png" } )
            if ( mime->hasFormat ( type ) && showAnimation ( DynamicPin::fromData ( mime->data ( type ) ) ) )
                return;
    }
    auto     image = qApp->clipboard ()->image ();
    PinWords words;
    QString  note, markup;
    if ( image.isNull () )
    {
        auto text = qApp->clipboard ()->text ();
        if ( text.trimmed ().isEmpty () )
        {
            if ( !staysInTray () )
                showHome ();
            QMessageBox::information ( staysInTray () ? nullptr : this, "剪贴板", "请先复制图片、文件、文字或色值。" );
            return;
        }
        note = text;
        if ( mime && mime->hasHtml () )
        {
            const auto rich = mime->html ();
            if ( rich.size () <= 1024 * 1024 )
                markup = rich;
        }
        image = pinColorCard ( text, font (), &words );
        if ( image.isNull () )
            image = pinNote ( text, font (), &words );
        if ( image.isNull () )
        {
            if ( !staysInTray () )
                showHome ();
            QMessageBox::information ( staysInTray () ? nullptr : this, "文字过长", "请缩短需要贴出的文字。" );
            return;
        }
    }
    paste ( std::move ( image ), std::move ( words ), std::move ( note ), std::move ( markup ) );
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
    count->setText ( QString::number ( files.size () ) );
    clear->setEnabled ( !files.isEmpty () );
    if ( files.isEmpty () )
    {
        auto card = new QFrame;
        card->setObjectName ( "emptyHistory" );
        auto inner = new QVBoxLayout ( card );
        inner->addStretch ();
        inner->setSpacing ( 7 );
        inner->addWidget ( HistoryGallery::artwork (), 0, Qt::AlignCenter );
        inner->addWidget ( label ( "还没有截图", "subheading" ), 0, Qt::AlignCenter );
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
        card->setObjectName ( "historyRow" );
        auto row = new QHBoxLayout ( card );
        row->setContentsMargins ( 10, 10, 10, 10 );
        row->setSpacing ( 12 );
        QImageReader reader ( file );
        auto         size = reader.size ();
        reader.setScaledSize ( size.scaled ( 176, 106, Qt::KeepAspectRatio ) );
        auto thumb = button ( "" );
        thumb->setObjectName ( "historyThumb" );
        thumb->setIcon ( QPixmap::fromImage ( reader.read () ) );
        thumb->setIconSize ( QSize ( 80, 48 ) );
        thumb->setFixedSize ( 88, 52 );
        thumb->setCursor ( Qt::PointingHandCursor );
        thumb->setToolTip ( "打开标注" );
        thumb->setAccessibleName ( "打开标注" );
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
        desc->setSpacing ( 4 );
        desc->setAlignment ( Qt::AlignVCenter );
        const auto modified = QFileInfo ( file ).lastModified ();
        const auto when = modified.date () == QDate::currentDate () ? QStringLiteral ( "今天" )
                                                                      : modified.toString ( "MM 月 dd 日" );
        desc->addWidget ( label ( when + modified.toString ( "    HH:mm:ss" ) ) );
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
                PixProfile::copyImage ( loadPicture ( file ) );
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
        for ( auto* b : card->findChildren<QPushButton*> () )
            b->setFocusPolicy ( Qt::StrongFocus );
        items->addWidget ( card );
    }
    items->addStretch ();
}

void Studio::openHistoryGallery ()
{
    if ( !historyGallery )
    {
        historyGallery = new HistoryGallery ( this );
        historyGallery->setAttribute ( Qt::WA_DeleteOnClose );
        connect (
            historyGallery,
            &HistoryGallery::captureRequested,
            this,
            [ this ]
            {
                historyGallery->hide ();
                startCapture ();
            }
        );
        connect (
            historyGallery,
            &HistoryGallery::openFileRequested,
            this,
            [ this ] ( const QString& path )
            {
                open ( path );
            }
        );
        connect (
            historyGallery,
            &HistoryGallery::copyFileRequested,
            this,
            [ this ] ( const QString& path )
            {
                const auto img = loadPicture ( path );
                if ( !img.isNull () )
                    PixProfile::copyImage ( img, path );
            }
        );
        connect (
            historyGallery,
            &HistoryGallery::pinFileRequested,
            this,
            [ this ] ( const QString& path )
            {
                const auto img = loadPicture ( path );
                if ( !img.isNull () )
                    pin ( img );
            }
        );
        connect (
            historyGallery,
            &HistoryGallery::removeFileRequested,
            this,
            [ this ] ( const QString& path )
            {
                QFile::remove ( path );
                if ( historyGallery )
                    historyGallery->reload ( historyFiles () );
                refresh ();
            }
        );
        connect (
            historyGallery,
            &HistoryGallery::clearAllRequested,
            this,
            [ this ]
            {
                trimHistory ( 0 );
                recentCrops.clear ();
                if ( historyGallery )
                    historyGallery->reload ( historyFiles () );
                refresh ();
            }
        );
    }
    historyGallery->reload ( historyFiles () );
    historyGallery->showNormal ();
    historyGallery->raise ();
    historyGallery->activateWindow ();
}

void Studio::openSettings ( int page )
{
    if ( !settingsCenter )
    {
        settingsCenter = new SettingsCenter ( this, SettingsCenter::Page ( page ), globalKeys );
        settingsCenter->setAttribute ( Qt::WA_DeleteOnClose );
        settingsCenter->setTrayAvailable ( tray != nullptr );
        settingsCenter->setClosedPinCount ( recentlyClosed.size () );
#ifdef Q_OS_WIN
        if ( globalKeys )
            settingsCenter->setGlobalIssue ( globalKeys->registrationIssue () );
#endif
        connect (
            settingsCenter,
            &SettingsCenter::themeChanged,
            this,
            [ this ]
            {
                Theme::apply ();
                if ( tray )
                    tray->setIcon ( glyph ( Logo ) );
                for ( auto w : std::as_const ( pins ) )
                    if ( w )
                        w->update ();
                rebuildMenu ();
            }
        );
        connect (
            settingsCenter,
            &SettingsCenter::hotkeysChanged,
            this,
            [ this ]
            {
#ifdef Q_OS_WIN
                if ( globalKeys )
                    globalKeys->restore ();
                if ( settingsCenter && globalKeys )
                    settingsCenter->setGlobalIssue ( globalKeys->registrationIssue () );
#endif
                rebuildMenu ();
            }
        );
        connect (
            settingsCenter,
            &SettingsCenter::pinSettingsChanged,
            this,
            [ this ]
            {
                trimClosedPins ();
                savePinSession ();
                if ( settingsCenter )
                    settingsCenter->setClosedPinCount ( recentlyClosed.size () );
            }
        );
        connect (
            settingsCenter,
            &SettingsCenter::clearClosedPinsRequested,
            this,
            [ this ]
            {
                recentlyClosed.clear ();
                savePinSession ();
                if ( settingsCenter )
                    settingsCenter->setClosedPinCount ( 0 );
            }
        );
        connect (
            settingsCenter,
            &SettingsCenter::profileImported,
            this,
            [ this ]
            {
                Theme::apply ();
                rebuildMenu ();
#ifdef Q_OS_WIN
                if ( globalKeys )
                    globalKeys->restore ();
#endif
            }
        );
        connect (
            settingsCenter,
            &SettingsCenter::openDataFolderRequested,
            this,
            []
            {
                const auto root = qApp->property ( "storageRoot" ).toString ();
                const auto dir =
                    root.isEmpty () ? QStandardPaths::writableLocation ( QStandardPaths::AppConfigLocation ) : root;
                QDir ().mkpath ( dir );
                QDesktopServices::openUrl ( QUrl::fromLocalFile ( dir ) );
            }
        );
        connect (
            settingsCenter,
            &SettingsCenter::runAtStartupToggled,
            this,
            [] ( bool enabled )
            {
#ifdef Q_OS_WIN
                QSettings runKey (
                    "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                    QSettings::NativeFormat
                );
                if ( enabled )
                {
                    const QString exe = QDir::toNativeSeparators ( QCoreApplication::applicationFilePath () );
                    runKey.setValue ( "AstraShot", "\"" + exe + "\" --tray" );
                }
                else
                    runKey.remove ( "AstraShot" );
#else
                Q_UNUSED ( enabled );
#endif
            }
        );
    }
    settingsCenter->showPage ( SettingsCenter::Page ( page ) );
    settingsCenter->showNormal ();
    settingsCenter->raise ();
    settingsCenter->activateWindow ();
}

void Studio::settings ()
{
    openSettings ( SettingsCenter::SystemPage );
}
