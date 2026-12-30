#include "screencast.h"

#include "capture.h"

#include <QCursor>
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QPixmap>
#include <QUuid>

namespace
{
const QString desktop    = "org.freedesktop.portal.Desktop";
const QString endpoint   = "/org/freedesktop/portal/desktop";
const QString api        = "org.freedesktop.portal.ScreenCast";
const QString requestApi = "org.freedesktop.portal.Request";
const QString sessionApi = "org.freedesktop.portal.Session";
QString       token ()
{
    return "astra_cast_" + QUuid::createUuid ().toString ( QUuid::Id128 );
}
} // namespace

ScreenStream::ScreenStream ( QObject* parent )
    : QObject ( parent )
{
    timeout.setSingleShot ( true );
    connect (
        &timeout,
        &QTimer::timeout,
        this,
        [ this ]
        {
            fail ( reader ? "未收到视频帧。请检查 PipeWire 与 KDE 屏幕共享。" : "屏幕共享请求超时。" );
        }
    );
    connect (
        &poll,
        &QTimer::timeout,
        this,
        [ this ]
        {
            QString error;
            auto    frame = reader->pull ( error );
            if ( !error.isEmpty () )
                return fail ( error );
            if ( frame.isNull () )
                return;
            poll.stop ();
            timeout.stop ();
            latest = frame;
            emit ready ( frame );
        }
    );
}
ScreenStream::~ScreenStream ()
{
    stop ();
}

bool ScreenStream::beginSelected ( QSize requestedFrame )
{
    if ( active || requestedFrame.isEmpty () || !Capture::directScreen () || Capture::usesPortal () )
        return false;
    auto* monitor = QGuiApplication::screenAt ( QCursor::pos () );
    if ( !monitor )
        monitor = QGuiApplication::primaryScreen ();
    if ( !monitor )
        return false;
#ifdef Q_OS_WIN
    desk = DesktopCapture::matching ( monitor, requestedFrame );
    if ( desk.bounds.size () != requestedFrame || !desk.valid () )
        return false;
#else
    if ( monitor->size () * monitor->devicePixelRatio () != requestedFrame )
        return false;
#endif
    screen = monitor;
    active = true;
    return true;
}

void ScreenStream::begin ( bool includePointer, QSize requestedFrame )
{
#ifndef Q_OS_WIN
    Q_UNUSED ( requestedFrame );
#endif
    if ( active )
        return;
    active = true;
    if ( !Capture::usesPortal () )
    {
        if ( !Capture::directScreen () )
            return fail ( "当前图形会话不支持录屏。" );
        screen = QGuiApplication::screenAt ( QCursor::pos () );
        if ( !screen )
            screen = QGuiApplication::primaryScreen ();
#ifdef Q_OS_WIN
        desk = DesktopCapture::matching ( screen, requestedFrame );
#endif
        QString error;
        auto    frame = next ( error );
        if ( !error.isEmpty () )
            return fail ( error );
        emit ready ( frame );
        return;
    }
    if ( !bus.isConnected () || !bus.connectionCapabilities ().testFlag ( QDBusConnection::UnixFileDescriptorPassing ) )
        return fail ( "会话总线不支持传递 PipeWire 连接。" );
    timeout.start ( 180000 );
    auto msg = QDBusMessage::createMethodCall ( desktop, endpoint, "org.freedesktop.DBus.Properties", "GetAll" );
    msg << api;
    auto watcher = new QDBusPendingCallWatcher ( bus.asyncCall ( msg ), this );
    connect (
        watcher,
        &QDBusPendingCallWatcher::finished,
        this,
        [ this, includePointer ] ( auto* w )
        {
            QDBusPendingReply<QVariantMap> reply = *w;
            w->deleteLater ();
            if ( !active )
                return;
            if ( reply.isError () )
                return fail ( "无法查询桌面录屏门户。\n" + reply.error ().message () );
            auto props  = reply.value ();
            sourceTypes = props.value ( "AvailableSourceTypes", 3 ).toUInt () & 3u;
            if ( !sourceTypes )
                return fail ( "当前桌面不支持共享屏幕或窗口。" );
            const uint modes = props.value ( "AvailableCursorModes" ).toUInt ();
            // The portal default is Hidden. Keep recording's original embedded
            // cursor, but avoid duplicating it across scroll seams where possible.
            withPointer = ( includePointer || !( modes & 1u ) ) && ( modes & 2u );
            ask ( "CreateSession", { { "session_handle_token", token () } } );
        }
    );
}
void ScreenStream::fail ( QString reason )
{
    if ( !active )
        return;
    stop ();
    emit interrupted ( reason );
}
bool ScreenStream::subscribe ( const QString& path )
{
    if ( !request.isEmpty () )
        bus.disconnect ( desktop, request, requestApi, "Response", this, SLOT ( response ( uint, QVariantMap ) ) );
    request = path;
    return request.isEmpty ()
        || bus.connect ( desktop, path, requestApi, "Response", this, SLOT ( response ( uint, QVariantMap ) ) );
}

