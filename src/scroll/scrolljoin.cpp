#include "scrolljoin.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <QHash>
#include <utility>

namespace
{
using Row  = std::array<quint32, 4>;
using Rows = QList<Row>;

// Sample separate strips so that an animated cursor or a scrollbar along the
// edge cannot decide a match alone. Repeated lines are not used as anchors.
struct Span
{
    int left, end;
};

// Ignore stationary side panels without cropping the pixels sent to export.
// Estimate only the cross-axis extent of motion, using both ends of sampled
// scan lines. The overlap itself is still checked on every moving row.
Span movingSpan ( const QImage& a, const QImage& b, StitchAxis axis )
{
    const int   n = axis.length ( a.size () ), width = axis.span ( a.size () );
    const int   lo = width / 64, hi = width - width / 24;
    const auto* p  = reinterpret_cast<const QRgb*> ( a.constBits () );
    const auto* q  = reinterpret_cast<const QRgb*> ( b.constBits () );
    const auto  sa = a.bytesPerLine () / 4, sb = b.bytesPerLine () / 4;
    const auto  stepA = axis.horizontal () ? sa : 1, stepB = axis.horizontal () ? sb : 1;
    int         left = hi, right = lo;
    for ( int y = 0; y < n && ( left > lo || right < hi ); y += qMax ( 1, n / 43 ) )
    {
        auto u = p + y * ( axis.horizontal () ? 1 : sa );
        auto v = q + y * ( axis.horizontal () ? 1 : sb );
        int  x = lo;
        while ( x < left && u[ x * stepA ] == v[ x * stepB ] )
            ++x;
        left = x;
        x    = hi;
        while ( x > right && u[ ( x - 1 ) * stepA ] == v[ ( x - 1 ) * stepB ] )
            --x;
        right = x;
    }
    if ( right - left < 24 )
        return { lo, hi };
    return { left, right };
}
Rows signatures ( const QImage& im, StitchAxis axis, Span active )
{
    Rows            rows ( axis.length ( im.size () ) );
    const int       left = active.left, span = active.end - active.left;
    const qsizetype stride = im.bytesPerLine () / 4;
    auto            base   = reinterpret_cast<const QRgb*> ( im.constBits () );
    qsizetype       xs[ 96 ];
    for ( int i = 0; i < 96; ++i )
        xs[ i ] = ( left + ( 2 * i + 1 ) * span / 192 ) * ( axis.horizontal () ? stride : 1 );
    for ( int y = 0; y < rows.size (); ++y )
    {
        auto p = base + y * ( axis.horizontal () ? 1 : stride );
        for ( int band = 0; band < 4; ++band )
        {
            quint32 hash = 2166136261u;
            for ( int x = band * 24; x < ( band + 1 ) * 24; ++x )
                hash = ( hash ^ ( p[ xs[ x ] ] & 0xffffffu ) ) * 16777619u;
            rows[ y ][ band ] = hash;
        }
    }
    return rows;
}

bool stable ( const QImage& a, const QImage& b )
{
    if ( a.cacheKey () == b.cacheKey () )
        return true;
    if ( a.size () != b.size () )
        return false;
    // A stationary screen usually matches exactly. A small, local cursor
    // change is allowed, but a one-pixel shift on many rows must reset the gate.
    int affected = 0;
    for ( int y = 0; y < a.height (); ++y )
    {
        auto p = reinterpret_cast<const QRgb*> ( a.constScanLine ( y ) );
        auto q = reinterpret_cast<const QRgb*> ( b.constScanLine ( y ) );
        if ( std::memcmp ( p, q, a.width () * 4 ) == 0 )
            continue;
        int changed = 0;
        for ( int x = 0; x < a.width (); x += qMax ( 1, a.width () / 128 ) )
            if ( ( p[ x ] & 0xffffff ) != ( q[ x ] & 0xffffff ) && ++changed > 6 )
                return false;
        if ( changed && ++affected > qMin ( 16, a.height () / 24 ) )
            return false;
    }
    return true;
}

struct Motion
{
    int delta = 0, cut = 0;
};
Motion locate ( const QImage& before, const QImage& after, int from, StitchAxis axis )
{
    const auto active = movingSpan ( before, after, axis );
    const auto a = signatures ( before, axis, active ), b = signatures ( after, axis, active );
    const int  h   = axis.length ( before.size () );
    int        top = 0, end = h;
    while ( top < end && a[ top ] == b[ top ] )
        ++top;
    while ( end > top && a[ end - 1 ] == b[ end - 1 ] )
        --end;
    if ( end - top < 24 )
        return {};
    const int           minimum = qMax ( 20, ( end - top ) / 8 );
    const int           reach   = end - top - minimum;
    QList<int>          votes ( 2 * h + 1, 0 );
    QHash<quint32, int> index;
    index.reserve ( end - top );
    for ( int band = 0; band < 4; ++band )
    {
        index.clear ();
        for ( int y = top; y < end; ++y )
        {
            if ( a[ y ][ band ] == b[ y ][ band ] )
                continue;
            auto key = a[ y ][ band ];
            auto it  = index.find ( key );
            if ( it == index.end () )
                index.insert ( key, y );
            else
                it.value () = -1;
        }
        for ( int y = top; y < end; ++y )
        {
            if ( a[ y ][ band ] == b[ y ][ band ] )
                continue;
            int old = index.value ( b[ y ][ band ], -1 );
            if ( old >= 0 && qAbs ( old - y ) <= reach )
                ++votes[ h + old - y ];
        }
    }
    QList<int> candidates;
    for ( int d = -reach; d <= reach; ++d )
        if ( d && votes[ h + d ] >= 4 )
            candidates << d;
    // Gradient projection pyramid fallback: handles smooth-scroll anti-aliasing or
    // subtle subpixel rendering shifts where exact 24-pixel FNV-1a row hashes miss.
    if ( candidates.isEmpty () && end - top >= 48 )
    {
        QList<int> projA ( h, 0 ), projB ( h, 0 );
        const int  span  = active.end - active.left;
        const auto strA  = before.bytesPerLine () / 4;
        const auto strB  = after.bytesPerLine () / 4;
        const auto baseA = reinterpret_cast<const QRgb*> ( before.constBits () );
        const auto baseB = reinterpret_cast<const QRgb*> ( after.constBits () );
        const int  step  = qMax ( 1, span / 64 );
        for ( int y = top; y < end; ++y )
        {
            const auto rowA = baseA + y * ( axis.horizontal () ? 1 : strA );
            const auto rowB = baseB + y * ( axis.horizontal () ? 1 : strB );
            int        gA = 0, gB = 0;
            int        prevA = qGray ( rowA[ active.left * ( axis.horizontal () ? strA : 1 ) ] );
            int        prevB = qGray ( rowB[ active.left * ( axis.horizontal () ? strB : 1 ) ] );
            for ( int x = active.left + step; x < active.end; x += step )
            {
                const int lA = qGray ( rowA[ x * ( axis.horizontal () ? strA : 1 ) ] );
                const int lB = qGray ( rowB[ x * ( axis.horizontal () ? strB : 1 ) ] );
                gA += qAbs ( lA - prevA );
                gB += qAbs ( lB - prevB );
                prevA = lA;
                prevB = lB;
            }
            projA[ y ] = gA;
            projB[ y ] = gB;
        }
        QList<QPair<qint64, int>> scored;
        const int                 coarseStep = 2;
        for ( int d = -reach; d <= reach; d += coarseStep )
        {
            if ( d == 0 )
                continue;
            const int   shift = qAbs ( d );
            const auto& pr    = d > 0 ? projA : projB;
            const auto& nx    = d > 0 ? projB : projA;
            const int   ov    = end - top - shift;
            if ( ov < minimum )
                continue;
            qint64 err    = 0;
            qint64 energy = 0;
            for ( int y = top; y < end - shift; y += 2 )
            {
                err += qAbs ( pr[ y + shift ] - nx[ y ] );
                energy += pr[ y + shift ] + nx[ y ];
            }
            if ( energy > ov * 4 && err * 12 < energy )
                scored.append ( { err * 1000 / energy, d } );
        }
        std::sort (
            scored.begin (),
            scored.end (),
            [] ( const auto& x, const auto& y )
            {
                return x.first < y.first;
            }
        );
        for ( int i = 0; i < qMin ( 4, int ( scored.size () ) ); ++i )
        {
            for ( int off : { -1, 0, 1 } )
            {
                const int c = scored[ i ].second + off;
                if ( c != 0 && qAbs ( c ) <= reach && !candidates.contains ( c ) )
                    candidates.append ( c );
            }
        }
    }
    std::sort (
        candidates.begin (),
        candidates.end (),
        [ & ] ( int x, int y )
        {
            return votes[ h + x ] > votes[ h + y ];
        }
    );
    Motion winner;
    // Check both scroll directions. A reverse match must not be treated as
    // novel content, even when some of the rows happen to repeat.
    for ( int d : candidates.mid ( 0, 12 ) )
    {
        int         shift = qAbs ( d );
        const Rows &prior = d > 0 ? a : b, &next = d > 0 ? b : a;
        int         count = 0, miss = 0, first = -1, final = -1;
        int         leading = 0, trailing = 0, exact = 0;
        for ( int y = top; y < end - shift; ++y )
        {
            const auto &p = prior[ y + shift ], &q = next[ y ];
            if ( prior[ y ] == next[ y ] && prior[ y + shift ] == next[ y + shift ] )
                continue;
            int errors = 0;
            for ( int k = 0; k < 4; ++k )
                errors += p[ k ] != q[ k ];
            if ( errors == 0 )
            {
                if ( first < 0 )
                    first = y;
                final = y;
                ++exact;
                trailing = 0;
            }
            else
            {
                if ( first < 0 )
                    leading += errors;
                else
                    trailing += errors;
                miss += errors;
            }
            ++count;
        }
        // A clock or spinner in a fixed header can prevent the initial
        // top/bottom comparison from finding the boundary. Only discount
        // edge misses when a long, unbroken interior independently agrees.
        if ( exact >= qMax ( 12, minimum / 2 ) && exact * 3 >= count * 2 && final - first >= minimum
             && votes[ h + d ] >= 12 )
            miss -= leading + trailing;
        if ( count < 6 || first < 0 || final - first < qMax ( 8, minimum / 3 ) || miss > qMax ( 2, count / 10 ) )
            continue;
        // Keep the old frame up to a verified line in the moving body and
        // the new one from there. Fixed edge panels then occur only once.
        int middle = ( first + final ) / 2;
        int cut    = -1;
        for ( int distance = 0; distance <= final - first && cut < 0; ++distance )
        {
            for ( int y : { middle - distance, middle + distance } )
            {
                if ( y < first || y > final || ( d > 0 && y + d < from ) || prior[ y + shift ] != next[ y ] )
                    continue;
                const auto &u = d > 0 ? before : after, &v = d > 0 ? after : before;
                const int   span = axis.span ( before.size () ), margin = span / 24;
                const int   begin = qMax ( margin, active.left ), finish = qMin ( span - margin, active.end );
                if ( finish <= begin )
                    continue;
                if ( axis.horizontal () )
                {
                    int j = begin;
                    while (
                        j < finish
                        && std::memcmp ( u.constScanLine ( j ) + 4 * ( y + shift ), v.constScanLine ( j ) + 4 * y, 4 )
                               == 0
                    )
                        ++j;
                    if ( j == finish )
                    {
                        cut = y;
                        break;
                    }
                }
                else if (
                    std::memcmp (
                        u.constScanLine ( y + shift ) + 4 * begin,
                        v.constScanLine ( y ) + 4 * begin,
                        size_t ( finish - begin ) * 4
                    )
                    == 0
                )
                {
                    cut = y;
                    break;
                }
            }
        }
        if ( cut < 0 )
            continue;
        if ( winner.delta )
            return {};
        winner = { d, cut };
    }
    return winner;
}
} // namespace

