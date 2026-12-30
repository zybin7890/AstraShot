#include "hotkeys.h"
#include "profile.h"
#include "shortcut_registry.h"
#include "ui.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QGridLayout>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QtCore/qt_windows.h>
#include <shellapi.h>

namespace
{
struct Action
{
    QString id, title, preferred;
    Icon    icon;
    bool    onTray;
    QString original = {};
};
const Action actions[] = {
    { "capture", "截图", "Ctrl+1", Focus, true },
    { "delay", "自定义 / 延时截图", {}, Timer, true, "Custom screenshot" },
    { "copy", "截图并复制", {}, Copy, false, "Screenshot and copy" },
    { "pin", "剪贴板贴图", {}, Pin, true, "Pin" },
    { "restore", "恢复上次关闭的贴图", {}, Undo, true, "Restore last closed" },
    { "switchGroup", "切换贴图组", {}, Exchange, true, "Switch pin group" },
    { "closePins", "关闭所有贴图窗口", {}, Close, true, "Close all pin window" },
    { "toggle", "隐藏或显示所有贴图", "Ctrl+Shift+2", Eye, true },
    { "pinSelected", "贴图当前选中文件", {}, Open, false, "Pin selected file" },
    { "toggleOthers", "隐藏或显示选中以外的贴图", {}, RegionsSelect, false },
    { "toggleThrough", "开关鼠标穿透", {}, Select, false },
    { "disableOthers", "禁用或恢复其他快捷键", {}, Pause, false },
    { "collage", "打开拼图窗口", {}, Join, true }
};
bool importedTray ( const Action& action, bool fallback )
{
    if ( action.original.isEmpty () )
        return fallback;
    const auto item = PixProfile::values ().value ( "Action." + action.original + "#s.win" ).toObject ();
    return item.value ( "v" ).toObject ().value ( "showOnTray" ).toBool ( fallback );
}
bool pauseDuringGames ( const QSettings& prefs )
{
    const auto imported = PixProfile::values ().value ( "Shortcuts/Actions.disableOnGameFullScreen" ).toBool ();
    return prefs.value ( "keys/pauseDuringGames", imported ).toBool ();
}
bool exclusiveGame ()
{
    QUERY_USER_NOTIFICATION_STATE state{};
    return SUCCEEDED ( SHQueryUserNotificationState ( &state ) ) && state == QUNS_RUNNING_D3D_FULL_SCREEN;
}
QMap<QString, QString> configured ( const QSettings& )
{
    QMap<QString, QString> keys;
    for ( const auto& a : actions )
        keys.insert ( a.id, ShortcutRegistry::globalKey ( a.id ) );
    return keys;
}

// Pack the Win32 modifiers and virtual key, not the Qt spelling. This also
// detects combinations that resolve to the same key on the current layout.
constexpr int idBase = 0x5300;
int           hotkey ( const QKeySequence& sequence )
{
    if ( sequence.count () != 1 )
        return 0;
    const auto key  = sequence[ 0 ].key ();
    const auto mods = sequence[ 0 ].keyboardModifiers ();
    if ( mods & ~( Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier ) || key == Qt::Key_F12
         || key == Qt::Key_unknown )
        return 0;
    int flags = 0;
    if ( mods & Qt::ControlModifier )
        flags |= MOD_CONTROL;
    if ( mods & Qt::AltModifier )
        flags |= MOD_ALT;
    if ( mods & Qt::ShiftModifier )
        flags |= MOD_SHIFT;
    int vk = 0;
    if ( key >= Qt::Key_F1 && key <= Qt::Key_F24 )
    {
        if ( key == Qt::Key_F4 && flags == MOD_ALT )
            return 0;
        vk = VK_F1 + key - Qt::Key_F1;
    }
    else
    {
        // Never swallow ordinary typing, Shift alone, or Windows system commands.
        if ( !( flags & ( MOD_CONTROL | MOD_ALT ) ) )
            return 0;
        if ( ( key >= Qt::Key_A && key <= Qt::Key_Z ) || ( key >= Qt::Key_0 && key <= Qt::Key_9 ) )
            vk = key;
        else if ( key >= Qt::Key_Space && key <= Qt::Key_AsciiTilde )
        {
            const auto layoutKey = VkKeyScanW ( WCHAR ( key ) );
            if ( layoutKey == -1 || ( HIBYTE ( layoutKey ) & ~1 ) )
                return 0;
            vk = LOBYTE ( layoutKey );
            if ( HIBYTE ( layoutKey ) )
                flags |= MOD_SHIFT;
        }
        else
            return 0;
    }
    return flags << 8 | vk;
}
} // namespace