void ScreenStream::ask ( const QString& method, QVariantMap options )
{
    stage                  = method;
    auto          key      = token ();
    const QString expected = endpoint + "/request/" + bus.baseService ().mid ( 1 ).replace ( '.', '_' ) + "/" + key;
    if ( !subscribe ( expected ) )
        return fail ( "无法订阅屏幕共享授权结果。" );
    auto msg = QDBusMessage::createMethodCall ( desktop, endpoint, api, method );
    if ( method != "CreateSession" )
        msg << QVariant::fromValue ( QDBusObjectPath ( session ) );
    if ( method == "Start" )
        msg << QString ();
    options.insert ( "handle_token", key );
    msg << options;
    auto watcher = new QDBusPendingCallWatcher ( bus.asyncCall ( msg ), this );
    connect (
        watcher,
        &QDBusPendingCallWatcher::finished,
        this,
        [ this, expected ] ( auto* w )
        {
            QDBusPendingReply<QDBusObjectPath> reply = *w;
            w->deleteLater ();
            if ( !active || request != expected )
                return;
            if ( reply.isError () )
                return fail ( "桌面录屏门户请求失败。\n" + reply.error ().message () );
            auto actual = reply.value ().path ();
            if ( actual != expected && ( actual.isEmpty () || !subscribe ( actual ) ) )
                fail ( "桌面门户未返回有效请求。" );
        }
    );
}

void ScreenStream::response ( uint code, const QVariantMap& result )
{
    if ( !active || request.isEmpty () || ( calledFromDBus () && message ().path () != request ) )
        return;
    subscribe ( {} );
    if ( code != 0 )
        return fail ( code == 1 ? QString () : "桌面拒绝或中止了屏幕共享。" );
    if ( stage == "CreateSession" )
    {
        session = result.value ( "session_handle" ).toString ();
        if ( !session.startsWith ( endpoint + "/session/" ) )
        {
            session.clear ();
            return fail ( "无效的共享会话。" );
        }
        if ( !bus.connect ( desktop, session, sessionApi, "Closed", this, SLOT ( closed ( QVariantMap ) ) ) )
            return fail ( "无法监听屏幕共享状态。" );
        QVariantMap options{ { "types", sourceTypes }, { "multiple", false } };
        if ( withPointer )
            options.insert ( "cursor_mode", 2u );
        ask ( "SelectSources", options );
    }
    else if ( stage == "SelectSources" )
    {
        ask ( "Start" );
    }
    else if ( stage == "Start" )
    {
        const auto streams = result.value ( "streams" ).value<QDBusArgument> ();
        if ( streams.currentSignature () != "a(ua{sv})" )
            return fail ( "系统没有返回可用的屏幕画面。" );
        uint        node = 0;
        QVariantMap props;
        streams.beginArray ();
        if ( !streams.atEnd () )
        {
            streams.beginStructure ();
            streams >> node >> props;
            streams.endStructure ();
        }
        streams.endArray ();
        if ( !node )
            return fail ( "屏幕共享节点不可用。" );
        openRemote ( node, props.value ( "pipewire-serial" ).toULongLong () );
    }
}

void ScreenStream::openRemote ( uint node, quint64 serial )
{
    auto msg = QDBusMessage::createMethodCall ( desktop, endpoint, api, "OpenPipeWireRemote" );
    msg << QVariant::fromValue ( QDBusObjectPath ( session ) ) << QVariantMap ();
    auto watcher = new QDBusPendingCallWatcher ( bus.asyncCall ( msg ), this );
    connect (
        watcher,
        &QDBusPendingCallWatcher::finished,
        this,
        [ this, node, serial ] ( auto* w )
        {
            QDBusPendingReply<QDBusUnixFileDescriptor> reply = *w;
            w->deleteLater ();
            if ( !active )
                return;
            if ( reply.isError () )
                return fail ( "无法打开 PipeWire 连接。\n" + reply.error ().message () );
            remote = reply.value ();
            if ( !remote.isValid () )
                return fail ( "未获得授权的 PipeWire 连接。" );
            QString error;
            reader = PipeReader::open ( remote.fileDescriptor (), node, serial, error );
            if ( !reader )
                return fail ( error );
            timeout.start ( 15000 );
            poll.start ( 30 );
        }
    );
}