void ScrollJoin::clearPending ()
{
    pending = {};
    settled = false;
}
bool ScrollJoin::seed ( const QImage& selection )
{
    // A frozen selection is already a confirmed viewport. The first live
    // frame may have scrolled by the time the screen stream becomes ready.
    if ( !bands.isEmpty () || !pending.isNull () || observe ( selection ) != Waiting )
        return false;
    return accept ( std::exchange ( pending, {} ) ) == First;
}
ScrollJoin::Result ScrollJoin::observe ( const QImage& frame )
{
    if ( frame.isNull () || axis.span ( frame.size () ) < 24 || axis.length ( frame.size () ) < 48
         || ( !bands.isEmpty () && frame.size () != bands.last ().source.size () )
         || ( !pending.isNull () && frame.size () != pending.size () ) )
        return Resized;
    if ( !axis.fits ( frame.size () ) )
        return Limit;
    auto page =
        frame.format () == QImage::Format_RGB32 ? frame : frame.convertToFormat ( QImage::Format_ARGB32_Premultiplied );
    if ( page.isNull () )
        return Limit;
    if ( page.devicePixelRatio () != 1 )
        page.setDevicePixelRatio ( 1 );
    if ( pending.isNull () || !stable ( pending, page ) )
    {
        auto previous = std::exchange ( pending, std::move ( page ) );
        if ( previous.isNull () || std::exchange ( settled, false ) )
            return Waiting;

        // Do not require a pause between viewports. Keep one frame of lookahead
        // so that the first viewport is known to belong to the scrolling page.
        if ( bands.isEmpty () && locate ( previous, pending, 0, axis ).delta <= 0 )
            return Waiting;
        auto result = accept ( previous, Sample::Moving );
        return result == Uncertain || result == Reverse ? Waiting : result;
    }
    if ( settled )
        return Duplicate;
    settled = true;
    return accept ( page );
}
ScrollJoin::Result ScrollJoin::finishPending ()
{
    if ( pending.isNull () || settled || bands.isEmpty () )
        return Waiting;
    settled = true;
    return accept ( pending, Sample::Last );
}
ScrollJoin::Result ScrollJoin::accept ( const QImage& next, Sample sample )
{
    if ( bands.isEmpty () )
    {
        bands.append ( { next } );
        extent = axis.length ( next.size () );
        return First;
    }
    const auto& last = bands.constLast ().source;
    const int   from = bands.constLast ().skip;
    if ( stable ( last, next ) )
        return Duplicate;
    auto match = locate ( last, next, from, axis );
    // Coalesce very small deltas until the next stop. Never crop on transient
    // motion. A reverse position must still be confirmed by a second frame.
    if ( sample == Sample::Moving && match.delta < axis.length ( next.size () ) / 5 )
        return Waiting;
    if ( match.delta < 0 )
        return autoCrop && sample == Sample::Stable ? rewind ( next, -match.delta ) : Reverse;
    if ( !match.delta || match.cut + match.delta < from )
        return Uncertain;
    int total = extent + match.delta;
    if ( !axis.fits ( axis.size ( total, axis.span ( last.size () ) ) ) )
        return Limit;
    int  add   = match.cut + match.delta - from;
    auto strip = add ? last.copy ( axis.band ( from, add, axis.span ( last.size () ) ) ) : QImage ();
    if ( add && strip.isNull () )
        return Limit;
    const int limit = qBound ( 1, int ( ( 48LL * 1024 * 1024 ) / last.sizeInBytes () ), 32 );
    history.append ( { bands.constLast (), match.delta } );
    while ( history.size () > limit )
        history.removeFirst ();
    bands.last () = { strip };
    bands.append ( { next, match.cut } );
    extent = total;
    return Appended;
}
ScrollJoin::Result ScrollJoin::rewind ( const QImage& next, int distance )
{
    // Re-verify against the retained earlier viewport, not just the last
    // seam. Never discard unverified leading content or duplicate fixed bars.
    int covered = 0;
    for ( int i = int ( history.size () ) - 1; i >= 0; --i )
    {
        const auto& state = history.at ( i );
        covered += state.delta;
        if ( covered < distance )
            continue;
        const auto& base = state.previous;
        Motion      join;
        QImage      strip;
        if ( covered == distance )
        {
            if ( !stable ( base.source, next ) )
                return Reverse;
        }
        else
        {
            join = locate ( base.source, next, base.skip, axis );
            if ( join.delta != covered - distance )
                return Reverse;
            const int count = join.cut + join.delta - base.skip;
            if ( count < 0 )
                return Reverse;
            if ( count )
            {
                strip = base.source.copy ( axis.band ( base.skip, count, axis.span ( base.source.size () ) ) );
                if ( strip.isNull () )
                    return Limit;
            }
        }
        const int retained = int ( bands.size () - history.size () ) + i;
        bands.resize ( retained );
        if ( join.delta )
        {
            bands.last () = { strip };
            bands.append ( { next, join.cut } );
            history[ i ].delta = join.delta;
        }
        else
            bands.last () = base;
        history.resize ( i + ( join.delta ? 1 : 0 ) );
        extent -= distance;
        return Cropped;
    }
    return Reverse;
}
bool ScrollJoin::trimAtViewport ( bool before, const QImage& reverse )
{
    if ( bands.size () < 2 )
        return false;
    const auto last = bands.constLast ().source;
    if ( reverse.isNull () )
    {
        if ( !before )
            return false;
        bands  = { { last } };
        extent = axis.length ( last.size () );
        history.clear ();
        clearPending ();
        return true;
    }
    if ( reverse.size () != last.size () )
        return false;
    auto frame = reverse.convertToFormat ( last.format () );
    if ( frame.isNull () )
        return false;
    frame.setDevicePixelRatio ( 1 );
    // Only accept a rollback confirmed both against the last page and
    // an earlier seam. Failed cuts must not alter the assembled image.
    auto verified     = *this;
    verified.autoCrop = true;
    if ( verified.accept ( frame ) != Cropped )
        return false;
    if ( before )
    {
        ScrollJoin tail ( axis, autoCrop );
        if ( tail.accept ( frame ) != First || tail.accept ( last ) != Appended || tail.extent >= extent
             || tail.extent - axis.length ( frame.size () ) != extent - verified.extent )
            return false;
        *this = std::move ( tail );
    }
    else
    {
        verified.autoCrop = autoCrop;
        *this             = std::move ( verified );
    }
    clearPending ();
    return true;
}
bool ScrollJoin::undo ()
{
    if ( history.isEmpty () )
        return false;
    auto state = history.takeLast ();
    bands.removeLast ();
    bands.last () = state.previous;
    extent -= state.delta;
    clearPending ();
    return true;
}
