#include "imaging.h"

#include "avifsave.h"
#include "profile.h"
#include "video.h"

#include <algorithm>
#include <cmath>
#include <QApplication>
#include <QColorSpace>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QImageWriter>
#include <QMutex>
#include <QPainterPath>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QUuid>

namespace
{
QPolygonF arrowShape ( const Mark& m )
{
    QLineF axis ( m.start, m.end );
    if ( axis.length () < 1 )
        return {};
    QPointF n    = ( m.end - m.start ) / axis.length (), normal ( -n.y (), n.x () );
    qreal   h    = qMin ( axis.length () * 0.65, m.weight * 4 + 7 );
    QPointF neck = m.end - n * h;
    return {
        m.start - normal * 0.6,
        neck - normal * m.weight,
        neck - normal * h * 0.48,
        m.end,
        neck + normal * h * 0.48,
        neck + normal * m.weight,
        m.start + normal * 0.6
    };
}

// Sliding sums give a separable soft blur independent of the radius. The
// transposed result lets the same row pass process the other axis.
QImage blurPass ( const QImage& src, int radius )
{
    QImage out ( src.height (), src.width (), QImage::Format_ARGB32_Premultiplied );
    if ( out.isNull () )
        return {};
    const int  w = src.width (), n = radius * 2 + 1;
    auto       pixels = reinterpret_cast<QRgb*> ( out.bits () );
    const auto stride = out.bytesPerLine () / sizeof ( QRgb );
    for ( int y = 0; y < src.height (); ++y )
    {
        auto line = reinterpret_cast<const QRgb*> ( src.constScanLine ( y ) );
        int  r = 0, g = 0, b = 0, a = 0;
        auto add = [ & ] ( QRgb v, int sign )
        {
            r += sign * qRed ( v );
            g += sign * qGreen ( v );
            b += sign * qBlue ( v );
            a += sign * qAlpha ( v );
        };
        for ( int x = -radius; x <= radius; ++x )
            add ( line[ qBound ( 0, x, w - 1 ) ], 1 );
        for ( int x = 0; x < w; ++x )
        {
            pixels[ x * stride + y ] =
                qRgba ( ( r + radius ) / n, ( g + radius ) / n, ( b + radius ) / n, ( a + radius ) / n );
            add ( line[ qMax ( 0, x - radius ) ], -1 );
            add ( line[ qMin ( w - 1, x + radius + 1 ) ], 1 );
        }
    }
    return out;
}
QImage softened ( QImage pixels, int radius )
{
    int factor = qMax ( 1, radius / 6 );
    if ( factor > 1 )
        pixels = pixels.scaled (
            qMax ( 1, pixels.width () / factor ),
            qMax ( 1, pixels.height () / factor ),
            Qt::IgnoreAspectRatio,
            Qt::SmoothTransformation
        );
    pixels = pixels.convertToFormat ( QImage::Format_ARGB32_Premultiplied );
    for ( int pass = 0; pass < 4 && !pixels.isNull (); ++pass )
        pixels = blurPass ( pixels, qMax ( 1, radius / ( 2 * factor ) ) );
    return pixels;
}
} // namespace

