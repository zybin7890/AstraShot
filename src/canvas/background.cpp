// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "background.h"

#include <algorithm>
#include <array>
#include <QPainter>
#include <QPen>
#include <vector>

namespace
{
int distance ( QRgb a, QRgb b )
{
    return std::max (
        { std::abs ( qRed ( a ) - qRed ( b ) ),
            std::abs ( qGreen ( a ) - qGreen ( b ) ),
            std::abs ( qBlue ( a ) - qBlue ( b ) ) }
    );
}

QRgb blend ( QRgb a, QRgb b, int t )
{
    const int s = 256 - t;
    return qRgb (
        ( qRed ( a ) * s + qRed ( b ) * t + 128 ) >> 8,
        ( qGreen ( a ) * s + qGreen ( b ) * t + 128 ) >> 8,
        ( qBlue ( a ) * s + qBlue ( b ) * t + 128 ) >> 8
    );
}

// A small patch at each corner is less sensitive than one pixel to frame
// borders, dust, JPEG ringing and antialiased outlines.
QRgb corner ( const QImage& source, int x, int y, int n )
{
    std::array<int, 81> r, g, b;
    int                 count = 0;
    for ( int row = y; row < y + n; ++row )
        for ( int col = x; col < x + n; ++col )
        {
            const QRgb p = source.pixel ( col, row );
            if ( !qAlpha ( p ) )
                continue;
            r[ count ]   = qRed ( p );
            g[ count ]   = qGreen ( p );
            b[ count++ ] = qBlue ( p );
        }
    if ( !count )
        return 0;
    auto median = [ count ] ( auto& values )
    {
        auto middle = values.begin () + count / 2;
        std::nth_element ( values.begin (), middle, values.begin () + count );
        return *middle;
    };
    return qRgb ( median ( r ), median ( g ), median ( b ) );
}

struct Model
{
    QRgb nw = 0, ne = 0, sw = 0, se = 0;
    bool solid = true;

    QRgb at ( int x, int y ) const
    {
        return solid ? nw : blend ( blend ( nw, ne, x ), blend ( sw, se, x ), y );
    }
};

// Choose a uniform background or a smooth gradient using the border as
// evidence. A subject touching one corner must not bias the entire mask.
Model estimate ( const QImage& source )
{
    const int   w = source.width (), h = source.height ();
    const int   n = qBound ( 1, qMin ( w, h ) / 40, 9 );
    const Model gradient{
        corner ( source, 0, 0, n ),
        corner ( source, w - n, 0, n ),
        corner ( source, 0, h - n, n ),
        corner ( source, w - n, h - n, n ),
        false
    };
    std::array<QRgb, 132> border;
    int                   count = 0, transparent = 0;
    for ( int i = 0; i <= 32; ++i )
    {
        const int x = ( w - 1 ) * i / 32, y = ( h - 1 ) * i / 32;
        for (
            QRgb value :
            { source.pixel ( x, 0 ), source.pixel ( x, h - 1 ), source.pixel ( 0, y ), source.pixel ( w - 1, y ) }
        )
        {
            border[ count++ ] = value;
            transparent += qAlpha ( value ) == 0;
        }
    }
    if ( transparent * 2 >= count )
        return {}; // Already cut out. Do not remove visible edge colours a second time.
    int   score = -1;
    Model uniform;
    for ( QRgb candidate : border )
    {
        if ( !qAlpha ( candidate ) )
            continue;
        int support = 0;
        for ( QRgb p : border )
            if ( qAlpha ( p ) )
                support += qMax ( 0, 32 - distance ( p, candidate ) );
        if ( score < support )
        {
            uniform.nw = candidate;
            score      = support;
        }
    }
    if ( score > count * 30 || !gradient.nw || !gradient.ne || !gradient.sw || !gradient.se )
        return uniform;
    int gain = 0;
    for ( int i = 0; i < count; ++i )
    {
        if ( !qAlpha ( border[ i ] ) )
            continue;
        const int t = i / 4 * 8;
        const int x = i % 4 < 2 ? t : ( i % 4 - 2 ) * 256;
        const int y = i % 4 < 2 ? i % 4 * 256 : t;
        gain += qMin ( 48, distance ( uniform.nw, border[ i ] ) )
              - qMin ( 48, distance ( gradient.at ( x, y ), border[ i ] ) );
    }
    return gain > 3 * count ? gradient : uniform;
}

// Where a one-pixel edge is a mixture of the neighbouring foreground and
// background, estimate the original coverage before the matte was flattened.
// Keep genuine detail when the colour does not lie on that line.
QRgb edge ( const QImage& image, const QImage& alpha, int x, int y )
{
    const QRgb mixed = image.pixel ( x, y );
    if ( qAlpha ( mixed ) != 255 )
        return 0;
    for ( const QPoint step : { QPoint ( 1, 0 ), QPoint ( -1, 0 ), QPoint ( 0, 1 ), QPoint ( 0, -1 ) } )
    {
        const QPoint p ( x, y ), bg = p - step, fg = p + step;
        if ( alpha.constScanLine ( bg.y () )[ bg.x () ] != 0 || alpha.constScanLine ( fg.y () )[ fg.x () ] != 255 )
            continue;
        const auto paper = image.pixel ( bg ), ink = image.pixel ( fg );
        if ( qAlpha ( paper ) != 255 || qAlpha ( ink ) != 255 )
            continue;
        const int r = qRed ( ink ) - qRed ( paper ), g = qGreen ( ink ) - qGreen ( paper );
        const int b      = qBlue ( ink ) - qBlue ( paper );
        const int length = r * r + g * g + b * b;
        if ( length < 64 * 64 )
            continue;
        const int dot = r * ( qRed ( mixed ) - qRed ( paper ) ) + g * ( qGreen ( mixed ) - qGreen ( paper ) )
                      + b * ( qBlue ( mixed ) - qBlue ( paper ) );
        const int t   = ( dot * 255 + length / 2 ) / length;
        if ( t <= 0 || t >= 255 || distance ( blend ( paper, ink, t ), mixed ) > 5 )
            continue;
        return qRgba ( qRed ( ink ), qGreen ( ink ), qBlue ( ink ), t );
    }
    return 0;
}
} // namespace

