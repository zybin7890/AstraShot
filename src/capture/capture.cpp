#include "capture.h"

#include "desktopcapture.h"
#include "profile.h"
#include "screencast.h"
#include "screengrab.h"

#include <QCursor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QOperatingSystemVersion>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QWidget>
#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>
#endif

namespace
{
const QString portal     = "org.freedesktop.portal.Desktop";
const QString endpoint   = "/org/freedesktop/portal/desktop";
const QString requestApi = "org.freedesktop.portal.Request";
} // namespace

DesktopCapture DesktopCapture::current ( QScreen* monitor, bool extend )
{
    if ( !monitor )
        return {};
    DesktopCapture result;
    const auto     screens = extend ? QGuiApplication::screens () : QList<QScreen*>{ monitor };
    for ( auto screen : screens )
    {
        const auto area = ScreenGrab::geometry ( screen );
        if ( area.isEmpty () )
            return {};
        result.parts << Part{ screen, area };
        result.bounds = result.bounds.united ( area );
    }
    return result;
}
DesktopCapture DesktopCapture::matching ( QScreen* monitor, QSize frame )
{
    if ( !frame.isEmpty () )
    {
        auto desk = current ( monitor );
        if ( desk.bounds.size () == frame )
            return desk;
    }
    return current ( monitor, false );
}
bool DesktopCapture::performance ()
{
#ifdef Q_OS_WIN
    if ( QGuiApplication::platformName () != "windows" )
        return false;
    const auto                    mode = PixProfile::values ().value ( "Screenshot.Screenshot mode" ).toInt ( 2 );
    const QOperatingSystemVersion minimum ( QOperatingSystemVersion::Windows, 10, 0, 19041 );
    if ( QOperatingSystemVersion::current () < minimum )
        return false;
    return mode == 1 || ( mode == 2 && !GetSystemMetrics ( SM_REMOTESESSION ) );
#else
    return false;
#endif
}
QRect DesktopCapture::local ( QScreen* monitor ) const
{
    for ( const auto& part : parts )
        if ( monitor && part.screen == monitor )
            return part.pixels.translated ( -bounds.topLeft () );
    return {};
}
QRect DesktopCapture::select ( QSize size, QRect previous, QScreen* pointerDisplay ) const
{
    const QRect all ( {}, size );
    if ( !spans ( size ) )
        return all;
    const auto here = local ( pointerDisplay );
    return here.isEmpty () || previous == here ? all : here;
}
bool DesktopCapture::valid () const
{
    if ( parts.isEmpty () || bounds.isEmpty () )
        return false;
    if ( parts.size () > 1 && parts.size () != QGuiApplication::screens ().size () )
        return false;
    for ( const auto& part : parts )
        if ( !part.screen || ScreenGrab::geometry ( part.screen ) != part.pixels )
            return false;
    return true;
}

namespace
{
QImage readMonitor ( QScreen* monitor, QRect bounds, QRect area )
{
    // Windows takes logical offsets from the monitor. The offscreen Qt
    // compositor instead addresses all synthetic windows in one global space.
    if ( QGuiApplication::platformName () == "offscreen" )
        return monitor->grabWindow ( 0, area.x (), area.y (), area.width (), area.height () ).toImage ();

    const auto local   = area.translated ( -bounds.topLeft () );
    const auto dpi     = monitor->devicePixelRatio ();
    const auto capture = logicalCaptureRect ( local, bounds.size (), monitor->size (), dpi );
    if ( !capture.isEmpty () )
    {
        auto frame =
            monitor->grabWindow ( 0, capture.x (), capture.y (), capture.width (), capture.height () ).toImage ();
        const auto section = local.translated ( -( capture.topLeft () * dpi ) );
        if ( frame.size () == capture.size () * dpi && frame.rect ().contains ( section ) )
            return frame.rect () == section ? frame : frame.copy ( section );
    }
    auto frame = monitor->grabWindow ( 0 ).toImage ();
    if ( frame.size () != bounds.size () )
        return {};
    return local == frame.rect () ? frame : frame.copy ( local );
}
} // namespace
QImage DesktopCapture::read ( QRect region ) const
{
    if ( !valid () )
        return {};
    const auto area = region.isNull () ? bounds : region.translated ( bounds.topLeft () );
    if ( !bounds.contains ( area ) || qint64 ( area.width () ) * area.height () > 128LL * 1024 * 1024 )
        return {};
    if ( performance () )
    {
        auto result = ScreenGrab::read ( area );
        if ( !result.isNull () )
        {
            if ( parts.size () > 1 )
            {
                QRegion gaps ( area );
                for ( const auto& part : parts )
                    gaps -= part.pixels;
                if ( !gaps.isEmpty () )
                {
                    QPainter painter ( &result );
                    for ( const auto& gap : gaps )
                        painter.fillRect ( gap.translated ( -area.topLeft () ), Qt::black );
                }
            }
            return result;
        }
    }
    QImage result;
    for ( const auto& part : parts )
    {
        const auto section = part.pixels.intersected ( area );
        if ( section.isEmpty () )
            continue;
        auto frame = readMonitor ( part.screen, part.pixels, section );
        if ( frame.isNull () || frame.size () != section.size () )
            return {};
        frame.setDevicePixelRatio ( 1 );
        if ( section == area )
            return frame;
        if ( result.isNull () )
        {
            result = QImage ( area.size (), QImage::Format_RGB32 );
            if ( result.isNull () )
                return {};
            result.fill ( Qt::black );
        }
        QPainter painter ( &result );
        painter.drawImage ( section.topLeft () - area.topLeft (), frame );
    }
    return result;
}
CursorLayer DesktopCapture::cursor ( QScreen* monitor, const QImage& frame ) const
{
    if ( frame.size () != bounds.size () || local ( monitor ).isEmpty () )
        return {};
    return CursorLayer::captureArea ( bounds, frame );
}
void DesktopCapture::show ( QWidget* editor ) const
{
    if ( parts.size () < 2 || !valid () )
    {
        editor->showFullScreen ();
        return;
    }
#ifdef Q_OS_WIN
    if ( QGuiApplication::platformName () == "windows" )
    {
        // A single native, frameless editor can cover monitors with different
        // scale factors. Qt fullscreen is constrained to just one monitor.
        const auto handle = reinterpret_cast<HWND> ( editor->winId () );
        editor->show ();
        if ( !SetWindowPos (
                 handle,
                 HWND_TOPMOST,
                 bounds.x (),
                 bounds.y (),
                 bounds.width (),
                 bounds.height (),
                 SWP_SHOWWINDOW | SWP_NOACTIVATE
             ) )
            editor->showFullScreen ();
        return;
    }
#endif
    editor->setGeometry ( bounds );
    editor->show ();
}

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
#ifdef Q_OS_WIN
        auto desk  = DesktopCapture::current ( screen );
        auto frame = desk.read ();
        if ( frame.isNull () && screen )
        {
            // A disconnected secondary monitor must not prevent a single
            // monitor capture. Never substitute a different monitor silently.
            desk  = DesktopCapture::current ( screen, false );
            frame = desk.read ();
        }
        cursor = desk.cursor ( screen, frame );
#else
        QImage frame = screen ? screen->grabWindow ( 0 ).toImage () : QImage ();
        cursor       = CursorLayer::capture ( screen, frame );
#endif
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