GlobalKeys::GlobalKeys ( QObject* parent )
    : QObject ( parent )
{
    qApp->installNativeEventFilter ( this );
    gameWatch.setInterval ( 750 );
    connect (
        &gameWatch,
        &QTimer::timeout,
        this,
        [ this ]
        {
            if ( gamePaused != exclusiveGame () )
                restore ();
        }
    );
    retry.setInterval ( 3000 );
    connect (
        &retry,
        &QTimer::timeout,
        this,
        [ this ]
        {
            const auto issue = tryPending ();
            if ( issue != note )
            {
                note = issue;
                emit changed ();
            }
        }
    );
}
GlobalKeys::~GlobalKeys ()
{
    if ( qApp )
        qApp->removeNativeEventFilter ( this );
    release ();
}
bool GlobalKeys::showOnTray ( const QString& id, bool )
{
    return ShortcutRegistry::globalShowOnTray ( id );
}
void GlobalKeys::setOthersDisabled ( bool disabled )
{
    if ( userPaused == disabled )
        return;
    userPaused = disabled;
    restore ();
}
bool GlobalKeys::nativeEventFilter ( const QByteArray& type, void* message, qintptr* result )
{
    if ( type != "windows_dispatcher_MSG" && type != "windows_generic_MSG" )
        return false;
    const auto msg = static_cast<MSG*> ( message );
    if ( msg->message != WM_HOTKEY || msg->hwnd )
        return false;
    const int code = ( ( LOWORD ( msg->lParam ) & ~MOD_NOREPEAT ) << 8 ) | HIWORD ( msg->lParam );
    if ( msg->wParam != WPARAM ( idBase + code ) || !active.contains ( code ) )
        return false;
    if ( result )
        *result = 0;
    // A key can arrive between the game going full-screen and the next poll.
    if ( gameWatch.isActive () && exclusiveGame () )
        restore ();
    else if ( !editing && !QApplication::activeModalWidget () )
    {
        const auto command = active.value ( code );
        if ( command == "disableOthers" )
            setOthersDisabled ( !userPaused );
        else if ( !userPaused )
            emit activated ( command );
    }
    return true;
}
void GlobalKeys::release ()
{
    gameWatch.stop ();
    retry.stop ();
    pending.clear ();
    errors.clear ();
    for ( auto it = active.cbegin (); it != active.cend (); ++it )
        UnregisterHotKey ( nullptr, idBase + it.key () );
    active.clear ();
}
QString GlobalKeys::registerKeys ( const QMap<QString, QString>& shortcuts )
{
    QMap<int, QString> requested;
    for ( const auto& a : actions )
    {
        const auto text = shortcuts.value ( a.id );
        if ( text.isEmpty () )
            continue;
        const auto key = hotkey ( QKeySequence::fromString ( text, QKeySequence::PortableText ) );
        if ( !key )
            errors << a.title + " 的按键不受支持";
        else if ( requested.contains ( key ) )
        {
            errors << text + " 分配给了多个操作";
            requested[ key ].clear ();
        }
        else
            requested.insert ( key, a.id );
    }
    for ( auto it = requested.cbegin (); it != requested.cend (); ++it )
    {
        if ( !it.value ().isEmpty () )
            pending.insert ( it.key (), Binding{ it.value (), shortcuts.value ( it.value () ) } );
    }
    return tryPending ();
}
QString GlobalKeys::tryPending ()
{
    // An occupied combination can become available without a settings change.
    // Leave successful registrations in place and never retry invalid bindings.
    QStringList occupied;
    for ( auto it = pending.begin (); it != pending.end (); )
    {
        const auto key = it.key ();
        if ( RegisterHotKey ( nullptr, idBase + key, MOD_NOREPEAT | ( key >> 8 ), key & 0xff ) )
            active.insert ( key, it->id );
        else if ( GetLastError () == ERROR_HOTKEY_ALREADY_REGISTERED )
        {
            occupied << it->text + " 已被占用";
            ++it;
            continue;
        }
        else
            errors << it->text + " 注册失败";
        it = pending.erase ( it );
    }
    if ( pending.isEmpty () )
        retry.stop ();
    return ( errors + occupied ).join ( "，" );
}
void GlobalKeys::restore ()
{
    if ( editing )
        return;
    release ();
    const QSettings prefs;
    const bool      enabled = prefs.value ( "keys/enabled", false ).toBool ();
    if ( !enabled )
        userPaused = false;
    if ( enabled && pauseDuringGames ( prefs ) )
        gameWatch.start ();
    // Release the registrations entirely so the game can use these keys.
    gamePaused = gameWatch.isActive () && exclusiveGame ();
    note.clear ();
    if ( enabled && !gamePaused )
    {
        auto keys = configured ( prefs );
        // Leave a way to resume. This pause is temporary and survives a
        // full-screen game without changing the user's saved shortcuts.
        if ( userPaused )
            keys = { { "disableOthers", keys.value ( "disableOthers" ) } };
        note = registerKeys ( keys );
    }
    if ( !pending.isEmpty () )
        retry.start ();
    emit changed ();
}
void GlobalKeys::settings ( QWidget* parent )
{
    if ( editing )
        return;
    editing = true;
    // Registered combinations bypass the editor. Suspend only our own while
    // recording; cancellation restores the stored bindings, including blanks.
    release ();
    QSettings  prefs;
    const auto saved = configured ( prefs );
    QDialog    dlg ( parent );
    dlg.setWindowTitle ( "全局快捷键" );
    dlg.setMinimumWidth ( 542 );
    const bool dark   = dlg.palette ().color ( QPalette::Window ).lightness () < 128;
    const auto accent = QColor ( dark ? "#80dacc" : "#09796e" );
    auto       col    = new QVBoxLayout ( &dlg );
    col->setContentsMargins ( 20, 18, 20, 16 );
    col->setSpacing ( 12 );
    auto switches = new QHBoxLayout;
    auto enabled  = new QCheckBox ( "启用全局快捷键" );
    enabled->setObjectName ( "keysEnabled" );
    enabled->setChecked ( prefs.value ( "keys/enabled", false ).toBool () );
    switches->addWidget ( enabled );
    switches->addStretch ();
    auto pause = new QCheckBox ( "独占全屏游戏中暂停" );
    pause->setObjectName ( "pauseDuringGames" );
    pause->setChecked ( pauseDuringGames ( prefs ) );
    pause->setEnabled ( enabled->isChecked () );
    connect ( enabled, &QCheckBox::toggled, pause, &QCheckBox::setEnabled );
    switches->addWidget ( pause );
    col->addLayout ( switches );
    auto resume = new QCheckBox ( "其他快捷键已暂停，保存时恢复" );
    resume->setObjectName ( "resumeOthers" );
    resume->setVisible ( userPaused );
    col->addWidget ( resume );
    auto desc = label ( "按 Ctrl 或 Alt 加字母、数字，也可用功能键（F12 除外）。点 × 解除绑定。", "muted" );
    desc->setWordWrap ( true );
    col->addWidget ( desc );
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable ( true );
    scroll->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    scroll->setFrameShape ( QFrame::NoFrame );
    auto rows = new QWidget;
    scroll->setWidget ( rows );
    rows->setAutoFillBackground ( false );
    auto grid = new QGridLayout ( rows );
    grid->setContentsMargins ( 0, 0, 10, 0 );
    grid->setHorizontalSpacing ( 10 );
    grid->setVerticalSpacing ( 6 );
    QMap<QString, QKeySequenceEdit*> edits;
    QMap<QString, QCheckBox*>        tray;
    grid->addWidget ( label ( "操作", "muted" ), 0, 0, 1, 2 );
    grid->addWidget ( label ( "快捷键", "muted" ), 0, 2 );
    grid->addWidget ( label ( "托盘菜单", "muted" ), 0, 3, Qt::AlignCenter );
    int row = 1;
    for ( const auto& a : actions )
    {
        auto icon = label ( "" );
        icon->setPixmap ( glyph ( a.icon, accent ).pixmap ( 18, 18 ) );
        auto edit = new QKeySequenceEdit;
        edit->setObjectName ( "keys/" + a.id );
        edit->setAccessibleName ( a.title );
        edit->setMaximumSequenceLength ( 1 );
        edit->setClearButtonEnabled ( true );
        edit->setMinimumWidth ( 174 );
        edit->setKeySequence ( QKeySequence::fromString ( saved.value ( a.id ), QKeySequence::PortableText ) );
        if ( auto* line = edit->findChild<QLineEdit*> () )
        {
            auto placeholder = [ line ]
            {
                line->setPlaceholderText ( "未设置" );
            };
            placeholder ();
            connect ( edit, &QKeySequenceEdit::keySequenceChanged, line, placeholder );
        }
        edits.insert ( a.id, edit );
        auto show = new QCheckBox;
        show->setObjectName ( "keys/tray/" + a.id );
        show->setAccessibleName ( "在托盘菜单显示" + a.title );
        show->setToolTip ( show->accessibleName () );
        show->setChecked ( showOnTray ( a.id, a.onTray ) );
        tray.insert ( a.id, show );
        grid->addWidget ( icon, row, 0 );
        grid->addWidget ( label ( a.title ), row, 1 );
        grid->addWidget ( edit, row, 2 );
        grid->addWidget ( show, row++, 3, Qt::AlignCenter );
    }
    grid->setColumnStretch ( 2, 1 );
    grid->setRowStretch ( row, 1 );
    col->addWidget ( scroll, 1 );
    auto status = label ( "", "muted" );
    status->setWordWrap ( true );
    status->setStyleSheet ( dark ? "color:#ff9789;" : "color:#ad3b33;" );
    auto explain = [ & ] ( const QString& issue )
    {
        const auto hint = issue.contains ( "已被占用" ) ? "。释放后可点「保存」。关闭设置后，已保存的快捷键会自动重试。"
                                                        : "。请换一个组合键。";
        status->setText ( issue.isEmpty () ? QString () : issue + hint );
        status->setVisible ( !issue.isEmpty () );
    };
    explain ( note );
    col->addWidget ( status );
    auto footer = new QHBoxLayout;
    footer->addWidget ( button (
        "清空快捷键",
        Trash,
        "",
        [ & ]
        {
            for ( auto edit : edits )
                edit->clear ();
            explain ( {} );
        }
    ) );
    footer->addStretch ();
    footer->addWidget ( button (
        "取消",
        Close,
        "",
        [ & ]
        {
            dlg.reject ();
        }
    ) );
    auto save = button (
        "保存",
        Check,
        "primary",
        [ & ]
        {
            QMap<QString, QString> updated;
            for ( const auto& a : actions )
                updated.insert ( a.id, edits.value ( a.id )->keySequence ().toString ( QKeySequence::PortableText ) );
            if ( enabled->isChecked () )
            {
                const auto failures = registerKeys ( updated );
                if ( !failures.isEmpty () )
                {
                    release ();
                    explain ( failures );
                    return;
                }
            }
            prefs.setValue ( "keys/enabled", enabled->isChecked () );
            if ( pause->isChecked () != pauseDuringGames ( prefs ) )
                prefs.setValue ( "keys/pauseDuringGames", pause->isChecked () );
            for ( const auto& a : actions )
            {
                prefs.setValue ( "keys/" + a.id, updated.value ( a.id ) );
                const auto show = tray.value ( a.id )->isChecked ();
                if ( show != showOnTray ( a.id, a.onTray ) )
                    prefs.setValue ( "keys/tray/" + a.id, show );
            }
            prefs.sync ();
            if ( prefs.status () != QSettings::NoError )
            {
                release ();
                status->setText ( "无法保存设置，请检查配置目录的写入权限。" );
                status->show ();
                return;
            }
            if ( resume->isChecked ()
                 || ( updated.value ( "disableOthers" ).isEmpty () && !tray.value ( "disableOthers" )->isChecked () ) )
                userPaused = false;
            dlg.accept ();
        }
    );
    save->setMinimumWidth ( 98 );
    footer->addWidget ( save );
    col->addLayout ( footer );
    dlg.ensurePolished ();
    const auto screen    = parent ? parent->screen () : dlg.screen ();
    const auto available = screen->availableGeometry ().height () - 80;
    const auto chrome    = col->minimumSize ().height () - scroll->minimumSizeHint ().height ();
    dlg.resize (
        qMax ( dlg.minimumWidth (), grid->minimumSize ().width () + 58 ),
        qMin ( available, chrome + grid->sizeHint ().height () + 10 )
    );
    dlg.exec ();
    editing = false;
    restore ();
}
