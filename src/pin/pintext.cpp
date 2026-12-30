#include "pintext.h"

#include "profile.h"

#include <cmath>
#include <QPainter>
#include <QRegularExpression>
#include <QTextLayout>

namespace
{
bool isCjk ( QChar c )
{
    switch ( c.script () )
    {
    case QChar::Script_Han:
    case QChar::Script_Hiragana:
    case QChar::Script_Katakana:
    case QChar::Script_Hangul:
        return true;
    default:
        return c.unicode () >= 0x3000 && c.unicode () <= 0x303f;
    }
}
bool spaceBetween ( const QString& left, const QString& right )
{
    const auto a = left.back (), b = right.front ();
    return !a.isSpace () && !b.isSpace () && !( isCjk ( a ) && isCjk ( b ) )
        && !QStringLiteral ( "，。；：！？、）】》,.!?;:)%" ).contains ( b )
        && !QStringLiteral ( "（【《(" ).contains ( a );
}
} // namespace

PinWords readPinWords ( const QByteArray& tsv, QSize size )
{
    PinWords    words;
    QByteArray  lineId;
    int         current = 0;
    const QRect page ( QPoint (), size );
    const bool  half = PixProfile::values ().value ( "System.Text Recognition.PunctuationProcessing" ).toInt () == 1;
    for ( const auto& row : tsv.split ( '\n' ) )
    {
        if ( !row.startsWith ( "5\t" ) )
            continue;
        const auto columns = row.split ( '\t' );
        if ( columns.size () < 12 )
            continue;
        auto text = QString::fromUtf8 ( columns.at ( 11 ) ).trimmed ();
        if ( half )
        {
            static const QString wide  = QStringLiteral ( "。、“”‘’【】《》" );
            static const QString ascii = QStringLiteral ( ".,\"\"''[]<>" );
            for ( auto& ch : text )
            {
                const auto code = ch.unicode ();
                if ( code >= 0xff01 && code <= 0xff5e && !ch.isLetterOrNumber () )
                    ch = QChar ( ushort ( code - 0xfee0 ) );
                else if ( const auto i = wide.indexOf ( ch ); i >= 0 )
                    ch = ascii.at ( i );
            }
        }
        const QRect rect = QRect (
            columns.at ( 6 ).toInt (),
            columns.at ( 7 ).toInt (),
            columns.at ( 8 ).toInt (),
            columns.at ( 9 ).toInt ()
        )
                               .intersected ( page );
        if ( text.isEmpty () || rect.isEmpty () )
            continue;
        const auto id = columns.mid ( 1, 4 ).join ( ':' );
        if ( lineId != id )
        {
            lineId = id;
            ++current;
        }
        words.push_back ( { QRectF ( rect ), text, current } );
    }
    return words;
}
int wordAt ( const PinWords& words, QPointF pos, double tolerance )
{
    double distance = tolerance * tolerance;
    int    closest  = -1;
    for ( int i = 0; i < words.size (); ++i )
    {
        const auto& r = words.at ( i ).bounds;
        if ( r.contains ( pos ) )
            return i;
        const auto dx = pos.x () - qBound ( r.left (), pos.x (), r.right () );
        const auto dy = pos.y () - qBound ( r.top (), pos.y (), r.bottom () );
        const auto d  = dx * dx + dy * dy;
        if ( d < distance )
        {
            distance = d;
            closest  = i;
        }
    }
    return closest;
}
QString textRange ( const PinWords& words, int first, int last )
{
    if ( last < first )
        std::swap ( first, last );
    if ( first < 0 || last >= words.size () )
        return {};
    QString text;
    for ( int i = first; i <= last; ++i )
    {
        const auto& word = words[ i ];
        if ( i != first )
        {
            if ( !word.before.isNull () )
                text += word.before;
            else if ( word.line != words[ i - 1 ].line )
                text += '\n';
            else if ( spaceBetween ( words[ i - 1 ].text, word.text ) )
                text += ' ';
        }
        text += word.text;
    }
    return text;
}
QImage pinColorCard ( const QString& text, const QFont& family, PinWords* words )
{
    const auto                      token = text.trimmed ();
    QColor                          color;
    static const QRegularExpression hex ( R"(^#(?:[0-9A-Fa-f]{3}|[0-9A-Fa-f]{6})$)" );
    static const QRegularExpression rgb (
        R"(^rgb\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3})\s*\)$)",
        QRegularExpression::CaseInsensitiveOption
    );
    if ( hex.match ( token ).hasMatch () )
        color = QColor::fromString ( token );
    else if ( auto match = rgb.match ( token ); match.hasMatch () )
    {
        const auto r = match.captured ( 1 ).toInt (), g = match.captured ( 2 ).toInt (),
                   b = match.captured ( 3 ).toInt ();
        if ( r < 256 && g < 256 && b < 256 )
            color.setRgb ( r, g, b );
    }
    if ( !color.isValid () )
        return {};
    QImage card ( 306, 178, QImage::Format_RGB32 );
    card.fill ( Qt::white );
    QPainter p ( &card );
    p.fillRect ( 0, 0, card.width (), 124, color );
    auto component = [] ( qreal c )
    {
        return c <= .04045 ? c / 12.92 : std::pow ( ( c + .055 ) / 1.055, 2.4 );
    };
    const double luma  = .2126 * component ( color.redF () ) + .7152 * component ( color.greenF () )
                       + .0722 * component ( color.blueF () );
    const auto   title = color.name ().toUpper ();
    const auto   value =
        QStringLiteral ( "rgb(%1, %2, %3)" ).arg ( color.red () ).arg ( color.green () ).arg ( color.blue () );
    QFont font = family;
    font.setWeight ( QFont::DemiBold );
    font.setPixelSize ( 29 );
    p.setFont ( font );
    p.setPen ( luma > .179 ? Qt::black : Qt::white );
    QRect a, b;
    p.drawText ( QRect ( 19, 69, 270, 43 ), Qt::AlignVCenter | Qt::AlignLeft, title, &a );
    font.setPixelSize ( 17 );
    font.setWeight ( QFont::Medium );
    p.setFont ( font );
    p.setPen ( QColor ( "#24313d" ) );
    p.drawText ( QRect ( 19, 124, 270, 54 ), Qt::AlignVCenter | Qt::AlignLeft, value, &b );
    *words = { { QRectF ( a ), title, 1 }, { QRectF ( b ), value, 2 } };
    return card;
}
QImage pinNote ( const QString& text, QFont font, PinWords* words )
{
    if ( text.isEmpty () || text.size () > 32000 )
        return {};
    font.setPixelSize ( 18 );
    QTextOption option;
    option.setWrapMode ( QTextOption::WrapAtWordBoundaryOrAnywhere );
    auto raw = text;
    raw.replace ( "\r\n", "\n" ).replace ( '\r', '\n' ).replace ( QChar ( '\n' ), QChar::LineSeparator );
    QTextLayout layout ( raw, font );
    layout.setTextOption ( option );
    layout.setCacheEnabled ( true );
    qreal width = 0, y = 22;
    int   lineNo = 0, previous = 0;
    layout.beginLayout ();
    while ( true )
    {
        auto line = layout.createLine ();
        if ( !line.isValid () )
            break;
        line.setLineWidth ( 620 );
        line.setPosition ( { 22, y } );
        width           = qMax ( width, line.naturalTextWidth () );
        const int start = line.textStart (), end = start + line.textLength ();
        ++lineNo;
        for ( int pos = start; pos < end; )
        {
            const auto c     = raw.at ( pos );
            const int  begin = pos;
            pos              = qMin ( end, layout.nextCursorPosition ( pos ) );
            if ( pos <= begin )
                pos = begin + 1;
            if ( c.isSpace () )
                continue;
            while ( pos < end && !isCjk ( c ) && !isCjk ( raw.at ( pos ) ) && !raw.at ( pos ).isSpace () )
                ++pos;
            const auto x0 = line.cursorToX ( begin ), x1 = line.cursorToX ( pos );
            auto       separator = previous == begin ? QStringLiteral ( "" ) : raw.mid ( previous, begin - previous );
            separator.replace ( QChar::LineSeparator, QChar ( '\n' ) );
            words->append (
                { QRectF ( qMin ( x0, x1 ), y, std::abs ( x1 - x0 ), line.height () ),
                    raw.mid ( begin, pos - begin ),
                    lineNo,
                    separator }
            );
            previous = pos;
        }
        y += line.height () + 3;
        if ( y > 8000 )
        {
            layout.endLayout ();
            words->clear ();
            return {};
        }
    }
    layout.endLayout ();
    QImage image ( qCeil ( width ) + 44, qCeil ( y ) + 19, QImage::Format_RGB32 );
    image.fill ( QColor ( "#fffbe5" ) );
    QPainter p ( &image );
    p.setPen ( QColor ( "#20333c" ) );
    layout.draw ( &p, {} );
    return image;
}
