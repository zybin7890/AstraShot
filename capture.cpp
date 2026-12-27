#include "capture.h"

#include <QCursor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QUuid>

namespace
{
const QString portal     = "org.freedesktop.portal.Desktop";
const QString endpoint   = "/org/freedesktop/portal/desktop";
const QString requestApi = "org.freedesktop.portal.Request";
} // namespace

bool Capture::usesPortal ()
{
#ifdef Q_OS_WIN
    return false;
#else
    return QGuiApplication::platformName ().startsWith ( "wayland" )
        || qEnvironmentVariable ( "XDG_SESSION_TYPE" ) == "wayland" || qEnvironmentVariableIsSet ( "WAYLAND_DISPLAY" );
#endif
}

bool Capture::directScreen ()
{
    const auto platform = QGuiApplication::platformName ();
    return !usesPortal () && ( platform == "xcb" || platform == "windows" );
}

bool Capture::listen ( const QString& next )
{
    auto bus = QDBusConnection::sessionBus ();
    if ( !path.isEmpty () )
        bus.disconnect ( portal, path, requestApi, "Response", this, SLOT ( response ( uint, QVariantMap ) ) );
    path = next;
    return path.isEmpty ()
        || bus.connect ( portal, path, requestApi, "Response", this, SLOT ( response ( uint, QVariantMap ) ) );
}

void Capture::finish ( QImage image, const QString& error )
{
    if ( !path.isEmpty () )
        listen ( {} );
    if ( !image.isNull () )
        image.setDevicePixelRatio ( 1 );
    emit finished ( image, error );
}

void Capture::request ()
{
    if ( !path.isEmpty () )
        return;
    const auto id = ++generation;
    if ( !usesPortal () )
    {
        auto screen = QGuiApplication::screenAt ( QCursor::pos () );
        if ( !screen )
            screen = QGuiApplication::primaryScreen ();
        QImage frame = screen ? screen->grabWindow ( 0 ).toImage () : QImage ();
        finish ( frame, frame.isNull () ? "无法读取当前屏幕。请检查图形会话。" : "" );
        return;
    }
    auto       bus      = QDBusConnection::sessionBus ();
    const auto token    = "astrashot_" + QUuid::createUuid ().toString ( QUuid::Id128 );
    const auto expected = endpoint + "/request/" + bus.baseService ().mid ( 1 ).replace ( '.', '_' ) + "/" + token;
    if ( !bus.isConnected () || !listen ( expected ) )
    {
        finish ( {}, "无法连接桌面会话总线，请检查 D-Bus 与 KDE 截图门户。" );
        return;
    }
    auto msg = QDBusMessage::createMethodCall ( portal, endpoint, "org.freedesktop.portal.Screenshot", "Screenshot" );
    // The portal owns permission in both modes. Let our editor select the area
    // by default. KDE's customization window can otherwise be in the capture.
    const bool customize = QSettings ().value ( "portalOptions", false ).toBool ();
    msg << QString () << QVariantMap{ { "handle_token", token }, { "interactive", customize } };
    auto watcher = new QDBusPendingCallWatcher ( bus.asyncCall ( msg ), this );
    connect (
        watcher,
        &QDBusPendingCallWatcher::finished,
        this,
        [ this, expected, id ] ( auto* w )
        {
            QDBusPendingReply<QDBusObjectPath> reply = *w;
            w->deleteLater ();
            if ( id != generation || path != expected )
                return;
            if ( reply.isError () )
            {
                finish ( {}, "KDE 截图请求失败，请检查 xdg-desktop-portal-kde。\n" + reply.error ().message () );
            }
            else if (
                auto actual = reply.value ().path (); actual != path && ( actual.isEmpty () || !listen ( actual ) )
            )
            {
                finish ( {}, "无法接收桌面门户的截图结果。" );
            }
        }
    );
    QTimer::singleShot (
        180000,
        this,
        [ this, id ]
        {
            if ( id != generation || path.isEmpty () )
                return;
            QDBusConnection::sessionBus ().send (
                QDBusMessage::createMethodCall ( portal, path, requestApi, "Close" )
            );
            finish ( {}, "截图请求已超时。" );
        }
    );
}

void Capture::response ( uint code, const QVariantMap& result )
{
    if ( path.isEmpty () )
        return;
    if ( code == 1 )
        return finish ();
    if ( code )
        return finish ( {}, "桌面门户未能完成截图。" );
    const QUrl uri ( result.value ( "uri" ).toString () );
    QImage     frame;
    if ( !uri.isLocalFile () || !frame.load ( uri.toLocalFile () ) )
        return finish ( {}, "无法读取桌面门户返回的图片。" );
    finish ( frame );
}