QImage Background::mask ( const QImage& image, int strength, QColor sample )
{
    if ( image.isNull () )
        return {};
    const auto source = image.convertToFormat ( QImage::Format_ARGB32 );
    QImage     out ( image.size (), QImage::Format_Grayscale8 );
    if ( source.isNull () || out.isNull () )
        return {};
    out.fill ( 255 );
    const Model model = sample.isValid () ? Model{ sample.rgb () } : estimate ( source );
    const int   w = source.width (), h = source.height ();
    strength          = qBound ( 0, strength, 100 );
    const int clear   = strength * 2 / 5;
    const int feather = 1 + strength * 4 / 5;
    const int limit   = clear + feather;
    struct Run
    {
        int y, left, right;
    };
    std::vector<Run> work;

    // Flood from the perimeter, never through solid subject pixels. An eye,
    // white lettering or other enclosed detail may share the background colour.
    auto expand = [ & ] ( int x, int y )
    {
        auto*       dst  = out.scanLine ( y );
        const auto* src  = reinterpret_cast<const QRgb*> ( source.constScanLine ( y ) );
        QRgb        left = model.nw, right = model.ne;
        if ( !model.solid )
        {
            const int t = ( y * 256 ) / qMax ( 1, h - 1 );
            left        = blend ( model.nw, model.sw, t );
            right       = blend ( model.ne, model.se, t );
        }
        auto visit = [ & ] ( int i )
        {
            if ( dst[ i ] != 255 )
                return false;
            if ( !qAlpha ( src[ i ] ) )
            {
                dst[ i ] = 0;
                return true;
            }
            if ( !model.nw )
                return false;
            const auto key = model.solid ? left : blend ( left, right, i * 256 / qMax ( 1, w - 1 ) );
            const int  d   = distance ( src[ i ], key );
            if ( d >= limit )
                return false;
            dst[ i ] = uchar ( qMax ( 0, d - clear ) * 255 / feather );
            return true;
        };
        if ( !visit ( x ) )
            return x;
        int start = x, end = x;
        while ( start > 0 && visit ( start - 1 ) )
            --start;
        while ( end + 1 < w && visit ( end + 1 ) )
            ++end;
        work.push_back ( { y, start, end } );
        return end;
    };
    for ( int y : { 0, h - 1 } )
        for ( int x = 0; x < w; ++x )
            x = expand ( x, y );
    for ( int y = 1; y < h - 1; ++y )
    {
        expand ( 0, y );
        expand ( w - 1, y );
    }
    while ( !work.empty () )
    {
        const auto run = work.back ();
        work.pop_back ();
        for ( int y : { run.y - 1, run.y + 1 } )
            if ( y >= 0 && y < h )
            {
                const auto* row = out.constScanLine ( y );
                for ( int x = run.left; x <= run.right; ++x )
                    if ( row[ x ] == 255 )
                        x = expand ( x, y );
            }
    }
    for ( int y = 1; strength > 0 && model.nw && y < h - 1; ++y )
    {
        const auto* previous = out.constScanLine ( y - 1 );
        const auto* next     = out.constScanLine ( y + 1 );
        auto*       row      = out.scanLine ( y );
        for ( int x = 1; x + 1 < w; ++x )
            if ( row[ x ] && !( row[ x - 1 ] && row[ x + 1 ] && previous[ x ] && next[ x ] ) )
                if ( const auto pixel = edge ( source, out, x, y ) )
                    row[ x ] = uchar ( qAlpha ( pixel ) );
    }
    return out;
}

