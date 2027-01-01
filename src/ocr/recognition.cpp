// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "recognition.h"

#include <algorithm>
#include <QBuffer>
#include <QMap>

namespace recognition
{
namespace
{
struct Rule
{
    int start;
    int end;
};
QList<Rule> groups ( const QList<int>& coverage, int span )
{
    QList<Rule> rules;
    const int   maxThickness = qBound ( 4, span / 75, 12 );
    for ( int i = 0; i < coverage.size (); ++i )
    {
        if ( coverage[ i ] * 10 < span * 6 )
            continue;
        const int start = i;
        while ( i + 1 < coverage.size () && coverage[ i + 1 ] * 10 >= span * 6 )
            ++i;
        if ( i - start + 1 <= maxThickness )
            rules.append ( { start, i } );
    }
    return rules;
}
int nearestCell ( const QList<int>& limits, int point )
{
    const int index = int ( std::upper_bound ( limits.cbegin (), limits.cend (), point ) - limits.cbegin () ) - 1;
    return qBound ( 0, index, int ( limits.size () ) - 2 );
}
using Rows = QList<PinWords>;
Rows arrange ( PinWords words )
{
    std::sort (
        words.begin (),
        words.end (),
        [] ( const auto& a, const auto& b )
        {
            return a.bounds.center ().y () < b.bounds.center ().y ();
        }
    );
    Rows   rows;
    double middle = 0, height = 0;
    for ( const auto& word : std::as_const ( words ) )
    {
        const auto   rect = word.bounds;
        const double cy   = rect.center ().y ();
        if ( rows.isEmpty () || cy - middle > qMax ( 3., .58 * qMax ( height, rect.height () ) ) )
        {
            rows.append ( PinWords{} );
            middle = cy;
            height = rect.height ();
        }
        auto& row = rows.last ();
        row.append ( word );
        middle += ( cy - middle ) / row.size ();
        height += ( rect.height () - height ) / row.size ();
    }
    for ( auto& row : rows )
        std::sort (
            row.begin (),
            row.end (),
            [] ( const auto& a, const auto& b )
            {
                return a.bounds.left () < b.bounds.left ();
            }
        );
    return rows;
}

// Only split at a whitespace corridor shared by multiple rows. An incomplete
// record may span two corridors, so an empty middle cell stays empty.
QList<int> gutters ( const Rows& rows )
{
    QList<int> heights;
    for ( const auto& row : rows )
        for ( const auto& word : row )
            heights.append ( qRound ( word.bounds.height () ) );
    if ( heights.isEmpty () || rows.size () < 2 )
        return {};
    std::nth_element ( heights.begin (), heights.begin () + heights.size () / 2, heights.end () );
    const int em = qMax ( 4, heights[ heights.size () / 2 ] );
    struct Event
    {
        int blank = 0, occupied = 0;
    };
    QMap<int, Event> events;
    for ( const auto& row : rows )
    {
        int right = -1;
        for ( const auto& word : row )
        {
            const int left = qRound ( word.bounds.left () );
            if ( right >= 0 && left - right > 1.4 * em )
            {
                events[ right ].blank++;
                events[ left ].blank--;
            }
            events[ left ].occupied++;
            right = qMax ( right, qRound ( word.bounds.right () ) );
            events[ right ].occupied--;
        }
    }
    const int  minimum = qMax ( 2, int ( rows.size () + 2 ) / 3 );
    int        start = -1, votes = 0, occupied = 0;
    QList<int> result;
    for ( auto it = events.cbegin (); it != events.cend (); ++it )
    {
        votes += it->blank;
        occupied += it->occupied;
        if ( votes >= minimum && !occupied )
        {
            if ( start < 0 )
                start = it.key ();
        }
        else if ( start >= 0 )
        {
            if ( it.key () - start >= em / 2 )
                result.append ( ( it.key () + start ) / 2 );
            start = -1;
        }
    }
    return result;
}
} // namespace

Input prepare ( const QImage& source )
{
    Input result;
    if ( source.isNull () )
        return result;
    auto gray = source.convertToFormat ( QImage::Format_Grayscale8 );
    if ( gray.isNull () )
        return result;
    // Normalise dark UI tables and remove only continuous ruling lines, not
    // the short horizontal and vertical strokes that make up the text.
    qint64 light = 0, samples = 0;
    for ( int y = 0; y < gray.height (); y += 7 )
    {
        const auto* row = gray.constScanLine ( y );
        for ( int x = 0; x < gray.width (); x += 7 )
        {
            light += row[ x ] > 127;
            ++samples;
        }
    }
    if ( light * 2 < samples )
        gray.invertPixels ();
    QList<int> across ( gray.height (), 0 ), down ( gray.width (), 0 );
    for ( int y = 0; y < gray.height (); ++y )
    {
        const auto* row   = gray.constScanLine ( y );
        int         count = 0;
        for ( int x = 0; x < gray.width (); ++x )
        {
            if ( row[ x ] < 163 )
            {
                ++count;
                ++down[ x ];
            }
        }
        across[ y ] = count;
    }
    const auto horizontal = groups ( across, gray.width () );
    const auto vertical   = groups ( down, gray.height () );
    if ( horizontal.size () >= 3 && vertical.size () >= 3 && horizontal.size () <= 4097 && vertical.size () <= 129 )
    {
        for ( const auto& line : horizontal )
        {
            result.lines.rows.append ( ( line.start + line.end ) / 2 );
            for ( int y = line.start; y <= line.end; ++y )
                std::fill_n ( gray.scanLine ( y ), gray.width (), uchar ( 255 ) );
        }
        int ruleWidth = 0;
        for ( const auto& line : vertical )
        {
            result.lines.columns.append ( ( line.start + line.end ) / 2 );
            ruleWidth += line.end - line.start + 1;
            for ( int y = 0; y < gray.height (); ++y )
                std::fill_n ( gray.scanLine ( y ) + line.start, line.end - line.start + 1, uchar ( 255 ) );
        }
        // Large UI glyphs benefit from antialiasing before Tesseract thresholds them.
        // Keep native resolution for small print, sparse rows and mixed-size tables.
        bool large = horizontal.size () >= 4;
        for ( qsizetype row = 1; large && row < horizontal.size (); ++row )
        {
            int        occupied = 0;
            const auto first    = horizontal[ row - 1 ].end + 1;
            const auto end      = horizontal[ row ].start;
            for ( int y = first; y < end; ++y )
                occupied += across[ y ] > ruleWidth + 3;
            large = occupied >= 38 && occupied * 2 <= end - first;
        }
        if ( large )
        {
            gray = gray.scaledToWidth ( qRound ( gray.width () * .8 ), Qt::SmoothTransformation );
            for ( int& x : result.lines.columns )
                x = qRound ( double ( x ) * gray.width () / source.width () );
            for ( int& y : result.lines.rows )
                y = qRound ( double ( y ) * gray.height () / source.height () );
        }
    }
    result.size = gray.size ();
    QBuffer input ( &result.png );
    input.open ( QIODevice::WriteOnly );
    if ( !gray.save ( &input, "PNG" ) )
        return {};
    return result;
}

Sheet assemble ( PinWords words, const Lines& lines )
{
    if ( words.isEmpty () )
        return {};
    const auto rows   = arrange ( std::move ( words ) );
    const bool ruled  = lines.rows.size () >= 3 && lines.columns.size () >= 3;
    const auto split  = ruled ? QList<int>{} : gutters ( rows );
    const int  width  = int ( ruled ? lines.columns.size () - 1 : split.size () + 1 );
    const int  height = int ( ruled ? lines.rows.size () - 1 : rows.size () );
    if ( height > 4096 || width > 128 || height * width > 120000 )
        return {};
    Sheet sheet ( height, QStringList ( width, QString () ) );
    for ( int i = 0; i < rows.size (); ++i )
    {
        const auto& row      = rows[ i ];
        const int   r        = ruled ? nearestCell ( lines.rows, qRound ( row.first ().bounds.center ().y () ) ) : i;
        int         previous = -1;
        PinWords    cell;
        auto        flush = [ & ]
        {
            if ( cell.isEmpty () )
                return;
            auto& value = sheet[ r ][ previous ];
            if ( !value.isEmpty () )
                value += '\n';
            value += textRange ( cell, 0, int ( cell.size () ) - 1 );
            cell.clear ();
        };
        for ( auto word : row )
        {
            const int x = qRound ( word.bounds.center ().x () );
            const int c = ruled ? nearestCell ( lines.columns, x )
                                : int ( std::upper_bound ( split.cbegin (), split.cend (), x ) - split.cbegin () );
            if ( c != previous )
            {
                flush ();
                previous = c;
            }
            word.line = i;
            cell.append ( word );
        }
        flush ();
    }
    return sheet;
}

QString tabbed ( const Sheet& sheet )
{
    QStringList rows;
    for ( const auto& row : sheet )
    {
        QStringList fields;
        for ( auto value : row )
        {
            if ( value.contains ( '\t' ) || value.contains ( '\n' ) || value.contains ( '"' )
                 || value.contains ( '\r' ) )
                value = '"' + value.replace ( "\"", "\"\"" ) + '"';
            fields.append ( value );
        }
        rows.append ( fields.join ( '\t' ) );
    }
    return rows.join ( '\n' );
}
} // namespace recognition
