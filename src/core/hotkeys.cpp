#include "hotkeys.h"

#include "ui.h"

#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFrame>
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
    { "stitch", "长截图", "CTRL+ALT+3", Join },
    { "record", "录屏", "CTRL+ALT+4", Record }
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
        keys.insert ( id, text );
    }
    if ( keys.isEmpty () )
        return fail ( "尚未分配快捷键。请在 KDE 设置中选择按键。" );
    QSettings ().setValue ( "keys/enabled", true );
    note = "已连接。可在 KDE 系统设置的「快捷键」中更改按键。";
    emit changed ();
}
void GlobalKeys::trigger ( const QDBusObjectPath& handle, const QString& name, qulonglong, const QVariantMap& )
{
    if ( handle.path () == session && !session.isEmpty () && !keys.value ( name ).isEmpty () )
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
QString GlobalKeys::trayText ( const QString& id ) const
{
    for ( const auto& action : actions )
        if ( action.id == id )
        {
            const auto binding = keys.value ( id );
            return binding.isEmpty () ? action.title : action.title + "\t" + binding;
        }
    return {};
}

void GlobalKeys::disconnectSession ()
{
    QSettings ().setValue ( "keys/enabled", false );
    close ();
    note = "已断开。AstraShot 将不再响应全局快捷键。";
    emit changed ();
}

QWidget* GlobalKeys::settingsPanel ()
{
    // The connection belongs to Studio. Reopening Settings must not start another session.
    auto* panel = new QWidget;
    panel->setObjectName ( "kdeShortcuts" );
    auto* col = new QVBoxLayout ( panel );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* connection = new QFrame;
    connection->setObjectName ( "settingsCard" );
    auto* row = new QHBoxLayout ( connection );
    row->setContentsMargins ( 18, 15, 18, 15 );
    row->setSpacing ( 16 );
    auto* text   = new QVBoxLayout;
    auto* title  = label ( "", "section" );
    auto* status = label ( "", "muted" );
    status->setWordWrap ( true );
    status->setTextFormat ( Qt::PlainText );
    text->setSpacing ( 5 );
    text->addWidget ( title );
    text->addWidget ( status );
    row->addLayout ( text, 1 );
    auto* toggle = button (
        "连接 KDE",
        GlobalKeyIcon,
        "primary",
        [ this ]
        {
            if ( request.isEmpty () && session.isEmpty () )
                return begin ( false );
            disconnectSession ();
        }
    );
    toggle->setMinimumSize ( 124, 36 );
    row->addWidget ( toggle, 0, Qt::AlignVCenter );
    col->addWidget ( connection );

    auto* heading = label ( "", "section" );
    col->addWidget ( heading );
    auto* card = new QFrame;
    card->setObjectName ( "settingsCard" );
    auto* shortcuts = new QVBoxLayout ( card );
    shortcuts->setContentsMargins ( 18, 5, 18, 5 );
    shortcuts->setSpacing ( 0 );
    QMap<QString, QLabel*> badges;
    for ( const auto& action : actions )
    {
        if ( !badges.isEmpty () )
        {
            auto* rule = new QFrame;
            rule->setObjectName ( "settingsDivider" );
            shortcuts->addWidget ( rule );
        }
        auto* line = new QHBoxLayout;
        line->setContentsMargins ( 0, 11, 0, 11 );
        line->setSpacing ( 12 );
        auto* icon = label ( "" );
        icon->setPixmap ( glyph ( action.icon ).pixmap ( QSize ( 18, 18 ), panel->devicePixelRatioF () ) );
        line->addWidget ( icon );
        line->addWidget ( label ( action.title ), 1 );
        auto* badge = label ( "", "badge" );
        badge->setTextFormat ( Qt::PlainText );
        badge->setAccessibleDescription ( action.title );
        badges.insert ( action.id, badge );
        line->addWidget ( badge );
        shortcuts->addLayout ( line );
    }
    col->addWidget ( card );
    auto* hint = label ( "全局快捷键在 AstraShot 运行时生效。窗口内的操作可在「内置快捷键」中设置。", "muted" );
    hint->setWordWrap ( true );
    col->addWidget ( hint );
    auto refresh = [ this, badges, heading, title, status, toggle ]
    {
        const bool pending   = !request.isEmpty ();
        const bool connected = !session.isEmpty () && !pending;
        title->setText ( pending ? "正在连接 KDE" : connected ? "KDE 已连接" : "KDE 全局快捷键" );
        status->setText ( note.isEmpty () ? "连接后，在 KDE 窗口中确认要启用的按键。" : note );
        toggle->setText ( pending ? "取消连接" : connected ? "断开连接" : "连接 KDE" );
        toggle->setAccessibleDescription ( status->text () );
        heading->setText ( connected ? "当前按键" : "建议按键" );
        for ( const auto& action : actions )
        {
            auto preferred = action.preferred.toLower ();
            preferred.replace ( "ctrl", "Ctrl" ).replace ( "alt", "Alt" ).replace ( "+", " + " );
            const auto binding = keys.value ( action.id );
            badges[ action.id ]->setText ( !connected ? preferred : binding.isEmpty () ? "未分配" : binding );
        }
    };
    connect ( this, &GlobalKeys::changed, panel, refresh );
    refresh ();
    return panel;
}
