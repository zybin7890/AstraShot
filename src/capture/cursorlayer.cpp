// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "cursorlayer.h"

#include "screengrab.h"

#ifdef Q_OS_WIN
#include <cstring>
#include <QGuiApplication>
#include <QScopeGuard>
#include <QScreen>
#include <QtCore/qt_windows.h>

CursorLayer CursorLayer::capture ( QScreen* screen, const QImage& frame )
{
    return captureArea ( ScreenGrab::geometry ( screen ), frame );
}
CursorLayer CursorLayer::captureArea ( QRect desktopPixels, const QImage& frame )
{
    if ( frame.isNull () || frame.size () != desktopPixels.size () || QGuiApplication::platformName () != "windows" )
        return {};
    CURSORINFO info{};
    info.cbSize = sizeof info;
    if ( !GetCursorInfo ( &info ) || info.flags != CURSOR_SHOWING || !info.hCursor )
        return {};
    return render (
        quintptr ( info.hCursor ),
        QPoint ( info.ptScreenPos.x, info.ptScreenPos.y ) - desktopPixels.topLeft (),
        frame
    );
}

CursorLayer CursorLayer::render ( quintptr cursor, QPoint point, const QImage& frame )
{
    const auto handle = reinterpret_cast<HCURSOR> ( cursor );
    ICONINFO   icon{};
    if ( !handle || frame.isNull () || !GetIconInfo ( handle, &icon ) )
        return {};
    const auto release = qScopeGuard (
        [ & ]
        {
            if ( icon.hbmMask )
                DeleteObject ( icon.hbmMask );
            if ( icon.hbmColor )
                DeleteObject ( icon.hbmColor );
        }
    );
    BITMAP bitmap{};
    if ( !GetObjectW ( icon.hbmColor ? icon.hbmColor : icon.hbmMask, sizeof bitmap, &bitmap ) )
        return {};
    // A monochrome cursor stores the AND and XOR masks one above the other.
    const QSize  size ( bitmap.bmWidth, icon.hbmColor ? bitmap.bmHeight : bitmap.bmHeight / 2 );
    const QPoint origin = point - QPoint ( int ( icon.xHotspot ), int ( icon.yHotspot ) );
    const QRect  clip   = frame.rect ().intersected ( QRect ( origin, size ) );
    if ( clip.isEmpty () )
        return {};
    auto layer = frame.copy ( clip ).convertToFormat ( QImage::Format_ARGB32_Premultiplied );
    if ( layer.isNull () )
        return {};
    layer.setDevicePixelRatio ( 1 );

    const auto dc = CreateCompatibleDC ( nullptr );
    if ( !dc )
        return {};
    const auto freeDC = qScopeGuard (
        [ dc ]
        {
            DeleteDC ( dc );
        }
    );
    BITMAPINFO surface{};
    surface.bmiHeader.biSize     = sizeof ( BITMAPINFOHEADER );
    surface.bmiHeader.biWidth    = clip.width ();
    surface.bmiHeader.biHeight   = -clip.height ();
    surface.bmiHeader.biPlanes   = 1;
    surface.bmiHeader.biBitCount = 32;
    void*      pixels            = nullptr;
    const auto backing           = CreateDIBSection ( dc, &surface, DIB_RGB_COLORS, &pixels, nullptr, 0 );
    if ( !backing )
        return {};
    const auto previous = SelectObject ( dc, backing );
    const auto restore  = qScopeGuard (
        [ & ]
        {
            SelectObject ( dc, previous );
            DeleteObject ( backing );
        }
    );
    if ( !previous )
        return {};
    // Let Windows resolve shadows and inverse-video pixels against exactly
    // the original background. Keep the unmodified screenshot untouched.
    std::memcpy ( pixels, layer.constBits (), size_t ( layer.sizeInBytes () ) );
    const auto offset = origin - clip.topLeft ();
    if ( !DrawIconEx (
             dc,
             offset.x (),
             offset.y (),
             handle,
             size.width (),
             size.height (),
             0,
             nullptr,
             DI_NORMAL | DI_NOMIRROR
         ) )
        return {};
    GdiFlush ();
    auto       out = reinterpret_cast<QRgb*> ( layer.bits () );
    const auto src = static_cast<const QRgb*> ( pixels );
    for ( qsizetype i = 0; i < qsizetype ( clip.width () ) * clip.height (); ++i )
    {
        const auto result = src[ i ] | 0xff000000u;
        out[ i ]          = result == ( out[ i ] | 0xff000000u ) ? 0 : result;
    }
    return { layer, clip.topLeft () };
}
#else
CursorLayer CursorLayer::capture ( QScreen*, const QImage& )
{
    return {};
}
CursorLayer CursorLayer::captureArea ( QRect, const QImage& )
{
    return {};
}
#endif
