#include "qrcode.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <QPainter>
#include <ReadBarcode.h>

namespace
{
QImage luminance ( const QImage& image )
{
    // Screenshots already use native 32-bit pixels. Composite premultiplied
    // alpha on white as part of that same scan, without another RGB image.
    if ( image.format () == QImage::Format_RGB32 || image.format () == QImage::Format_ARGB32_Premultiplied )
    {
        QImage gray ( image.size (), QImage::Format_Grayscale8 );
        if ( gray.isNull () )
            return {};
        const bool alpha = image.hasAlphaChannel ();
        for ( int y = 0; y < image.height (); ++y )
        {
            const auto row = reinterpret_cast<const QRgb*> ( image.constScanLine ( y ) );
            auto       out = gray.scanLine ( y );
            for ( int x = 0; x < image.width (); ++x )
                out[ x ] = uchar ( qGray ( row[ x ] ) + ( alpha ? 255 - qAlpha ( row[ x ] ) : 0 ) );
        }
        return gray;
    }
    if ( !image.hasAlphaChannel () )
        return image.convertToFormat ( QImage::Format_Grayscale8 );

    // Imported PNGs can have transparent black in both the quiet zone and the white cells.
    QImage gray ( image.size (), QImage::Format_Grayscale8 );
    if ( !gray.isNull () )
    {
        gray.fill ( Qt::white );
        QPainter painter ( &gray );
        painter.drawImage ( gray.rect (), image, image.rect () );
    }
    return gray;
}

QList<QrCode> decode ( const QImage& gray, const ZXing::ReaderOptions& options, QSize original )
{
    if ( gray.isNull () )
        return {};
    const ZXing::ImageView
    view ( gray.constBits (), gray.width (), gray.height (), ZXing::ImageFormat::Lum, int ( gray.bytesPerLine () ) );
    const double  sx = double ( original.width () ) / gray.width ();
    const double  sy = double ( original.height () ) / gray.height ();
    QList<QrCode> result;
    for ( const auto& symbol : ZXing::ReadBarcodes ( view, options ) )
    {
        if ( !symbol.isValid () )
            continue;
        QrCode code{ QString::fromStdString ( symbol.text () ), {} };
        if ( code.text.isEmpty () )
            continue;
        for ( const auto& p : symbol.position () )
            code.corners << QPointF (
                std::clamp ( p.x * sx, 0., double ( original.width () ) ),
                std::clamp ( p.y * sy, 0., double ( original.height () ) )
            );
        result.append ( std::move ( code ) );
    }
    return result;
}

// A clean, upright crop can be sampled directly, even at one pixel per module.
// Keep the general finder for mixed scenes, decorated codes and arbitrary angles.
QList<QrCode> tryCrop ( const QImage& gray, ZXing::ReaderOptions options, bool& framed )
{
    const int w = gray.width (), h = gray.height ();
    if ( std::max ( w, h ) > 1400 || std::abs ( w - h ) > std::min ( w, h ) / 4 )
        return {};
    int low = 255, high = 0;
    for ( int y = 0; y < h; y += std::max ( 1, h / 37 ) )
    {
        auto row = gray.constScanLine ( y );
        for ( int x = 0; x < w; x += std::max ( 1, w / 37 ) )
        {
            low  = std::min ( low, int ( row[ x ] ) );
            high = std::max ( high, int ( row[ x ] ) );
        }
    }
    if ( high - low < 8 )
        return {};
    const int  threshold = ( low + high ) / 2;
    const auto first = gray.constScanLine ( 0 ), last = gray.constScanLine ( h - 1 );
    const bool inverted = first[ 0 ] <= threshold;
    if ( inverted != ( first[ w - 1 ] <= threshold ) || inverted != ( last[ 0 ] <= threshold )
         || inverted != ( last[ w - 1 ] <= threshold ) )
        return {};

    framed = true;
    options.isPure ( true ).binarizer ( ZXing::Binarizer::FixedThreshold );
    if ( !inverted && low < 84 && high > 170 )
        return decode ( gray, options, gray.size () );

    QImage binary ( gray.size (), QImage::Format_Grayscale8 );
    if ( binary.isNull () )
        return {};
    for ( int y = 0; y < h; ++y )
    {
        const auto in  = gray.constScanLine ( y );
        auto       out = binary.scanLine ( y );
        for ( int x = 0; x < w; ++x )
            out[ x ] = inverted == ( in[ x ] <= threshold ) ? 255 : 0;
    }
    return decode ( binary, options, gray.size () );
}

// On soft, small crops recover blurred module edges using four neighbours.
QImage sharpen ( const QImage& gray )
{
    QImage image = gray.copy ();
    if ( image.isNull () )
        return {};
    constexpr int radius = 3;
    for ( int y = radius; y < gray.height () - radius; ++y )
    {
        const auto row = gray.constScanLine ( y ), above = gray.constScanLine ( y - radius ),
                   below = gray.constScanLine ( y + radius );
        auto       out   = image.scanLine ( y );
        for ( int x = radius; x < gray.width () - radius; ++x )
        {
            const auto smooth = ( row[ x - radius ] + row[ x + radius ] + above[ x ] + below[ x ] ) / 4;
            out[ x ]          = uchar ( std::clamp ( 2 * row[ x ] - smooth, 0, 255 ) );
        }
    }
    return image;
}
} // namespace

QList<QrCode> readQrCodes ( const QImage& image )
{
    if ( image.isNull () || image.width () < 11 || image.height () < 11 || image.width () > 65535
         || image.height () > 65535
         || qint64 ( image.width () + 3 ) * image.height () > std::numeric_limits<int>::max () )
        return {};
    try
    {
        const auto gray = luminance ( image );
        if ( gray.isNull () )
            return {};
        ZXing::ReaderOptions options;
        options.formats ( ZXing::BarcodeFormat::QRCode ).textMode ( ZXing::TextMode::Plain ).tryDownscale ( false );
        bool framed = false;
        auto result = tryCrop ( gray, options, framed );
        if ( !result.isEmpty () )
            return result;
        result = decode ( gray, options, image.size () );
        if ( !result.isEmpty () )
            return result;
        const int side = std::max ( gray.width (), gray.height () );
        if ( side > 100 && side <= 512 && std::min ( gray.width (), gray.height () ) * 4 >= side * 3 )
            result = decode ( sharpen ( gray ), options, image.size () );
        // Give small, tilted modules a second sampling grid. Avoid upscaling
        // screen-sized images or noisy backgrounds without a quiet zone.
        if ( result.isEmpty () && ( side <= 100 || ( framed && side <= 256 ) ) )
        {
            const int factor = side <= 100 ? 3 : 2;
            if ( side <= 100 )
                options.binarizer ( ZXing::Binarizer::GlobalHistogram );
            const auto enlarged =
                gray.scaled ( gray.size () * factor, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
            result = decode ( enlarged, options, image.size () );
        }
        return result;
    }
    catch ( const std::exception& )
    {
        return {};
    }
}
