#include "snap.h"

#include <algorithm>
#include <vector>

namespace
{
// Pixel edges are half-open: a change from x-1 to x is the boundary x.
struct Edge
{
    int at, first, end, strength;
};
using Edges               = std::vector<Edge>;
constexpr int minContrast = 11, maxTraces = 16000;
struct Trace
{
    int  first = 0, last = -4, count = 0, total = 0;
    void finish ( Edges& result, int at, int minimum )
    {
        const int length = last - first + 1;
        if ( length >= minimum && count * 5 >= length * 4 && result.size () < maxTraces )
            result.push_back ( { at, first, last + 1, total / count } );
        count = total = 0;
        last          = -4;
    }
    void include ( Edges& out, int at, int pos, int contrast, int minimum )
    {
        if ( pos - last > 3 )
        {
            if ( count )
                finish ( out, at, minimum );
            first = pos;
        }
        ++count;
        last = pos;
        total += contrast;
    }
};
inline int distance ( QRgb a, QRgb b )
{
    if ( a == b )
        return 0;
    return std::max (
        { qAbs ( qRed ( a ) - qRed ( b ) ), qAbs ( qGreen ( a ) - qGreen ( b ) ), qAbs ( qBlue ( a ) - qBlue ( b ) ) }
    );
}
bool extract ( const QImage& image, Edges& across, Edges& down )
{
    const int          w = image.width (), h = image.height ();
    std::vector<Trace> columns ( w );
    std::vector<int>   above ( w );
    for ( int y = 0; y < h; ++y )
    {
        auto  row  = reinterpret_cast<const QRgb*> ( image.constScanLine ( y ) );
        auto  prev = y ? reinterpret_cast<const QRgb*> ( image.constScanLine ( y - 1 ) ) : row;
        Trace trace;
        int   previous = 0;
        for ( int x = 0; x < w; ++x )
        {
            const auto pixel = row[ x ];
            const int  dx    = x ? distance ( pixel, row[ x - 1 ] ) : 0;
            const int  dy    = distance ( pixel, prev[ x ] );
            // A straight edge needs at least one smooth flank. Text and
            // texture usually change rapidly on both sides of an edge.
            if ( dy >= minContrast && ( dx <= 6 || above[ x ] <= 6 ) )
                trace.include ( across, y, x, dy, 20 );
            if ( dx >= minContrast && ( dy <= 6 || previous <= 6 ) )
                columns[ x ].include ( down, x, y, dx, 12 );
            previous   = dy;
            above[ x ] = dx;
        }
        trace.finish ( across, y, 20 );
        if ( across.size () >= maxTraces || down.size () >= maxTraces )
            return false;
    }
    for ( int x = 1; x < w; ++x )
        columns[ x ].finish ( down, x, 12 );
    std::sort (
        down.begin (),
        down.end (),
        [] ( auto a, auto b )
        {
            return a.at < b.at;
        }
    );
    return down.size () < maxTraces;
}

struct Side
{
    int at = 0, quality = -1, first = 0, end = 0;
};
struct Match
{
    QRect box;
    int   quality;
};
constexpr int corner = 24;
// Allow short missing ends for rounded corners. The supporting line may
// extend beyond the box, as happens with split views and full-width headers.
Side sideAt ( const Edges& lines, int target, int start, int end, bool leading )
{
    const int left = target - ( leading ? corner : 3 ), right = target + ( leading ? 3 : corner );
    const int length = end - start;
    auto      it     = std::lower_bound (
        lines.begin (),
        lines.end (),
        left,
        [] ( auto e, int x )
        {
            return e.at < x;
        }
    );
    Side best;
    for ( ; it != lines.end () && it->at <= right; ++it )
    {
        int gap1 = qMax ( 0, it->first - start ), gap2 = qMax ( 0, end - it->end );
        if ( qMax ( gap1, gap2 ) > corner || ( gap1 + gap2 ) * 2 > length )
            continue;
        const int score = 100 + qMin ( 120, it->strength ) - qAbs ( target - it->at ) * 2
                        - qMin ( corner, qAbs ( start - it->first ) ) - qMin ( corner, qAbs ( end - it->end ) );
        if ( score > best.quality )
            best = { it->at, score, it->first, it->end };
    }
    return best;
}

void pairLines ( const Edges& lines, const Edges& cross, int extent, bool transpose, std::vector<Match>& hits )
{
    // Pair similar endpoints in small buckets, never every line with every
    // other line on a page full of text or a dense spreadsheet.
    std::vector<std::vector<const Edge*>> buckets ( extent / 32 + 1 );
    int                                   budget = 600000;
    for ( const auto& b : lines )
    {
        int bin = b.first / 32;
        for ( int k = qMax ( 0, bin - 1 ); k <= qMin ( int ( buckets.size () ) - 1, bin + 1 ); ++k )
        {
            const auto& previous = buckets[ k ];
            int         tried    = 0;
            for ( auto it = previous.crbegin (); it != previous.crend (); ++it )
            {
                if ( --budget < 0 || hits.size () >= 3000 )
                    return;
                const auto& a    = **it;
                const int   span = b.at - a.at;
                if ( span < ( transpose ? 36 : 22 ) )
                    continue;
                int       start = qMin ( a.first, b.first ), end = qMax ( a.end, b.end );
                const int skew = qMax ( qAbs ( a.first - b.first ), qAbs ( a.end - b.end ) );
                if ( skew > corner || skew * 3 > end - start )
                    continue;
                if ( ++tried > 16 )
                    break;
                auto l = sideAt ( cross, start, a.at, b.at, true );
                auto r = sideAt ( cross, end, a.at, b.at, false );
                // At most one missing edge, and only exactly at a screen edge.
                if ( l.quality < 0 && start == 0 && r.quality >= 0 )
                    l = { 0, 50, a.at, b.at };
                if ( r.quality < 0 && end == extent && l.quality >= 0 )
                    r = { extent, 50, a.at, b.at };
                if ( l.quality < 0 || r.quality < 0 )
                    continue;
                // Two sides continuing past the same corner usually mean a
                // divider or a glyph bisecting a larger, intact rectangle.
                if ( ( l.first < a.at - 6 && r.first < a.at - 6 ) || ( l.end > b.at + 6 && r.end > b.at + 6 ) )
                    continue;
                QRect box =
                    transpose ? QRect ( a.at, l.at, span, r.at - l.at ) : QRect ( l.at, a.at, r.at - l.at, span );
                if ( box.width () < 36 || box.height () < 22 || box.width () > box.height () * 44
                     || box.height () > box.width () * 32 )
                    continue;
                // Check the paired edges as well. Short strokes on two lines
                // of text can otherwise look like corners of a much taller box.
                const int length = r.at - l.at;
                if ( 2 * ( a.end - a.first ) < length || 2 * ( b.end - b.first ) < length )
                    continue;
                hits.push_back (
                    { box, l.quality + r.quality + qMin ( a.strength, 120 ) + qMin ( b.strength, 120 ) - skew * 3 }
                );
            }
        }
        buckets[ bin ].push_back ( &b );
    }
}
qint64 area ( QRect r )
{
    return qint64 ( r.width () ) * r.height ();
}
bool near ( QRect a, QRect b )
{
    auto close = [] ( QPoint p )
    {
        return qMax ( qAbs ( p.x () ), qAbs ( p.y () ) ) <= 10;
    };
    return close ( a.topLeft () - b.topLeft () ) && close ( a.bottomRight () - b.bottomRight () );
}
} // namespace