QRect Background::brush ( QImage& mask, QPointF from, QPointF to, int diameter, bool restore )
{
    if ( mask.isNull () || mask.format () != QImage::Format_Grayscale8 || diameter <= 0 )
        return {};
    const qreal radius = diameter * .5;
    const qreal pad    = radius + 1;
    const auto  dirty  = QRectF ( from, to )
                             .normalized ()
                             .adjusted ( -pad, -pad, pad, pad )
                             .toAlignedRect ()
                             .intersected ( mask.rect () );
    if ( dirty.isEmpty () )
        return {};
    QPainter p ( &mask );
    p.setRenderHint ( QPainter::Antialiasing );
    const QColor color = restore ? Qt::white : Qt::black;
    if ( from == to )
    {
        p.setPen ( Qt::NoPen );
        p.setBrush ( color );
        p.drawEllipse ( from, radius, radius );
    }
    else
    {
        p.setPen ( QPen ( color, diameter, Qt::SolidLine, Qt::RoundCap ) );
        p.drawLine ( from, to );
    }
    return dirty;
}

QImage Background::compose ( const QImage& image, const QImage& mask, QColor backdrop )
{
    if ( image.isNull () || image.size () != mask.size () || mask.format () != QImage::Format_Grayscale8 )
        return {};
    QImage result = image.convertToFormat ( QImage::Format_ARGB32 );
    if ( !result.bits () )
        return {};
    for ( int y = 0; y < image.height (); ++y )
    {
        auto*       row   = reinterpret_cast<QRgb*> ( result.scanLine ( y ) );
        const auto* alpha = mask.constScanLine ( y );
        for ( int x = 0; x < image.width (); ++x )
        {
            if ( alpha[ x ] == 255 )
                continue;
            const int a = ( alpha[ x ] * qAlpha ( row[ x ] ) + 127 ) / 255;
            if ( a && x && y && x + 1 < image.width () && y + 1 < image.height () )
            {
                const auto pixel = edge ( image, mask, x, y );
                if ( qAlpha ( pixel ) == alpha[ x ] )
                    row[ x ] = pixel;
            }
            row[ x ] = a ? ( row[ x ] & 0x00ffffff ) | ( QRgb ( a ) << 24 ) : 0;
        }
    }
    if ( backdrop.isValid () && backdrop.alpha () )
    {
        result.setDevicePixelRatio ( 1 );
        QPainter p ( &result );
        p.setCompositionMode ( QPainter::CompositionMode_DestinationOver );
        p.fillRect ( result.rect (), backdrop );
        p.end ();
        result.setDevicePixelRatio ( image.devicePixelRatio () );
    }
    return result;
}