QImage ScreenStream::next ( QString& error )
{
    if ( !active )
    {
        error = "共享已结束。";
        return {};
    }
    if ( reader )
    {
        auto frame = reader->pull ( error );
        // Compositors can omit unchanged frames. Preserve the last image at
        // the encoder's fixed frame rate until the next change or EOS.
        if ( !frame.isNull () )
            latest = frame;
        return latest;
    }
    if ( screen )
    {
#ifdef Q_OS_WIN
        auto frame = desk.read ();
#else
        auto frame = screen->grabWindow ( 0 ).toImage ();
#endif
        if ( !frame.isNull () )
        {
            frame.setDevicePixelRatio ( 1 );
            return frame;
        }
    }
    error = "未能读取当前屏幕。";
    return {};
}

QRect logicalCaptureRect ( const QRect& pixels, QSize full, QSize size, qreal dpi )
{
    // QScreen takes logical coordinates. Only use a subregion when all four
    // edges map to integral screen pixels. Fractional positions are covered by
    // expanding to the next four logical pixels, never by rescaling the image.
    if ( pixels.size () != full && dpi >= 1 && qFuzzyCompare ( 4 * dpi, qreal ( qRound ( 4 * dpi ) ) )
         && size * dpi == full )
    {
        const int   left   = qFloor ( pixels.x () / ( 4 * dpi ) ) * 4;
        const int   top    = qFloor ( pixels.y () / ( 4 * dpi ) ) * 4;
        const int   right  = qMin ( size.width (), qCeil ( ( pixels.right () + 1 ) / ( 4 * dpi ) ) * 4 );
        const int   bottom = qMin ( size.height (), qCeil ( ( pixels.bottom () + 1 ) / ( 4 * dpi ) ) * 4 );
        const QRect capture ( left, top, right - left, bottom - top );
        return capture;
    }
    return {};
}

QImage ScreenStream::nextRegion ( const QRect& pixels, QSize full, QString& error )
{
    if ( !active || !screen || !QRect ( QPoint (), full ).contains ( pixels ) )
    {
        error = "屏幕或选区已经改变。";
        return {};
    }
#ifdef Q_OS_WIN
    if ( desk.bounds.size () != full )
    {
        error = "屏幕布局已改变，请重新选择截图区域。";
        return {};
    }
    auto frame = desk.read ( pixels );
    if ( frame.isNull () )
        error = "未能读取原屏幕选区，请重新选择。";
    return frame;
#else
    const auto dpi     = screen->devicePixelRatio ();
    const auto capture = logicalCaptureRect ( pixels, full, screen->size (), dpi );
    if ( !capture.isEmpty () )
    {
        auto image =
            screen->grabWindow ( 0, capture.x (), capture.y (), capture.width (), capture.height () ).toImage ();
        const auto part = pixels.translated ( -( capture.topLeft () * dpi ) );
        if ( !image.isNull () && image.size () == capture.size () * dpi && image.rect ().contains ( part ) )
        {
            image.setDevicePixelRatio ( 1 );
            return image.rect () == part ? image : image.copy ( part );
        }
    }
    const auto frame = next ( error );
    if ( frame.size () != full )
    {
        if ( error.isEmpty () )
            error = "共享画面尺寸变化，已结束本次拼接。";
        return {};
    }
    return pixels.size () == full ? frame : frame.copy ( pixels );
#endif
}

void ScreenStream::closed ( const QVariantMap& )
{
    session.clear ();
    fail ( "系统已结束屏幕共享。" );
}
void ScreenStream::stop ()
{
    if ( !active )
        return;
    active = false;
    timeout.stop ();
    poll.stop ();
    if ( !request.isEmpty () )
    {
        bus.send ( QDBusMessage::createMethodCall ( desktop, request, requestApi, "Close" ) );
        subscribe ( {} );
    }
    if ( !session.isEmpty () )
    {
        bus.disconnect ( desktop, session, sessionApi, "Closed", this, SLOT ( closed ( QVariantMap ) ) );
        bus.send ( QDBusMessage::createMethodCall ( desktop, session, sessionApi, "Close" ) );
        session.clear ();
    }
    reader.reset ();
    remote = QDBusUnixFileDescriptor ();
    latest = {};
    screen.clear ();
#ifdef Q_OS_WIN
    desk = {};
#endif
}
