#include "hotkeys.h"

#include "ui.h"

#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDialog>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>

namespace
{
const QString portal   = "org.freedesktop.portal.Desktop";
const QString root     = "/org/freedesktop/portal/desktop";
const QString api      = "org.freedesktop.portal.GlobalShortcuts";
const QString requests = "org.freedesktop.portal.Request";
const QString sessions = "org.freedesktop.portal.Session";
struct Action
{
    QString id, title, preferred;
    Icon    icon;
};
const Action actions[] = {
    { "capture", "开始截图", "CTRL+ALT+1", Focus },
    { "pin", "剪贴板贴图", "CTRL+ALT+2", Pin },
    { "stitch", "拼接长图", "CTRL+ALT+3", Join },
    { "record", "短录屏", "CTRL+ALT+4", Record }
};
QString token ()
{
    return "shot_keys_" + QUuid::createUuid ().toString ( QUuid::Id128 );
}
bool known ( const QString& id )
{
    for ( const auto& a : actions )
        if ( a.id == id )
            return true;
    return false;
}
} // namespace

GlobalKeys::GlobalKeys ( QObject* parent )
    : QObject ( parent )
{
    qRegisterMetaType<ShortcutList> ( "ShortcutList" );
    qDBusRegisterMetaType<ShortcutList::value_type> ();
    qDBusRegisterMetaType<ShortcutList> ();
    timeout.setSingleShot ( true );
    connect (
        &timeout,
        &QTimer::timeout,
        this,
        [ this ]
        {
            fail ( "等待 KDE 响应超时，可重新连接。" );
        }
    );
    bus.connect (
        portal,
        root,
        api,
        "Activated",
        this,
        SLOT ( trigger ( QDBusObjectPath, QString, qulonglong, QVariantMap ) )
    );
    bus.connect (
        portal,
        root,
        api,
        "ShortcutsChanged",
        this,
        SLOT ( shortcutsChanged ( QDBusObjectPath, ShortcutList ) )
    );
}
GlobalKeys::~GlobalKeys ()
{
    close ();
}
void GlobalKeys::restore ()
{
    if ( QSettings ().value ( "keys/enabled", false ).toBool () )
        begin ( true );
}
void GlobalKeys::close ()
{
    timeout.stop ();
    if ( !request.isEmpty () )
    {
        bus.send ( QDBusMessage::createMethodCall ( portal, request, requests, "Close" ) );
        subscribe ( {} );
    }
    if ( !session.isEmpty () )
    {
        bus.disconnect ( portal, session, sessions, "Closed", this, SLOT ( sessionClosed ( QVariantMap ) ) );
        bus.send ( QDBusMessage::createMethodCall ( portal, session, sessions, "Close" ) );
    }
    stage.clear ();
    session.clear ();
    keys.clear ();
}
void GlobalKeys::fail ( QString message )
{
    close ();
    note = message;
    emit changed ();
}
bool GlobalKeys::subscribe ( const QString& path )
{
    if ( !request.isEmpty () )
        bus.disconnect ( portal, request, requests, "Response", this, SLOT ( response ( uint, QVariantMap ) ) );
    request = path;
    return path.isEmpty ()
        || bus.connect ( portal, path, requests, "Response", this, SLOT ( response ( uint, QVariantMap ) ) );
}
void GlobalKeys::begin ( bool restore )
{
    close ();
    if ( !bus.isConnected () )
        return fail ( "桌面会话不可用。请在 KDE Plasma 中打开设置。" );
    restoring = restore;
    note      = restore ? "正在连接上次的快捷键…" : "请在 KDE 窗口中确认要启用的快捷键。";
    send ( "CreateSession" );
    emit changed ();
}
void GlobalKeys::send ( const QString& method )
{
    stage               = method;
    const auto key      = token ();
    const auto expected = root + "/request/" + bus.baseService ().mid ( 1 ).replace ( '.', '_' ) + "/" + key;
    if ( !subscribe ( expected ) )
        return fail ( "无法获取 KDE 的授权结果。" );
    auto        msg = QDBusMessage::createMethodCall ( portal, root, api, method );
    QVariantMap opts{ { "handle_token", key } };
    if ( method == "CreateSession" )
    {
        // Plasma 6.3 uses the session token to identify shortcuts for a host
        // application launched without an app ID. Keep it per user profile.
        QSettings                       prefs;
        auto                            id = prefs.value ( "keys/sessionId" ).toString ();
        static const QRegularExpression valid ( "^shot_keys_[0-9a-f]{32}$" );
        if ( !valid.match ( id ).hasMatch () )
        {
            id = token ();
            prefs.setValue ( "keys/sessionId", id );
        }
        opts.insert ( "session_handle_token", id );
    }
    else
        msg << QVariant::fromValue ( QDBusObjectPath ( session ) );
    if ( method == "BindShortcuts" )
    {
        ShortcutList entries;
        for ( const auto& a : actions )
            entries.append ( { a.id, { { "description", a.title }, { "preferred_trigger", a.preferred } } } );
        msg << QVariant::fromValue ( entries ) << QString ();
    }
    msg << opts;
    timeout.start ( method == "BindShortcuts" ? 180000 : 20000 );
    auto watcher = new QDBusPendingCallWatcher ( bus.asyncCall ( msg ), this );
    connect (
        watcher,
        &QDBusPendingCallWatcher::finished,
        this,
        [ this, expected ] ( auto* job )
        {
            QDBusPendingReply<QDBusObjectPath> reply = *job;
            job->deleteLater ();
            if ( request != expected )
                return;
            if ( reply.isError () )
                return fail ( "KDE 快捷键服务不可用。可在系统设置中绑定 astrashot --capture。" );
            const auto actual = reply.value ().path ();
            if ( actual != expected && ( actual.isEmpty () || !subscribe ( actual ) ) )
                fail ( "桌面门户未返回有效的请求。" );
        }
    );
}
void GlobalKeys::response ( uint code, const QVariantMap& data )
{
    if ( request.isEmpty () || ( calledFromDBus () && message ().path () != request ) )
        return;
    subscribe ( {} );
    timeout.stop ();
    if ( code != 0 )
        return fail ( code == 1 ? "已取消，当前未连接。" : "KDE 无法完成绑定。请检查快捷键冲突。" );
    if ( stage == "CreateSession" )
    {
        session = data.value ( "session_handle" ).toString ();
        if ( !session.startsWith ( root + "/session/" ) )
        {
            session.clear ();
            return fail ( "快捷键会话无效。" );
        }
        bus.connect ( portal, session, sessions, "Closed", this, SLOT ( sessionClosed ( QVariantMap ) ) );
        // Restoring never initiates a new permission request on its own.
        return send ( restoring ? "ListShortcuts" : "BindShortcuts" );
    }
    const auto list = qdbus_cast<ShortcutList> ( data.value ( "shortcuts" ) );
    if ( stage == "ListShortcuts" && list.isEmpty () )
        return fail ( "未找到原来的快捷键。点「连接 KDE」重新设置。" );
    update ( list );
}
void GlobalKeys::update ( const ShortcutList& list )
{
    keys.clear ();
    for ( const auto& [ id, properties ] : list )
    {
        if ( !known ( id ) )
            continue;
        const auto text = properties.value ( "trigger_description" ).toString ();
        keys.insert ( id, text.isEmpty () ? "未分配" : text );
    }
    if ( keys.isEmpty () )
        return fail ( "尚未分配快捷键。请在 KDE 设置中选择按键。" );
    QSettings ().setValue ( "keys/enabled", true );
    note = "已连接。可在 KDE 系统设置的「快捷键」中更改按键。";
    emit changed ();
}
void GlobalKeys::trigger ( const QDBusObjectPath& handle, const QString& name, qulonglong, const QVariantMap& )
{
    if ( handle.path () == session && !session.isEmpty () && keys.contains ( name ) )
        emit activated ( name );
}
void GlobalKeys::shortcutsChanged ( const QDBusObjectPath& handle, const ShortcutList& list )
{
    if ( handle.path () == session && !session.isEmpty () && request.isEmpty () )
        update ( list );
}
void GlobalKeys::sessionClosed ( const QVariantMap& )
{
    if ( !session.isEmpty () && ( !calledFromDBus () || message ().path () == session ) )
    {
        session.clear ();
        fail ( "KDE 已结束快捷键会话，可重新连接。" );
    }
}
void GlobalKeys::settings ( QWidget* parent )
{
    QDialog dlg ( parent );
    dlg.setWindowTitle ( "全局快捷键" );
    dlg.setMinimumWidth ( 454 );
    auto col = new QVBoxLayout ( &dlg );
    col->setContentsMargins ( 24, 22, 24, 20 );
    col->setSpacing ( 14 );
    col->addWidget ( label ( "全局快捷键", "title" ) );
    auto desc = label ( "AstraShot 运行时，在其他窗口也能截图、贴图和打开录屏面板。", "muted" );
    desc->setWordWrap ( true );
    col->addWidget ( desc );
    QMap<QString, QLabel*> badges;
    for ( const auto& a : actions )
    {
        auto line = new QHBoxLayout;
        auto icon = label ( "" );
        icon->setPixmap ( glyph ( a.icon, QColor ( "#09796e" ) ).pixmap ( 20, 20 ) );
        line->addWidget ( icon );
        line->addSpacing ( 5 );
        line->addWidget ( label ( a.title ) );
        line->addStretch ();
        auto badge = label ( "" );
        badge->setTextFormat ( Qt::PlainText );
        badge->setStyleSheet ( "QLabel { color:#24595c; background:#e0f4f0; padding:5px 12px; border-radius:7px; }" );
        badges.insert ( a.id, badge );
        line->addWidget ( badge );
        col->addLayout ( line );
    }
    auto status = label ( "", "muted" );
    status->setWordWrap ( true );
    status->setTextFormat ( Qt::PlainText );
    col->addWidget ( status );
    auto row    = new QHBoxLayout;
    auto toggle = button (
        "连接 KDE",
        Settings,
        "primary",
        [ this ]
        {
            if ( request.isEmpty () && session.isEmpty () )
            {
                begin ( false );
                return;
            }
            QSettings ().setValue ( "keys/enabled", false );
            close ();
            note = "已断开。AstraShot 将不再响应全局快捷键。";
            emit changed ();
        }
    );
    row->addWidget ( toggle );
    row->addStretch ();
    row->addWidget ( button (
        "完成",
        Check,
        "",
        [ & ]
        {
            dlg.accept ();
        }
    ) );
    col->addLayout ( row );
    auto refresh = [ & ]
    {
        for ( const auto& a : actions )
        {
            auto hint = a.preferred.toLower ();
            hint.replace ( "ctrl", "Ctrl" ).replace ( "alt", "Alt" ).replace ( "+", " + " );
            badges[ a.id ]->setText ( keys.isEmpty () ? hint : keys.value ( a.id, "未分配" ) );
        }
        status->setText ( note.isEmpty () ? "以上为建议按键。只有在 KDE 中确认后才生效。" : note );
        toggle->setText ( !request.isEmpty () ? "取消连接" : session.isEmpty () ? "连接 KDE" : "断开连接" );
    };
    connect ( this, &GlobalKeys::changed, &dlg, refresh );
    refresh ();
    dlg.exec ();
}