QFont Mark::font () const
{
    QFont f = qApp->font ();
    if ( !family.isEmpty () )
        f.setFamily ( family );
    // Use the same pixel metrics for the widget, text frame and exported PNG.
    f.setPixelSize ( qRound ( textSize > 0 ? textSize * 96. / 72. : 10 + weight * 4 ) );
    f.setWeight ( bold ? QFont::DemiBold : QFont::Normal );
    f.setItalic ( italic );
    f.setUnderline ( underline );
    return f;
}
QTransform Mark::rotation () const
{
    QTransform turn;
    if ( !qFuzzyIsNull ( angle ) )
    {
        const auto c = bounds ().center ();
        turn.translate ( c.x (), c.y () ).rotate ( angle ).translate ( -c.x (), -c.y () );
    }
    return turn;
}
bool Mark::hit ( QPointF point, qreal tolerance ) const
{
    if ( tool == Tool::Cutout || tool == Tool::Watermark )
        return false;
    if ( tool == Tool::Loupe && magnified ().contains ( point ) )
        return true;
    point             = rotation ().inverted ().map ( point );
    const auto box    = bounds ();
    qreal      stroke = tool == Tool::Highlight ? weight * 5 + 5 : weight;
    qreal      margin = tolerance + stroke / 2;
    if ( tool == Tool::Arrow )
        margin += weight * 2 + 4;
    if ( !box.adjusted ( -margin, -margin, margin, margin ).contains ( point ) )
        return false;
    QPainterPath shape;
    switch ( tool )
    {
    case Tool::Spotlight:
    case Tool::Box:
    {
        const qreal r = tool == Tool::Spotlight ? 6 : radius < 0 ? weight : radius;
        shape.addRoundedRect ( box, r, r );
        break;
    }
    case Tool::Oval:
    case Tool::Index:
        shape.addEllipse ( box );
        break;
    case Tool::Line:
        shape = linePath ();
        if ( lineStyle == 3 && shape.contains ( point ) )
            return true;
        break;
    case Tool::Arrow:
        if ( tool == Tool::Arrow && arrowShape ( *this ).containsPoint ( point, Qt::OddEvenFill ) )
            return true;
        shape.moveTo ( start );
        shape.lineTo ( end );
        break;
    case Tool::Pen:
    case Tool::Highlight:
        if ( path.size () < 2 )
            return QLineF ( start, point ).length () <= margin;
        shape.addPolygon ( path );
        break;
    default:
        return box.adjusted ( -tolerance, -tolerance, tolerance, tolerance ).contains ( point );
    }
    if ( ( tool == Tool::Index || ( ( tool == Tool::Oval || tool == Tool::Box ) && filled ) )
         && shape.contains ( point ) )
        return true;
    QPainterPathStroker outline;
    outline.setWidth ( stroke + 2 * tolerance );
    outline.setCapStyle ( Qt::RoundCap );
    outline.setJoinStyle ( Qt::RoundJoin );
    return outline.createStroke ( shape ).contains ( point );
}
void Mark::translate ( QPointF delta )
{
    start += delta;
    end += delta;
    path.translate ( delta );
}

QRectF Mark::bounds () const
{
    if ( tool == Tool::Index )
    {
        qreal radius = 11 + weight * 2;
        return QRectF ( start - QPointF ( radius, radius ), QSizeF ( radius * 2, radius * 2 ) );
    }
    if ( tool == Tool::Text )
        return QFontMetricsF ( font () )
            .boundingRect ( QRectF ( 0, 0, 65536, 65536 ), Qt::AlignLeft | Qt::AlignTop, text )
            .translated ( start );
    if ( !path.empty () )
    {
        auto box = path.boundingRect ();
        if ( box.width () == 0 )
            box.adjust ( -1, 0, 1, 0 );
        if ( box.height () == 0 )
            box.adjust ( 0, -1, 0, 1 );
        return box;
    }
    return QRectF ( start, end ).normalized ();
}

// Erase, rather than merely hiding, excluded pixels in the exported bitmap.
// Draw outside the entire path so internal holes are transparent as well.
static void eraseOutside ( QImage& pixels, const QRect& area, const QPainterPath& crop )
{
    if ( crop.isEmpty () || pixels.isNull () )
        return;
    QPainterPath outside;
    outside.addRect ( QRectF ( area ).adjusted ( -1, -1, 1, 1 ) );
    outside.addPath ( crop );
    QPainter p ( &pixels );
    p.setRenderHint ( QPainter::Antialiasing );
    p.translate ( -area.topLeft () );
    p.setCompositionMode ( QPainter::CompositionMode_DestinationOut );
    p.fillPath ( outside, Qt::white );
}

