// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
// Uses the RapidLaTeXOCR model interface. Upstream notices are in this directory.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <onnxruntime_cxx_api.h>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRegularExpression>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace
{
using Runtime          = Ort::Session;
constexpr int maxWidth = 672, maxHeight = 192, stride = 32;

QImage readScreenshot ()
{
    constexpr auto          maxBytes = 64 * 1024 * 1024;
    QByteArray              data;
    std::array<char, 16384> block;
    while ( auto count = std::fread ( block.data (), 1, block.size (), stdin ) )
    {
        if ( data.size () + qsizetype ( count ) > maxBytes )
            return {};
        data.append ( block.data (), qsizetype ( count ) );
    }
    if ( std::ferror ( stdin ) )
        return {};
    QBuffer buffer ( &data );
    buffer.open ( QIODevice::ReadOnly );
    QImageReader reader ( &buffer, "png" );
    const auto   size = reader.size ();
    if ( size.isEmpty () || qint64 ( size.width () ) * size.height () > 16000000 )
        return {};
    return reader.read ();
}

QImage inkBox ( const QImage& source, QSize* extent = nullptr )
{
    auto   gray = source.convertToFormat ( QImage::Format_Grayscale8 );
    int    lo = 255, hi = 0;
    qint64 sum = 0;
    for ( int y = 0; y < gray.height (); y++ )
    {
        const auto* line = gray.constScanLine ( y );
        for ( int x = 0; x < gray.width (); x++ )
        {
            int q = line[ x ];
            lo    = qMin ( lo, q );
            hi    = qMax ( hi, q );
            sum += q;
        }
    }
    if ( hi - lo < 6 )
        return {};
    const bool invert = 2 * sum < qint64 ( lo + hi ) * gray.width () * gray.height ();
    int        left = gray.width (), top = gray.height (), right = -1, bottom = -1;
    for ( int y = 0; y < gray.height (); y++ )
    {
        auto* line = gray.scanLine ( y );
        for ( int x = 0; x < gray.width (); x++ )
        {
            const int value = ( invert ? hi - line[ x ] : line[ x ] - lo ) * 255 / ( hi - lo );
            line[ x ]       = uchar ( value );
            if ( value >= 128 )
                continue;
            left   = qMin ( x, left );
            right  = qMax ( x, right );
            top    = qMin ( y, top );
            bottom = qMax ( y, bottom );
        }
    }
    if ( left >= right || top >= bottom )
        return {};
    const int w = right - left + 1, h = bottom - top + 1;
    if ( extent )
        *extent = QSize ( w, h );
    auto roundUp = [] ( int n )
    {
        return ( n + stride - 1 ) / stride * stride;
    };
    QImage out ( roundUp ( w ), roundUp ( h ), QImage::Format_Grayscale8 );
    out.fill ( 255 );
    for ( int row = 0; row < h; row++ )
        std::copy_n ( gray.constScanLine ( top + row ) + left, w, out.scanLine ( row ) );
    return out;
}
QImage fit ( QImage img )
{
    if ( img.width () <= maxWidth && img.height () <= maxHeight )
        return img;
    return img.scaled ( maxWidth, maxHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation );
}

Ort::Value vision ( Runtime& model, const QImage& image )
{
    const int w = image.width (), h = image.height ();
    if ( w <= 0 || h <= 0 || w > maxWidth || h > maxHeight )
        throw std::runtime_error ( "size" );
    std::vector<float> pixels ( w * h );
    for ( int y = 0; y < h; y++ )
    {
        const auto* p = image.constScanLine ( y );
        for ( int x = 0; x < w; x++ )
            pixels[ y * w + x ] = ( float ( p[ x ] ) - 202.2405f ) / ( 0.1738f * 255 );
    }
    const std::array<int64_t, 4> dims = { 1, 1, h, w };
    auto                         cpu  = Ort::MemoryInfo::CreateCpu ( OrtArenaAllocator, OrtMemTypeDefault );
    auto data = Ort::Value::CreateTensor<float> ( cpu, pixels.data (), pixels.size (), dims.data (), dims.size () );
    const char *input = "input", *output = "output";
    return std::move ( model.Run ( Ort::RunOptions{ nullptr }, &input, &data, 1, &output, 1 ).front () );
}
QImage prepare ( Runtime& sizer, QImage image )
{
    const auto cleaned = fit ( inkBox ( image ) );
    if ( cleaned.isNull () )
        return {};
    QImage result;
    int    width = cleaned.width (), height = cleaned.height ();
    for ( int i = 0; i < 10; ++i )
    {
        result = inkBox ( fit ( cleaned.scaled ( width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation ) ) );
        if ( result.isNull () )
            return {};
        auto       scores = vision ( sizer, result );
        const auto count  = scores.GetTensorTypeAndShapeInfo ().GetElementCount ();
        if ( count == 0 || count > maxWidth / stride )
            throw std::runtime_error ( "resizer" );
        const auto* p    = scores.GetTensorData<float> ();
        const int   next = ( 1 + int ( std::max_element ( p, p + count ) - p ) ) * stride;
        if ( next == result.width () )
            break;
        height = qBound ( 1, height * next / result.width (), maxHeight * 2 );
        width  = next;
    }
    return result;
}

QStringList vocabulary ( const QString& path )
{
    QFile file ( path );
    if ( !file.open ( QFile::ReadOnly ) )
        return {};
    const auto entries = QJsonDocument::fromJson ( file.readAll () )
                             .object ()
                             .value ( "model" )
                             .toObject ()
                             .value ( "vocab" )
                             .toObject ();
    if ( entries.isEmpty () )
        return {};
    QStringList tokens;
    tokens.resize ( entries.size () );
    for ( auto it = entries.begin (); it != entries.end (); ++it )
    {
        int id = it.value ().toInt ( -1 );
        if ( id < 0 || id >= tokens.size () || !tokens[ id ].isEmpty () )
            return {};
        tokens[ id ] = it.key ();
    }
    return tokens;
}
QString tidy ( const QString& input )
{
    QString result;
    bool    space = false;
    for ( const auto ch : input )
    {
        if ( ch.isSpace () || ch == QChar ( 0x120 ) )
        {
            space = true;
            continue;
        }
        if ( space && !result.isEmpty ()
             && ( ( result.back ().isLetter () && ch.isLetter () ) || result.back () == '\\' ) )
            result += ' ';
        result += ch;
        space = false;
    }
    static const QRegularExpression op ( QStringLiteral ( R"(\\operatorname\*?\{([a-zA-Z ]+)\})" ) );
    for ( auto match = op.match ( result ); match.hasMatch (); )
    {
        auto name = match.captured ( 1 ).remove ( ' ' );
        result.replace ( match.capturedStart ( 1 ), match.capturedLength ( 1 ), name );
        match = op.match ( result, match.capturedStart ( 1 ) + name.size () + 1 );
    }
    return result;
}

struct Reading
{
    QString latex;
    double  loss = 1e6, peak = 1e6;
    bool    reliable () const
    {
        return !latex.isEmpty () && loss < .014 && peak < .12;
    }
};
Reading decode ( Runtime& decoder, Ort::Value features, const QStringList& vocab )
{
    constexpr int                        lengthLimit = 256;
    std::array<int64_t, lengthLimit + 1> ids{};
    std::array<bool, lengthLimit + 1>    mask{};
    ids[ 0 ] = 1;
    mask.fill ( true );
    const char*               names[] = { "x", "mask", "context" };
    const char*               output  = "output";
    auto                      cpu     = Ort::MemoryInfo::CreateCpu ( OrtArenaAllocator, OrtMemTypeDefault );
    std::array<Ort::Value, 3> inputs  = { Ort::Value ( nullptr ), Ort::Value ( nullptr ), std::move ( features ) };
    QString                   text;
    double                    sum = 0, peak = 0;
    for ( int n = 1; n <= lengthLimit; n++ )
    {
        const int64_t dims[] = { 1, n };
        inputs[ 0 ]          = Ort::Value::CreateTensor<int64_t> ( cpu, ids.data (), n, dims, 2 );
        inputs[ 1 ]          = Ort::Value::CreateTensor<bool> ( cpu, mask.data (), n, dims, 2 );
        auto values = decoder.Run ( Ort::RunOptions{ nullptr }, names, inputs.data (), inputs.size (), &output, 1 );
        const auto dimsOut = values[ 0 ].GetTensorTypeAndShapeInfo ().GetShape ();
        if ( dimsOut.size () != 3 || dimsOut[ 0 ] != 1 || dimsOut[ 1 ] != n || dimsOut[ 2 ] != 8000 )
            throw std::runtime_error ( "decoder" );
        const auto* logits = values[ 0 ].GetTensorData<float> () + ( n - 1 ) * dimsOut[ 2 ];
        const auto  best   = std::max_element ( logits, logits + dimsOut[ 2 ] );
        auto        id     = best - logits;
        if ( !std::isfinite ( *best ) || id < 2 || id >= vocab.size () )
            return {};
        double scale = 0;
        for ( int i = 0; i < dimsOut[ 2 ]; i++ )
            scale += std::exp ( double ( logits[ i ] - *best ) );
        const double loss = std::log ( scale );
        sum += loss;
        peak = qMax ( peak, loss );
        if ( n >= 24 && sum / n > .20 )
            return {};
        if ( id == 2 )
        {
            if ( text.isEmpty () )
                return {};
            return { tidy ( text ), sum / n, peak };
        }
        text += vocab[ id ];
        ids[ n ] = id;
        if ( n >= 24 && std::equal ( ids.begin () + n - 17, ids.begin () + n + 1, ids.begin () + n - 23 ) )
            return {};
    }
    return {};
}

// A standalone grid can resemble two fractions to a single-line OCR model.
// Keep the printed glyphs, replace only their layout with inline separators,
// then require independent readings to agree before reconstructing the grid.
struct Band
{
    int begin, end;
    int size () const
    {
        return end - begin;
    }
};
QList<Band> projections ( const QImage& image, bool rows, int gap )
{
    QList<Band> out;
    const int   length = rows ? image.height () : image.width ();
    const int   count  = rows ? image.width () : image.height ();
    for ( int i = 0; i < length; ++i )
    {
        bool ink = false;
        for ( int j = 0; j < count && !ink; ++j )
            ink = image.constScanLine ( rows ? i : j )[ rows ? j : i ] < 128;
        if ( !ink )
            continue;
        if ( out.isEmpty () || i - out.last ().end >= gap )
            out.append ( Band{ i, i + 1 } );
        else
            out.last ().end = i + 1;
    }
    return out;
}

// Require mirrored parentheses or straight brackets with caps at both ends.
// Allow a gap in the middle where an extensible delimiter may be joined.
QString removeFences ( QImage& img )
{
    const int w = img.width (), h = img.height ();
    int       tips = 0, caps = 0, shaft = 0;
    for ( int y = 0; y < h; ++y )
    {
        auto* line = img.scanLine ( y );
        int   l = 0, r = w;
        while ( l < w && line[ l ] >= 128 )
            ++l;
        while ( r > l && line[ r - 1 ] >= 128 )
            --r;
        const int edge = qMin ( y, h - 1 - y );
        if ( edge > h / 4 && ( l == w || ( l > h / 18 && w - r > h / 18 ) ) )
            continue;
        if ( l == w )
            return {};
        if ( qAbs ( l - ( w - r ) ) > qMax ( 2, h / 40 ) || r - l < w / 3 )
            return {};
        int a = l, b = r;
        while ( a < r && line[ a ] < 128 )
            ++a;
        while ( b > l && line[ b - 1 ] < 128 )
            --b;
        if ( a >= b || a > w / 3 || w - b > w / 3 || qAbs ( ( a - l ) - ( r - b ) ) > qMax ( 2, h / 36 ) )
            return {};
        if ( edge < h / 16 )
        {
            if ( l >= h / 20 && w - r >= h / 20 )
                ++tips;
            if ( l <= 1 && w - r <= 1 && a >= qMax ( 3, h / 14 ) && w - b >= qMax ( 3, h / 14 ) )
                ++caps;
        }
        if ( edge > h / 4 && l <= h / 18 && w - r <= h / 18 && a - l <= h / 16 && r - b <= h / 16 )
            ++shaft;
        std::fill_n ( line, a + 1, 255 );
        std::fill ( line + b - 1, line + w, 255 );
    }
    if ( shaft < h / 8 )
        return {};
    if ( tips >= h / 12 )
        return QStringLiteral ( "pmatrix" );
    if ( caps >= qMax ( 2, h / 40 ) )
        return QStringLiteral ( "bmatrix" );
    return {};
}

QString matrixReading (
    const QImage&      original,
    QSize              bounds,
    Runtime&           encoder,
    Runtime&           decoder,
    const QStringList& vocab
)
{
    if ( bounds.height () < 44 || bounds.height () > 768 || bounds.width () < 44 || bounds.width () > 2048 )
        return {};
    QImage img = original.copy ( QRect ( QPoint (), bounds ) );
    if ( img.isNull () )
        return {};
    const auto env = removeFences ( img );
    if ( env.isEmpty () )
        return {};
    // Estimate the type size from row pitch. Keep touching digits together,
    // but split columns on sustained whitespace across the entire grid.
    const auto rows = projections ( img, true, qMax ( 2, bounds.height () / 22 ) );
    if ( rows.size () < 2 || rows.size () > 4 )
        return {};
    const double pitch =
        ( rows.last ().begin + rows.last ().end - rows.first ().begin - rows.first ().end ) * .5 / ( rows.size () - 1 );
    const double em = pitch / 1.4;
    if ( em < 12 )
        return {};
    const auto cols = projections ( img, false, qRound ( em * .55 ) );
    if ( cols.size () < 2 || cols.size () > 4 )
        return {};
    const int    n = rows.size () * cols.size (), margin = qRound ( em * .36 ), sep = qRound ( em * .70 );
    QList<QRect> glyphs;
    QList<bool>  negative;
    for ( auto row : rows )
    {
        // A thin horizontal fraction rule is not a row of cells.
        if ( row.size () < em * .25 || row.size () > em * 1.05 )
            return {};
        for ( auto col : cols )
        {
            QRect box ( col.begin, row.begin, col.size (), row.size () );
            auto  glyph = img.copy ( box );
            auto  x = projections ( glyph, false, 1 ), y = projections ( glyph, true, 1 );
            if ( x.isEmpty () || y.isEmpty () )
                return {};
            QRect rect (
                x.first ().begin,
                y.first ().begin,
                x.last ().end - x.first ().begin,
                y.last ().end - y.first ().begin
            );
            if ( rect.height () < em * .24 || rect.width () > 2 * em )
                return {};
            glyphs.append ( rect.translated ( box.topLeft () ) );
            // Verify any leading minus in the image as well: the line model
            // sometimes drops one even when its probability is high.
            const auto first   = x.first ();
            auto       mark    = glyph.copy ( first.begin, 0, first.size (), glyph.height () );
            auto       strokes = projections ( mark, true, 1 );
            negative.append (
                x.size () > 1 && first.size () > em * .35 && strokes.size () == 1 && strokes.first ().size () < em * .14
            );
        }
    }
    // Retain each glyph's baseline within its original row. The synthetic
    // separator must be read back exactly once between consecutive cells.
    auto read = [ & ] ( int start, int end, char separator, int target ) -> QStringList
    {
        int span = ( end - start - 1 ) * ( margin * 2 + sep );
        for ( int i = start; i < end; ++i )
            span += glyphs[ i ].width ();
        QImage line ( span, qCeil ( em * 1.6 ), QImage::Format_Grayscale8 );
        if ( line.isNull () )
            return {};
        line.fill ( 255 );
        QPainter p ( &line );
        p.setRenderHint ( QPainter::Antialiasing );
        double center = line.height () * .48;
        int    x      = 0;
        for ( int i = start; i < end; ++i )
        {
            auto g   = glyphs.at ( i );
            auto row = rows.at ( i / cols.size () );
            int  y   = qRound ( center + g.top () - ( row.begin + row.end ) * .5 - em * .055 );
            p.drawImage ( x, y, img, g.x (), g.y (), g.width (), g.height () );
            x += g.width ();
            if ( i + 1 == end )
                break;
            x += margin;
            double thick = em * .048;
            auto   bar   = [ & ] ( double dy )
            {
                p.fillRect ( QRectF ( x, center + dy - thick * .5, sep, thick ), Qt::black );
            };
            if ( separator == '+' )
            {
                bar ( 0 );
                p.fillRect ( QRectF ( x + sep * .5 - thick * .5, center - sep * .5, thick, sep ), Qt::black );
            }
            else
            {
                bar ( -em * .09 );
                bar ( em * .09 );
            }
            x += margin + sep;
        }
        p.end ();
        auto bands = projections ( line, true, 1 );
        if ( bands.isEmpty () )
            return {};
        const int top = bands.first ().begin, height = bands.last ().end - top;
        if ( qint64 ( span ) * target > qint64 ( maxWidth ) * height )
            return {};
        auto input = inkBox ( line.copy ( 0, top, span, height ).scaledToHeight ( target, Qt::SmoothTransformation ) );
        if ( input.isNull () || input.width () > maxWidth )
            return {};
        const auto result = decode ( decoder, vision ( encoder, input ), vocab );
        auto       values = result.latex.split ( separator );
        if ( result.loss > .045 || result.peak > .40 || values.size () != end - start )
            return {};
        static const QRegularExpression scalar ( QStringLiteral ( R"(^-?(?:[0-9]+|[a-zA-Z]|\\[a-zA-Z]+)$)" ) );
        for ( int i = start; i < end; ++i )
        {
            const auto& v = values.at ( i - start );
            if ( !scalar.match ( v ).hasMatch () || v.startsWith ( '-' ) != negative.at ( i ) )
                return {};
        }
        return values;
    };
    auto consensus = [ & ] ( int start, int end ) -> QStringList
    {
        auto a = read ( start, end, '=', 12 ), b = read ( start, end, '+', 14 );
        if ( a == b )
            return a;
        auto c = b.isEmpty () ? read ( start, end, '+', 12 ) : read ( start, end, '=', 14 );
        return c == a || c == b ? c : QStringList{};
    };
    QStringList values;
    for ( int start = 0; start < n; )
    {
        const int end   = n - start > 8 ? n / 2 : n;
        auto      group = consensus ( start, end );
        // Long or repetitive runs may lose a cell. Split a rejected run
        // once, keeping at least three cells and two agreeing reads per half.
        if ( group.isEmpty () && end - start >= 6 )
        {
            const int  mid  = ( start + end ) / 2;
            const auto left = consensus ( start, mid );
            if ( left.isEmpty () )
                return {};
            values += left;
            group = consensus ( mid, end );
        }
        if ( group.isEmpty () )
            return {};
        values += group;
        start = end;
    }
    QStringList lines;
    for ( int i = 0; i < n; i += cols.size () )
        lines.append ( values.mid ( i, cols.size () ).join ( '&' ) );
    return QStringLiteral ( "\\begin{%1}%2\\end{%1}" ).arg ( env, lines.join ( QStringLiteral ( "\\\\" ) ) );
}

QString recognize ( QImage image, const QDir& models )
{
    auto vocab = vocabulary ( models.filePath ( "tokenizer.json" ) );
    if ( vocab.isEmpty () )
        throw std::runtime_error ( "tokenizer" );
    Ort::Env            env ( ORT_LOGGING_LEVEL_ERROR, "AstraFormula" );
    Ort::SessionOptions opts;
    opts.SetIntraOpNumThreads ( 3 );
    opts.SetInterOpNumThreads ( 1 );
    opts.SetGraphOptimizationLevel ( GraphOptimizationLevel::ORT_ENABLE_BASIC );
    auto open = [ & ] ( const char* filename )
    {
        auto path = models.filePath ( filename );
#ifdef _WIN32
        return Runtime ( env, path.toStdWString ().c_str (), opts );
#else
        return Runtime ( env, QFile::encodeName ( path ).constData (), opts );
#endif
    };
    if ( image.hasAlphaChannel () )
    {
        QImage paper ( image.size (), QImage::Format_RGB32 );
        paper.fill ( Qt::white );
        QPainter p ( &paper );
        p.drawImage ( 0, 0, image );
        p.end ();
        image = paper;
    }
    const auto paper = image;
    {
        auto sizer = open ( "image_resizer.onnx" );
        image      = prepare ( sizer, std::move ( image ) );
        if ( image.isNull () )
            return {};
    }
    auto encoder = open ( "encoder.onnx" );
    auto decoder = open ( "decoder.onnx" );
    auto best    = decode ( decoder, vision ( encoder, image ), vocab );
    if ( !best.reliable () )
    {
        QSize      extent;
        const auto original = inkBox ( paper, &extent );
        const auto matrix   = matrixReading ( original, extent, encoder, decoder, vocab );
        if ( !matrix.isEmpty () )
            return matrix;

        // The model may greatly overestimate the font size of large typesetting.
        // Try adjacent buckets and smaller proportional scales on uncertain text.
        const int    w = image.width ();
        QList<QSize> seen{ image.size () };
        for ( const int width : { w - stride, w * 2 / 3, w / 2, w + stride, w * 3 / 4 } )
        {
            if ( width < stride || width > maxWidth || original.isNull () )
                continue;
            auto size = original.size ().scaled ( width, maxHeight, Qt::KeepAspectRatio );
            auto alt  = inkBox ( original.scaled ( size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation ) );
            if ( alt.isNull () || seen.contains ( alt.size () ) )
                continue;
            seen.append ( alt.size () );
            auto candidate = decode ( decoder, vision ( encoder, alt ), vocab );
            if ( candidate.loss < best.loss )
                best = std::move ( candidate );
            if ( best.reliable () )
                break;
        }
    }
    return best.loss > .11 ? QString () : best.latex;
}
} // namespace
int main ( int argc, char** argv )
{
    QCoreApplication app ( argc, argv );
#ifdef _WIN32
    _setmode ( _fileno ( stdin ), _O_BINARY );
    _setmode ( _fileno ( stdout ), _O_BINARY );
#endif
    const QDir folder ( QCoreApplication::applicationDirPath () + "/models" );
    const auto image = readScreenshot ();
    if ( image.isNull () )
        return 2;
    try
    {
        const auto text = recognize ( image, folder ).toUtf8 ();
        if ( text.isEmpty () )
            return 3;
        return fwrite ( text.data (), 1, text.size (), stdout ) == size_t ( text.size () ) ? 0 : 5;
    }
    catch ( const std::exception& e )
    {
        std::fprintf ( stderr, "Model error: %s\n", e.what () );
        return 4;
    }
}
