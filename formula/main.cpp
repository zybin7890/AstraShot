// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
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

QImage inkBox ( const QImage& source )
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
    auto      roundUp = [] ( int n )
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
        // The model may greatly overestimate the font size of large typesetting.
        // Try adjacent buckets and smaller proportional scales on uncertain text.
        auto         original = inkBox ( paper );
        const int    w        = image.width ();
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