void Mark::draw ( QPainter& p, const QImage& source, const QPainterPath& crop ) const
{
    p.save ();
    p.setRenderHint ( QPainter::Antialiasing );
    p.setBrush ( Qt::NoBrush );
    p.setPen ( QPen ( ink, weight, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
    auto       box  = bounds ();
    const auto turn = rotation ();
    if ( tool != Tool::Spotlight && tool != Tool::Mosaic && tool != Tool::Blur )
        p.setTransform ( turn, true );
    switch ( tool )
    {
    case Tool::Box:
    case Tool::Oval:
    {
        if ( filled )
            p.setBrush ( ink );
        qreal rounding = radius < 0 ? weight : radius;
        if ( tool == Tool::Box )
            p.drawRoundedRect ( box, rounding, rounding );
        else
            p.drawEllipse ( box );
        break;
    }
    case Tool::Line:
        if ( lineStyle == 3 && path.size () >= 3 )
            p.setBrush ( ink );
        p.drawPath ( linePath () );
        break;
    case Tool::Watermark:
        drawStamp ( p );
        break;
    case Tool::Cutout:
        p.setCompositionMode ( QPainter::CompositionMode_Source );
        p.drawImage ( bounds (), replacement );
        break;
    case Tool::Arrow:
    {
        p.setPen ( Qt::NoPen );
        p.setBrush ( ink );
        p.drawPolygon ( arrowShape ( *this ) );
        break;
    }
    case Tool::Pen:
    case Tool::Highlight:
    {
        if ( tool == Tool::Highlight )
        {
            auto marker = ink;
            marker.setAlpha ( 94 );
            p.setPen ( QPen ( marker, weight * 5 + 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        }
        if ( path.size () <= 1 )
            p.drawPoint ( start );
        else
            p.drawPolyline ( path );
        break;
    }
    case Tool::Text:
        p.setFont ( font () );
        if ( textBackground )
        {
            auto bg = ink.lightness () > 165 ? QColor ( 16, 35, 44, 240 ) : QColor ( 255, 255, 255, 241 );
            p.setPen ( Qt::NoPen );
            p.setBrush ( bg );
            p.drawRoundedRect ( box.adjusted ( -5, -3, 5, 3 ), 4, 4 );
        }
        if ( textOutline )
        {
            p.setPen ( ink.lightness () > 165 ? Qt::black : Qt::white );
            for ( int dx = -1; dx <= 1; ++dx )
                for ( int dy = -1; dy <= 1; ++dy )
                    if ( dx || dy )
                        p.drawText ( box.translated ( dx, dy ), Qt::AlignLeft | Qt::AlignTop | Qt::TextDontClip, text );
        }
        p.setPen ( ink );
        p.drawText ( box.adjusted ( 0, 0, 2, 2 ), Qt::AlignLeft | Qt::AlignTop | Qt::TextDontClip, text );
        break;
    case Tool::Index:
    {
        p.setBrush ( ink );
        p.setPen ( QPen ( Qt::white, qMax ( 1., weight / 2 ) ) );
        p.drawEllipse ( box );
        QFont number = font ();
        number.setPixelSize ( qRound ( 10 + weight * 2.6 ) );
        p.setFont ( number );
        p.setPen ( ink.lightness () > 165 ? QColor ( "#1b3741" ) : QColor ( Qt::white ) );
        p.drawText ( box, Qt::AlignCenter, text );
        break;
    }
    case Tool::Mosaic:
    case Tool::Blur:
    {
        // Only rotate the coverage mask. The pixels beneath it stay registered
        // to the original image, including when exporting a cropped selection.
        QPainterPath mask;
        mask.addRect ( box );
        mask            = turn.map ( mask );
        const auto area = mask.boundingRect ().toAlignedRect ().intersected ( source.rect () );
        if ( area.isEmpty () )
            break;
        const int strength = qBound ( 1, qRound ( mosaicSize > 0 ? mosaicSize : 6 + weight * 3 ), 160 );
        p.setClipPath ( mask, Qt::IntersectClip );
        auto pixels = source.copy ( area );
        if ( !crop.isEmpty () )
        {
            // Excluded colours must not bleed back in through an averaging filter.
            pixels = pixels.convertToFormat ( QImage::Format_ARGB32_Premultiplied );
            eraseOutside ( pixels, area, crop );
        }
        if ( tool == Tool::Blur )
            pixels = softened ( pixels, strength );
        else
            pixels = pixels.scaled (
                qMax ( 1, area.width () / strength ),
                qMax ( 1, area.height () / strength ),
                Qt::IgnoreAspectRatio,
                Qt::SmoothTransformation
            );
        p.setRenderHint ( QPainter::SmoothPixmapTransform, tool == Tool::Blur );
        // Replace alpha as well as colour. Blending a translucent mask over
        // the original leaves the sharp outlines of its opaque text intact.
        if ( pixels.hasAlphaChannel () )
            p.setCompositionMode ( QPainter::CompositionMode_Source );
        p.drawImage ( area, pixels );
        break;
    }
    case Tool::Spotlight:
    {
        QPainterPath dim;
        dim.addRect ( QRectF ( source.rect () ) );
        QPainterPath opening;
        opening.addRoundedRect ( box, 6, 6 );
        dim.addPath ( turn.map ( opening ) );
        p.fillPath ( dim, QColor ( 0, 0, 0, 179 ) );
        break;
    }
    default:
        break;
    }
    p.restore ();
}

QImage renderArea ( const QImage& image, QRect rect, const QList<Mark>& marks, const QPainterPath& crop )
{
    rect = rect.intersected ( image.rect () );
    if ( rect.isEmpty () )
        return {};
    // Copy only the visible pixels and colour information. QImage::copy also
    // carries the source file's text tags, which describe the uncropped file.
    QImage out ( rect.size (), QImage::Format_ARGB32_Premultiplied );
    if ( out.isNull () )
        return {};
    out.setColorSpace ( image.colorSpace () );
    out.setDotsPerMeterX ( image.dotsPerMeterX () );
    out.setDotsPerMeterY ( image.dotsPerMeterY () );
    QPainter painter ( &out );
    painter.setCompositionMode ( QPainter::CompositionMode_Source );
    painter.drawImage ( out.rect (), image, rect );
    painter.setCompositionMode ( QPainter::CompositionMode_SourceOver );
    painter.translate ( -rect.topLeft () );
    for ( const auto& m : marks )
        if ( m.tool == Tool::Loupe )
            m.drawLoupe ( painter, image, marks, rect, crop );
        else
            m.draw ( painter, image, crop );
    painter.end ();
    eraseOutside ( out, rect, crop );
    return out;
}

// Compare compact line signatures first, then verify the winning seam
// against a denser sample. Prefer a larger overlap for an equally good match.
int overlapRows ( const QImage& upper, const QImage& lower, StitchAxis axis )
{
    int n     = std::min ( { axis.length ( upper.size () ), axis.length ( lower.size () ), 8192 } );
    int width = axis.span ( lower.size () );
    if ( width != axis.span ( upper.size () ) || n < 12 || !width )
        return 0;
    auto extract = [ & ] ( const QImage& img, int top )
    {
        QImage bands ( 40, n, QImage::Format_RGB32 );
        if ( bands.isNull () )
            return bands;
        for ( int y = 0; y < n; ++y )
        {
            auto row = reinterpret_cast<QRgb*> ( bands.scanLine ( y ) );
            for ( int x = 0; x < 40; ++x )
            {
                const int pos = int ( ( 2 * x + 1 ) * qint64 ( width ) / 80 );
                row[ x ]      = axis.horizontal () ? img.pixel ( y + top, pos ) : img.pixel ( pos, y + top );
            }
        }
        return bands;
    };
    auto a = extract ( upper, axis.length ( upper.size () ) - n ), b = extract ( lower, 0 );
    if ( a.isNull () || b.isNull () )
        return 0;
    auto score = [ & ] ( int k, int rows )
    {
        qint64 err = 0;
        for ( int i = 0; i < rows; ++i )
        {
            int  y  = i * k / rows;
            auto ra = reinterpret_cast<const QRgb*> ( a.constScanLine ( n - k + y ) );
            auto rb = reinterpret_cast<const QRgb*> ( b.constScanLine ( y ) );
            for ( int x = 0; x < 40; ++x )
            {
                err += qAbs ( qRed ( ra[ x ] ) - qRed ( rb[ x ] ) ) + qAbs ( qGreen ( ra[ x ] ) - qGreen ( rb[ x ] ) )
                     + qAbs ( qBlue ( ra[ x ] ) - qBlue ( rb[ x ] ) );
            }
        }
        return double ( err ) / ( 120 * rows );
    };
    int    best = 0;
    double low  = 6;
    for ( int k = n; k >= qMax ( 12, n / 40 ); --k )
    {
        if ( score ( k, 12 ) > low + 2 )
            continue;
        double d = score ( k, qMin ( k, 128 ) );
        if ( d < low )
        {
            low  = d;
            best = k;
        }
        if ( d == 0 )
            break;
    }
    return best;
}

QImage stitch ( const QImage& upper, const QImage& lower, int overlap )
{
    if ( upper.width () != lower.width () || overlap < 0 || overlap > qMin ( upper.height (), lower.height () ) )
        return {};
    qint64 h = qint64 ( upper.height () ) + lower.height () - overlap;
    if ( h > 32000 || h * upper.width () > 90000000 )
        return {};
    return stitch ( { { upper }, { lower, overlap } }, {}, { upper.width (), int ( h ) } );
}

void paintStitch ( QPainter& p, const QList<StitchBand>& bands, StitchAxis axis, QSize canvas, int begin, int end )
{
    int       at   = axis.length ( canvas );
    const int span = axis.span ( canvas );
    for ( auto it = bands.crbegin (); it != bands.crend () && at > begin; ++it )
    {
        const int start = at - it->length ( axis );
        if ( start < end && at > start )
        {
            const int first = qMax ( begin, start ), count = qMin ( end, at ) - first;
            p.drawImage (
                axis.band ( first, count, span ),
                it->source,
                axis.band ( it->skip + first - start, count, span )
            );
        }
        at = start;
    }
}

QImage stitch ( const QList<StitchBand>& bands, StitchAxis axis, QSize canvas, int tail )
{
    if ( bands.isEmpty () || !axis.fits ( canvas ) )
        return {};
    int       remaining = axis.length ( canvas );
    const int span      = axis.span ( canvas );
    for ( const auto& band : bands )
    {
        if ( band.skip < 0 || band.length ( axis ) < 0 || band.length ( axis ) > remaining
             || ( !band.source.isNull () && axis.span ( band.source.size () ) != span ) )
            return {};
        remaining -= band.length ( axis );
    }
    if ( remaining )
        return {};
    const int end   = axis.length ( canvas );
    const int begin = tail > 0 ? qMax ( 0, end - tail ) : 0;
    if ( !begin && bands.size () == 1 && !bands.first ().skip && bands.first ().source.devicePixelRatio () == 1 )
        return bands.first ().source;
    QImage result ( axis.size ( end - begin, span ), QImage::Format_ARGB32_Premultiplied );
    if ( result.isNull () )
        return {};
    QPainter p ( &result );
    p.setCompositionMode ( QPainter::CompositionMode_Source );
    p.translate ( -axis.offset ( begin ) );
    paintStitch ( p, bands, axis, canvas, begin, end );
    p.end ();
    return result;
}

QImage loadPicture ( const QString& file )
{
    QImageReader reader ( file );
    reader.setAutoTransform ( true );
    auto image = reader.read ();
    if ( !image.isNull () )
        image.setDevicePixelRatio ( 1 );
    return image;
}

namespace
{
bool nativeAvifWriter ()
{
    static const bool available = QImageWriter::supportedImageFormats ().contains ( "avif" );
    return available;
}

QByteArray encodeAvif ( QImage image, const QString& program, int quality, QString& error, int timeout )
{
    // The AVIF muxer needs a seekable output. Only the final commit uses the user's destination path.
    QTemporaryDir temp;
    if ( !temp.isValid () )
    {
        error = temp.errorString ();
        return {};
    }
    const bool alpha = image.hasAlphaChannel ();
    if ( image.colorSpace ().isValid () && image.colorSpace () != QColorSpace ( QColorSpace::SRgb ) )
        image.convertToColorSpace ( QColorSpace ( QColorSpace::SRgb ) );
    image.convertTo ( QImage::Format_RGBA8888 );
    if ( image.isNull () )
    {
        error = "无法准备 AVIF 像素数据。";
        return {};
    }
    const auto  crf   = qRound ( ( 100 - qBound ( 1, quality, 100 ) ) * 63. / 99. );
    const bool  tiled = QThread::idealThreadCount () >= 8 && qMin ( image.width (), image.height () ) >= 512
                     && qint64 ( image.width () ) * image.height () >= 1000000;
    QStringList args  = {
        "-hide_banner",
        "-nostdin",
        "-loglevel",
        "error",
        "-f",
        "rawvideo",
        "-pixel_format",
        "rgba",
        "-video_size",
        QString ( "%1x%2" ).arg ( image.width () ).arg ( image.height () ),
        "-i",
        "pipe:0"
    };
    if ( alpha )
    {
        // Give the monochrome stream its own matrix. Inheriting RGB identity makes libaom reject the alpha plane.
        args << "-filter_complex"
             << "[0:v]split=2[img][mask];[img]format=gbrp[rgb];"
                "[mask]alphaextract,format=gray,setparams=colorspace=bt709:range=full[alpha]"
             << "-map" << "[rgb]" << "-map" << "[alpha]"
             << "-frames:v:1" << "1" << "-crf:v:1" << "0" << "-threads:v:1" << ( tiled ? "4" : "2" )
             << "-colorspace:v:1" << "bt709" << "-color_range:v:1" << "pc";
    }
    else
        args << "-vf" << "format=gbrp";
    args << "-c:v" << "libaom-av1" << "-still-picture" << "1" << "-cpu-used" << "8" << "-row-mt" << "1"
         << "-b:v" << "0" << "-frames:v:0" << "1" << "-threads:v:0" << ( tiled ? "8" : "4" ) << "-crf:v:0"
         << QString::number ( crf ) << "-colorspace:v:0" << "rgb" << "-color_primaries:v:0" << "bt709"
         << "-color_trc:v:0" << "iec61966-2-1"
         << "-color_range:v:0" << "pc";
    if ( tiled )
        args << "-tiles" << ( image.width () >= image.height () ? "4x2" : "2x4" );
    args << "-f" << "avif" << "image.avif";
    QProcess encoder;
    encoder.setWorkingDirectory ( temp.path () );
    encoder.start ( program, args );
    if ( !encoder.waitForStarted ( 3000 ) )
    {
        error = "无法启动 AVIF 编码器。";
        return {};
    }
    const int stride = image.width () * 4;
    const int batch  = image.bytesPerLine () == stride ? qMax ( 1, 1024 * 1024 / stride ) : 1;
    for ( int y = 0; y < image.height (); y += batch )
    {
        const auto bytes = qint64 ( qMin ( batch, image.height () - y ) ) * stride;
        if ( encoder.write ( reinterpret_cast<const char*> ( image.constScanLine ( y ) ), bytes ) != bytes
             || ( encoder.bytesToWrite () > 2 * 1024 * 1024 && !encoder.waitForBytesWritten ( timeout ) ) )
        {
            encoder.kill ();
            encoder.waitForFinished ();
            error = "无法传送 AVIF 像素数据。";
            return {};
        }
    }
    encoder.closeWriteChannel ();
    if ( !encoder.waitForFinished ( timeout ) )
    {
        encoder.kill ();
        encoder.waitForFinished ();
        error = "AVIF 编码超时。";
        return {};
    }
    QFile file ( temp.filePath ( "image.avif" ) );
    if ( encoder.exitStatus () != QProcess::NormalExit || encoder.exitCode () != 0
         || !file.open ( QIODevice::ReadOnly ) )
    {
        error = "无法编码 AVIF，请检查 FFmpeg 的 libaom-av1 和 AVIF 支持。";
        return {};
    }
    const auto data = file.readAll ();
    if ( file.error () != QFile::NoError || data.mid ( 4, 8 ) != "ftypavif" || ( alpha && !data.contains ( "auxC" ) ) )
    {
        error = "AVIF 编码结果不完整。";
        return {};
    }
    return data;
}
} // namespace

bool canSaveAvif ()
{
    if ( nativeAvifWriter () )
        return true;
    const auto      path = VideoEncoder::executable ();
    const QFileInfo program ( path );
    if ( path.isEmpty () || !program.isFile () || !program.isExecutable () )
        return false;
    static QMutex    mutex;
    QMutexLocker     guard ( &mutex );
    static QString   lastPath;
    static QDateTime lastModified;
    static qint64    lastSize = 0;
    static bool      ready    = false;
    if ( lastPath != path || lastModified != program.lastModified () || lastSize != program.size () )
    {
        // A listed AV1 encoder alone says nothing about AVIF muxing or alpha support.
        QImage probe ( 4, 4, QImage::Format_RGBA8888 );
        probe.fill ( QColor ( 96, 64, 192, 127 ) );
        probe.setPixelColor ( 0, 0, Qt::transparent );
        QString error;
        ready        = !encodeAvif ( probe, path, 100, error, 4000 ).isEmpty ();
        lastPath     = path;
        lastModified = program.lastModified ();
        lastSize     = program.size ();
    }
    return ready;
}

bool writePicture ( const QImage& image, const QString& file, QString& error )
{
    QSaveFile out ( file );
    if ( !out.open ( QIODevice::WriteOnly ) )
    {
        error = out.errorString ();
        return false;
    }
    auto      suffix  = QFileInfo ( file ).suffix ().toLower ().toLatin1 ();
    const int quality = PixProfile::values ().value ( "Save.SaveQuality" ).toInt ( 95 );
    if ( suffix == "avif" && !nativeAvifWriter () )
    {
        if ( !canSaveAvif () )
        {
            error = "未找到支持透明通道的 AVIF 编码器。";
            return false;
        }
        const auto encoded = encodeAvif ( image, VideoEncoder::executable (), quality, error, 90000 );
        if ( encoded.isEmpty () )
            return false;
        if ( out.write ( encoded ) != encoded.size () || !out.commit () )
        {
            error = out.errorString ();
            return false;
        }
        return true;
    }
    QImageWriter writer ( &out, suffix );
    QImage       encoded = image;
    const bool   jpeg    = suffix == "jpg" || suffix == "jpeg";
    if ( jpeg || suffix == "webp" || suffix == "avif" )
        writer.setQuality ( quality );
    if ( suffix == "tif" || suffix == "tiff" )
    {
        // The TIFF preset exports at 300 dpi without resampling the source pixels.
        encoded.setDotsPerMeterX ( 11811 );
        encoded.setDotsPerMeterY ( 11811 );
        writer.setCompression ( 1 );
    }
    if ( ( jpeg || suffix == "bmp" ) && image.hasAlphaChannel () )
    {
        encoded = QImage ( image.size (), QImage::Format_RGB32 );
        if ( encoded.isNull () )
        {
            error = "没有足够的内存生成图片。";
            return false;
        }
        encoded.setColorSpace ( image.colorSpace () );
        encoded.fill ( Qt::white );
        QPainter matte ( &encoded );
        matte.drawImage ( encoded.rect (), image );
    }
    if ( !writer.write ( encoded ) )
    {
        error = writer.errorString ();
        return false;
    }
    if ( !out.commit () )
    {
        error = out.errorString ();
        return false;
    }
    return true;
}

QString historyDir ()
{
    const auto root = qApp->property ( "storageRoot" ).toString ();
    return ( root.isEmpty () ? QStandardPaths::writableLocation ( QStandardPaths::AppLocalDataLocation ) : root )
         + "/history";
}

QStringList historyFiles ()
{
    QDir        dir ( historyDir () );
    QStringList paths;
    for ( const auto& name : dir.entryList ( { "shot-*.png" }, QDir::Files | QDir::NoSymLinks, QDir::Time ) )
        paths << dir.absoluteFilePath ( name );
    return paths;
}

void trimHistory ( int limit )
{
    const auto paths = historyFiles ();
    for ( int i = qMax ( 0, limit ); i < paths.size (); ++i )
        QFile::remove ( paths[ i ] );
}

bool remember ( const QImage& image )
{
    int limit = QSettings ().value ( "history", 20 ).toInt ();
    if ( limit <= 0 )
        return true;
    if ( !QDir ().mkpath ( historyDir () ) )
        return false;
    const auto id = QUuid::createUuid ().toString ( QUuid::Id128 );
    QString    error;
    if ( !writePicture ( image, historyDir () + "/shot-" + id + ".png", error ) )
        return false;
    trimHistory ( limit );
    return true;
}
