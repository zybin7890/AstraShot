#include "qrcode.h"

#include <algorithm>
#include <array>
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

// White ink on a transparent canvas and colours of equal brightness can
// both disappear on conversion to grey. Extract the most distinct channel.
QImage contrastPlane ( const QImage& image )
{
    const QImage rgb = image.convertToFormat ( QImage::Format_RGBA8888_Premultiplied );
    if ( rgb.isNull () )
        return {};
    std::array<int, 3> low = { 255, 255, 255 }, high = {};
    for ( int y = 0; y < rgb.height (); y += std::max ( 1, rgb.height () / 37 ) )
    {
        auto row = rgb.constScanLine ( y );
        for ( int x = 0; x < rgb.width (); x += std::max ( 1, rgb.width () / 37 ) )
            for ( int c = 0; c < 3; ++c )
            {
                low[ c ]  = std::min ( low[ c ], int ( row[ 4 * x + c ] ) );
                high[ c ] = std::max ( high[ c ], int ( row[ 4 * x + c ] ) );
            }
    }
    int channel = 0;
    for ( int c = 1; c < 3; ++c )
        if ( high[ c ] - low[ c ] > high[ channel ] - low[ channel ] )
            channel = c;
    if ( high[ channel ] - low[ channel ] < 8 )
        return {};
    QImage plane ( rgb.size (), QImage::Format_Grayscale8 );
    if ( plane.isNull () )
        return {};
    for ( int y = 0; y < rgb.height (); ++y )
    {
        const auto row = rgb.constScanLine ( y );
        auto       out = plane.scanLine ( y );
        for ( int x = 0; x < rgb.width (); ++x )
            out[ x ] = row[ 4 * x + channel ];
    }
    return plane;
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

// ZXing ignores contrast differences <= 24 in its local 8px windows.
// Look for repeated pairs of faint tones on sparse rows so that a full
// contrast QR elsewhere on the same screenshot cannot mask them.
void recoverFaint ( const QImage& gray, ZXing::ReaderOptions options, QList<QrCode>& result )
{
    const int w = gray.width (), h = gray.height ();
    struct Band
    {
        int   votes = 0;
        QRect region;
    };
    std::array<Band, 256> bands = {};
    for ( int y = 0; y < h; y += 6 )
    {
        const auto row = gray.constScanLine ( y );
        for ( int x = 0; x + 16 <= w; x += 16 )
        {
            int lo = 255, hi = 0;
            for ( int i = 0; i < 16; ++i )
            {
                lo = std::min ( lo, int ( row[ x + i ] ) );
                hi = std::max ( hi, int ( row[ x + i ] ) );
            }
            if ( hi - lo >= 6 && hi - lo <= 24 )
            {
                // Flat panel edges show only one transition.
                const int middle = ( lo + hi ) / 2;
                int       edges  = 0;
                for ( int i = 1; i < 16; ++i )
                    edges += ( row[ x + i - 1 ] > middle ) != ( row[ x + i ] > middle );
                if ( edges < 2 )
                    continue;
                auto& band = bands[ middle ];
                ++band.votes;
                band.region |= QRect ( x, y, 16, 1 );
            }
        }
    }
    options.binarizer ( ZXing::Binarizer::FixedThreshold );
    // Keep work bounded on noisy screenshots. Suppress adjacent peaks so
    // antialiasing does not spend all passes on the same pair of colours.
    for ( int pass = 0; pass < 3; ++pass )
    {
        auto peak = std::max_element (
            bands.cbegin (),
            bands.cend (),
            [] ( const Band& a, const Band& b )
            {
                return a.votes < b.votes;
            }
        );
        if ( peak->votes < 8 )
            return;
        const int   level  = int ( peak - bands.cbegin () );
        const QRect region = peak->region.adjusted ( -24, -24, 24, 24 ) & gray.rect ();
        for ( int i = std::max ( 0, level - 3 ); i <= std::min ( 255, level + 3 ); ++i )
            bands[ i ].votes = 0;
        QImage patch ( region.size (), QImage::Format_Grayscale8 );
        if ( patch.isNull () )
            return;
        for ( int y = 0; y < region.height (); ++y )
        {
            const auto row = gray.constScanLine ( region.top () + y ) + region.left ();
            auto       out = patch.scanLine ( y );
            for ( int x = 0; x < region.width (); ++x )
                out[ x ] = row[ x ] <= level ? 0 : 255;
        }
        for ( auto code : decode ( patch, options, patch.size () ) )
        {
            code.corners.translate ( region.topLeft () );
            const auto center = code.corners.boundingRect ().center ();
            const bool seen   = std::any_of (
                result.cbegin (),
                result.cend (),
                [ & ] ( const QrCode& old )
                {
                    return old.corners.boundingRect ().contains ( center );
                }
            );
            if ( !seen )
                result.append ( std::move ( code ) );
        }
    }
}

// A clean, upright crop can be sampled directly, even at one pixel per module.
// Keep the general finder for mixed scenes, decorated codes and arbitrary angles.
QList<QrCode> tryCrop ( QImage& gray, const QImage& original, ZXing::ReaderOptions options, bool& framed )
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
    {
        auto channel = contrastPlane ( original );
        if ( !channel.isNull () )
            gray = channel;
        return {};
    }
    const int  threshold = ( low + high ) / 2;
    const auto first = gray.constScanLine ( 0 ), last = gray.constScanLine ( h - 1 );
    const bool inverted = first[ 0 ] <= threshold;
    framed              = inverted == ( first[ w - 1 ] <= threshold ) && inverted == ( last[ 0 ] <= threshold )
                       && inverted == ( last[ w - 1 ] <= threshold );
    options.isPure ( true ).binarizer ( ZXing::Binarizer::FixedThreshold );
    // Cropping off the quiet zone leaves finder ink in the corners.
    if ( ( !framed && high - low > 40 ) || ( !inverted && low < 84 && high > 170 ) )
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
    auto codes = decode ( binary, options, gray.size () );
    if ( codes.isEmpty () && std::max ( w, h ) <= 100 )
    {
        binary.invertPixels ();
        codes = decode ( binary, options, gray.size () );
    }
    if ( codes.isEmpty () && high - low <= 40 )
        codes = decode ( binary, options.isPure ( false ), gray.size () );
    return codes;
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
        auto gray = luminance ( image );
        if ( gray.isNull () )
            return {};
        ZXing::ReaderOptions options;
        options.formats ( ZXing::BarcodeFormat::QRCode ).textMode ( ZXing::TextMode::Plain ).tryDownscale ( false );
        bool framed = false;
        auto result = tryCrop ( gray, image, options, framed );
        if ( !result.isEmpty () )
            return result;
        result = decode ( gray, options, image.size () );
        recoverFaint ( gray, options, result );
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