SnapIndex SnapIndex::build ( const QImage& source )
{
    SnapIndex result;
    if ( source.width () < 36 || source.height () < 22 )
        return result;
    auto image = source;
    if ( image.format () != QImage::Format_RGB32 && image.format () != QImage::Format_ARGB32
         && image.format () != QImage::Format_ARGB32_Premultiplied )
        image = source.convertToFormat ( QImage::Format_ARGB32_Premultiplied );
    if ( image.isNull () )
        return result;
    Edges horizontal, vertical;
    if ( !extract ( image, horizontal, vertical ) )
        return result;
    std::vector<Match> hits;
    pairLines ( horizontal, vertical, image.width (), false, hits );
    pairLines ( vertical, horizontal, image.height (), true, hits );
    std::sort (
        hits.begin (),
        hits.end (),
        [] ( const auto& a, const auto& b )
        {
            return a.quality != b.quality ? a.quality > b.quality : area ( a.box ) > area ( b.box );
        }
    );
    for ( const auto& hit : hits )
    {
        if ( std::any_of (
                 result.boxes.cbegin (),
                 result.boxes.cend (),
                 [ & ] ( QRect r )
                 {
                     return near ( r, hit.box );
                 }
             ) )
            continue;
        result.boxes << hit.box;
        if ( result.boxes.size () >= 512 )
            break;
    }
    std::stable_sort (
        result.boxes.begin (),
        result.boxes.end (),
        [] ( QRect a, QRect b )
        {
            return area ( a ) < area ( b );
        }
    );
    return result;
}
QList<QRect> SnapIndex::at ( QPoint pixel ) const
{
    QList<QRect> result;
    for ( auto r : boxes )
        if ( r.contains ( pixel ) && ( result.isEmpty () || r.contains ( result.last () ) ) )
            result << r;
    return result;
}
