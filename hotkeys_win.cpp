#include "hotkeys.h"
#include "ui.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QGridLayout>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QSettings>
#include <QtCore/qt_windows.h>

namespace
{
struct Action
{
    QString id, title, preferred;
    Icon    icon;
};
const Action actions[] = {
    { "capture", "开始截图", "Ctrl+1", Focus },
    { "toggle", "显示或隐藏本组贴图", "Ctrl+Shift+2", Eye },
    { "pin", "剪贴板贴图", {}, Pin },
    { "delay", "延时截图", {}, Timer },
    { "copy", "截图并复制", {}, Copy },
    { "restore", "恢复本组上次关闭的贴图", {}, Undo },
    { "closePins", "关闭本组未锁定的贴图", {}, Close }
};
QMap<QString, QString> configured ( const QSettings& prefs )
{
    QMap<QString, QString> keys;
    for ( const auto& a : actions )
        keys.insert ( a.id, prefs.value ( "keys/" + a.id, a.preferred ).toString ().trimmed () );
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
    if ( !editing && !QApplication::activeModalWidget () )
        emit activated ( active.value ( code ) );
    return true;
}
void GlobalKeys::release ()
{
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
    note = prefs.value ( "keys/enabled", false ).toBool () ? registerKeys ( configured ( prefs ) ) : QString ();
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
    dlg.setMinimumWidth ( 452 );
    auto col = new QVBoxLayout ( &dlg );
    col->setContentsMargins ( 24, 22, 24, 20 );
    col->setSpacing ( 12 );
    auto enabled = new QCheckBox ( "在 AstraShot 运行时启用全局快捷键" );
    enabled->setObjectName ( "keysEnabled" );
    enabled->setChecked ( prefs.value ( "keys/enabled", false ).toBool () );
    col->addWidget ( enabled );
    auto desc = label (
        "点输入框后按组合键，点 × 解除绑定。\n"
        "支持 Ctrl 或 Alt 加字母、数字，或单个功能键（F12 除外）。",
        "muted"
    );
    desc->setWordWrap ( true );
    col->addWidget ( desc );
    auto grid = new QGridLayout;
    grid->setHorizontalSpacing ( 10 );
    grid->setVerticalSpacing ( 8 );
    QMap<QString, QKeySequenceEdit*> edits;
    int                              row = 0;
    for ( const auto& a : actions )
    {
        auto icon = label ( "" );
        icon->setPixmap ( glyph ( a.icon, QColor ( "#09796e" ) ).pixmap ( 19, 19 ) );
        auto edit = new QKeySequenceEdit;
        edit->setObjectName ( "keys/" + a.id );
        edit->setAccessibleName ( a.title );
        edit->setMaximumSequenceLength ( 1 );
        edit->setClearButtonEnabled ( true );
        edit->setMinimumWidth ( 176 );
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
        grid->addWidget ( icon, row, 0 );
        grid->addWidget ( label ( a.title ), row, 1 );
        grid->addWidget ( edit, row++, 2 );
    }
    grid->setColumnStretch ( 2, 1 );
    col->addLayout ( grid );
    auto status = label ( "", "muted" );
    status->setWordWrap ( true );
    status->setStyleSheet ( "color:#ad3b33;" );
    auto explain = [ & ] ( const QString& issue )
    {
        const auto hint = issue.contains ( "已被占用" )
                            ? "。释放后可点「保存」。关闭设置后，已保存的快捷键会自动重试。"
                            : "。请换一个组合键。";
        status->setText ( issue.isEmpty () ? QString () : issue + hint );
        status->setVisible ( !issue.isEmpty () );
    };
    explain ( note );
    col->addWidget ( status );
    auto footer = new QHBoxLayout;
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
            for ( const auto& a : actions )
                prefs.setValue ( "keys/" + a.id, updated.value ( a.id ) );
            prefs.sync ();
            if ( prefs.status () != QSettings::NoError )
            {
                release ();
                status->setText ( "无法保存设置，请检查配置目录的写入权限。" );
                status->show ();
                return;
            }
            dlg.accept ();
        }
    );
    save->setMinimumWidth ( 98 );
    footer->addWidget ( save );
    col->addLayout ( footer );
    auto result = dlg.exec ();
    editing     = false;
    if ( result != QDialog::Accepted )
        restore ();
    else
    {
        note.clear ();
        emit changed ();
    }
}
