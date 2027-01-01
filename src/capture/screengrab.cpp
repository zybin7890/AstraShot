// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "screengrab.h"

#include <QGuiApplication>
#include <QScreen>

#ifdef Q_OS_WIN
#include <QScopeGuard>
#include <QtCore/qt_windows.h>

namespace
{
QImage copyPixels ( HDC source, const QRect& area )
{
    if ( !source || area.isEmpty () || qint64 ( area.width () ) * area.height () > 128LL * 1024 * 1024 )
        return {};
    const auto memory = CreateCompatibleDC ( source );
    if ( !memory )
        return {};
    const auto release = qScopeGuard (
        [ memory ]
        {
            DeleteDC ( memory );
        }
    );
    BITMAPINFO info{};
    auto&      header = info.bmiHeader;
    header.biSize     = sizeof header;
    header.biWidth    = area.width ();
    header.biHeight   = -area.height ();
    header.biPlanes   = 1;
    header.biBitCount = 32;
    void*      data   = nullptr;
    const auto bitmap = CreateDIBSection ( source, &info, DIB_RGB_COLORS, &data, nullptr, 0 );
    if ( !bitmap )
        return {};
    auto discard = qScopeGuard (
        [ bitmap ]
        {
            DeleteObject ( bitmap );
        }
    );
    const auto previous = SelectObject ( memory, bitmap );
    if ( !previous )
        return {};
    const bool copied =
        BitBlt ( memory, 0, 0, area.width (), area.height (), source, area.x (), area.y (), SRCCOPY | CAPTUREBLT )
        && GdiFlush ();
    SelectObject ( memory, previous );
    if ( !copied )
        return {};

    // The unused byte in a BI_RGB DIB has no defined alpha. Qt expects
    // RGB32 pixels to be opaque, including after conversion for PNG export.
    auto       pixels = static_cast<QRgb*> ( data );
    const auto count  = area.width () * area.height ();
    for ( int i = 0; i < count; ++i )
        pixels[ i ] |= 0xff000000u;

    // The image owns the DIB until the last implicitly shared copy goes
    // away. There is no intermediate QPixmap or second full-sized buffer.
    QImage frame (
        static_cast<uchar*> ( data ),
        area.width (),
        area.height (),
        area.width () * 4,
        QImage::Format_RGB32,
        [] ( void* handle )
        {
            DeleteObject ( static_cast<HBITMAP> ( handle ) );
        },
        bitmap
    );
    if ( !frame.isNull () )
        discard.dismiss ();
    return frame;
}
} // namespace
#endif

QRect ScreenGrab::geometry ( QScreen* screen )
{
    if ( !screen )
        return {};
    const auto origin = screen->geometry ().topLeft ();
#ifdef Q_OS_WIN
    if ( QGuiApplication::platformName () == "windows" )
    {
        const auto  display = MonitorFromPoint ( POINT{ origin.x (), origin.y () }, MONITOR_DEFAULTTONULL );
        MONITORINFO info{};
        info.cbSize = sizeof info;
        if ( !display || !GetMonitorInfoW ( display, &info ) )
            return {};
        const auto r = info.rcMonitor;
        return { int ( r.left ), int ( r.top ), int ( r.right - r.left ), int ( r.bottom - r.top ) };
    }
#endif
    return { origin, screen->size () * screen->devicePixelRatio () };
}

QImage ScreenGrab::read ( const QRect& desktopPixels )
{
#ifdef Q_OS_WIN
    if ( QGuiApplication::platformName () != "windows" )
        return {};
    const QRect desktop (
        GetSystemMetrics ( SM_XVIRTUALSCREEN ),
        GetSystemMetrics ( SM_YVIRTUALSCREEN ),
        GetSystemMetrics ( SM_CXVIRTUALSCREEN ),
        GetSystemMetrics ( SM_CYVIRTUALSCREEN )
    );
    if ( !desktop.contains ( desktopPixels ) )
        return {};
    const auto source = GetDC ( nullptr );
    if ( !source )
        return {};
    const auto release = qScopeGuard (
        [ source ]
        {
            ReleaseDC ( nullptr, source );
        }
    );
    return copyPixels ( source, desktopPixels );
#else
    Q_UNUSED ( desktopPixels );
    return {};
#endif
}
