// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "dynamicpin.h"

#include <array>
#include <QBuffer>
#include <QCache>
#include <QColorSpace>
#include <QFile>
#include <QImageReader>
#include <QPainter>
#include <QtEndian>

namespace
{
constexpr qint64 maxSource   = 256LL * 1024 * 1024;
constexpr char   signature[] = "\x89PNG\r\n\x1a\n";

// A normal PNG can be very large. Look only at chunk headers before IDAT,
// then leave it for the normal loader without reading or decoding its pixels.
QByteArray animationType ( QIODevice& device )
{
    const auto magic = device.peek ( 21 );
    if ( magic.startsWith ( "GIF89a" ) || magic.startsWith ( "GIF87a" ) )
        return "gif";
    if ( magic.size () == 21 && magic.startsWith ( "RIFF" ) && magic.mid ( 8, 8 ) == "WEBPVP8X" && ( magic[ 20 ] & 2 ) )
        return "webp";
    if ( magic.startsWith ( signature ) )
    {
        const auto size = device.size ();
        for ( qint64 pos = 33; pos <= size - 12 && device.seek ( pos ); )
        {
            const auto header = device.read ( 8 );
            if ( header.size () != 8 || header.endsWith ( "IDAT" ) || header.endsWith ( "IEND" ) )
                break;
            if ( header.endsWith ( "acTL" ) )
                return "png";
            pos += 12LL + qFromBigEndian<quint32> ( header.constData () );
        }
    }
    return {};
}

bool withinBudget ( QSize size )
{
    const auto limit     = QImageReader::allocationLimit ();
    const auto maxPixels = ( limit > 0 ? qMin ( limit, 256 ) : 256 ) * 1024LL * 1024 / 4;
    return !size.isEmpty () && qint64 ( size.width () ) * size.height () <= maxPixels;
}

// Same PNG/ZIP CRC as the in-process Office exporter. No extra runtime DLL.
quint32 checksum ( QByteArrayView input )
{
    static constexpr auto table = []
    {
        std::array<quint32, 256> result{};
        for ( quint32 i = 0; i < 256; ++i )
        {
            quint32 value = i;
            for ( int j = 0; j < 8; ++j )
                value = ( value >> 1 ) ^ ( ( value & 1 ) ? 0xedb88320U : 0 );
            result[ i ] = value;
        }
        return result;
    }();
    quint32 result = ~quint32 ( 0 );
    for ( unsigned char c : input )
        result = table[ ( result ^ c ) & 255 ] ^ ( result >> 8 );
    return ~result;
}

void appendChunk ( QByteArray& out, const char* type, QByteArrayView data )
{
    char word[ 4 ];
    qToBigEndian<quint32> ( quint32 ( data.size () ), word );
    out.append ( word, 4 );
    const auto start = out.size ();
    out.append ( type, 4 );
    out.append ( data.data (), data.size () );
    qToBigEndian<quint32> ( checksum ( QByteArrayView ( out ).sliced ( start ) ), word );
    out.append ( word, 4 );
}

// APNG and animated WebP share a patch compositor. Keep slices of the
// original bytes and let the Qt plugins decompress individual frames.
struct Sequence
{
    struct Frame
    {
        QRect     area;
        double    delay;
        int       dispose, blend, restart;
        bool      usesDefault;
        qsizetype first, bytes = 0;
    };

    QByteArray            ihdr, shared;
    QSize                 size;
    QColorSpace           colorSpace;
    QList<Frame>          frames;
    QList<QByteArrayView> parts;
    QImage                canvas, previous;

    void beginFrame ( QRect area, double delay, int dispose, int blend, bool usesDefault = false )
    {
        const bool full    = !blend && area.size () == size && dispose != 2;
        const int  restart = frames.isEmpty () || full ? int ( frames.size () ) : frames.last ().restart;
        frames.append ( Frame{ area, delay, dispose, blend, restart, usesDefault, parts.size () } );
    }

    // Adapted from AstraView's PNG Third Edition reader.
    bool parsePng ( QByteArrayView bytes )
    {
        bool    idat = false, afterIdat = false;
        quint32 declared = 0, serial = 0;
        for ( qsizetype pos = 8; pos + 12 <= bytes.size (); )
        {
            const auto length = qFromBigEndian<quint32> ( bytes.data () + pos );
            if ( length > bytes.size () - pos - 12 )
                return false;
            const auto type = bytes.sliced ( pos + 4, 4 );
            const auto data = bytes.sliced ( pos + 8, length );
            if ( checksum ( bytes.sliced ( pos + 4, length + 4 ) )
                 != qFromBigEndian<quint32> ( data.data () + length ) )
                return false;
            if ( idat && type != "IDAT" )
                afterIdat = true;

            if ( pos == 8 )
            {
                if ( type != "IHDR" || length != 13 )
                    return false;
                ihdr = data.toByteArray ();
                size = QSize (
                    int ( qFromBigEndian<quint32> ( data.data () ) ),
                    int ( qFromBigEndian<quint32> ( data.data () + 4 ) )
                );
                if ( !withinBudget ( size ) )
                    return false;
            }
            else if ( type == "acTL" )
            {
                if ( idat || declared || length != 8 )
                    return false;
                declared = qFromBigEndian<quint32> ( data.data () );
                if ( declared < 2 || declared > 1000000 )
                    return false;
            }
            else if ( type == "fcTL" )
            {
                if ( frames.size () >= declared || ( !frames.empty () && !frames.last ().bytes ) || length != 26
                     || qFromBigEndian<quint32> ( data.data () ) != serial++ )
                    return false;
                const auto width  = qFromBigEndian<quint32> ( data.data () + 4 );
                const auto height = qFromBigEndian<quint32> ( data.data () + 8 );
                const auto x      = qFromBigEndian<quint32> ( data.data () + 12 );
                const auto y      = qFromBigEndian<quint32> ( data.data () + 16 );
                if ( !width || !height || width > quint32 ( size.width () ) || height > quint32 ( size.height () )
                     || x > size.width () - width || y > size.height () - height )
                    return false;
                const QRect area{ int ( x ), int ( y ), int ( width ), int ( height ) };
                if ( !idat && area.size () != size )
                    return false;
                const int numerator   = qFromBigEndian<quint16> ( data.data () + 20 );
                int       denominator = qFromBigEndian<quint16> ( data.data () + 22 );
                if ( !denominator )
                    denominator = 100;
                const double delay   = qMax ( 1., numerator * 1000. / denominator );
                const int    dispose = uchar ( data[ 24 ] ), blend = uchar ( data[ 25 ] );
                if ( dispose > 2 || blend > 1 )
                    return false;
                beginFrame ( area, delay, dispose, blend, !idat );
            }
            else if ( type == "IDAT" || type == "fdAT" )
            {
                const bool image = type == "IDAT";
                if ( image )
                {
                    if ( !declared || afterIdat )
                        return false;
                    idat = true;
                }
                else if (
                    !idat || frames.empty () || length < 4 || qFromBigEndian<quint32> ( data.data () ) != serial++
                )
                    return false;
                // IDAT preceding the first fcTL is a poster, never an animation frame.
                if ( !frames.empty () )
                {
                    if ( frames.last ().usesDefault != image || parts.size () >= 1000000 )
                        return false;
                    const auto part = data.sliced ( image ? 0 : 4 );
                    parts.append ( part );
                    frames.last ().bytes += part.size ();
                }
            }
            else if ( type == "IEND" )
                return !length && idat && !frames.empty () && frames.size () == declared && frames.last ().bytes;
            else if (
                !idat
                && ( type == "PLTE" || type == "tRNS" || type == "sRGB" || type == "iCCP" || type == "gAMA"
                     || type == "cHRM" || type == "sBIT" || type == "cICP" )
            )
            {
                if ( shared.size () + length > 16 * 1024 * 1024 )
                    return false;
                shared.append ( bytes.data () + pos, 12 + length );
            }
            else if ( !( type[ 0 ] & 0x20 ) )
                return false;
            pos += 12 + length;
        }
        return false;
    }

    // Some versions of qwebp retain previous fragments after DISPOSE_BACKGROUND.
    // Read the ANMF controls here so neither playback nor stepping leaves trails.
    bool parseWebp ( QByteArrayView bytes )
    {
        if ( qFromLittleEndian<quint32> ( bytes.data () + 4 ) != bytes.size () - 8 )
            return false;
        auto le24 = [] ( const char* p )
        {
            return uchar ( p[ 0 ] ) | ( uchar ( p[ 1 ] ) << 8 ) | ( uchar ( p[ 2 ] ) << 16 );
        };
        bool animated = false;
        for ( qsizetype pos = 12; pos < bytes.size (); )
        {
            if ( bytes.size () - pos < 8 )
                return false;
            const auto type   = bytes.sliced ( pos, 4 );
            const auto length = qFromLittleEndian<quint32> ( bytes.data () + pos + 4 );
            if ( length > bytes.size () - pos - 8 || length + ( length & 1 ) > bytes.size () - pos - 8 )
                return false;
            const auto  data = bytes.sliced ( pos + 8, length );
            const auto* p    = data.data ();
            if ( type == "VP8X" )
            {
                if ( pos != 12 || length != 10 )
                    return false;
                size = QSize ( le24 ( p + 4 ) + 1, le24 ( p + 7 ) + 1 );
                if ( !withinBudget ( size ) )
                    return false;
            }
            else if ( type == "ICCP" && length <= 16 * 1024 * 1024 )
                colorSpace = QColorSpace::fromIccProfile ( data.toByteArray () );
            else if ( type == "ANIM" )
            {
                if ( animated || length != 6 )
                    return false;
                animated = true;
            }
            else if ( type == "ANMF" )
            {
                if ( !animated || length < 24 || frames.size () >= 1000000 )
                    return false;
                const QRect area ( le24 ( p ) * 2, le24 ( p + 3 ) * 2, le24 ( p + 6 ) + 1, le24 ( p + 9 ) + 1 );
                const auto  payload = data.sliced ( 16 );
                const auto  format  = payload.first ( 4 );
                if ( !QRect ( QPoint (), size ).contains ( area )
                     || ( format != "VP8 " && format != "VP8L" && format != "ALPH" ) )
                    return false;
                beginFrame ( area, le24 ( p + 12 ), p[ 15 ] & 1, !( p[ 15 ] & 2 ) );
                parts.append ( payload );
            }
            pos += 8 + length + ( length & 1 );
        }
        return frames.size () > 1;
    }

    QImage webpPatch ( const Frame& f ) const
    {
        const auto payload = parts.at ( f.first );
        QByteArray webp ( "RIFF\0\0\0\0WEBP", 12 );
        // The Qt WebP reader probes a 40-byte feature header, even for
        // valid tiny solid-colour lossless frames shorter than that.
        const bool alpha = payload.first ( 4 ) == "ALPH";
        if ( alpha || webp.size () + payload.size () < 40 )
        {
            const bool losslessAlpha = payload.first ( 4 ) == "VP8L" && payload.size () > 12 && ( payload[ 12 ] & 16 );
            webp.append ( "VP8X\x0a\0\0\0", 8 );
            webp.append ( alpha || losslessAlpha ? '\x10' : '\0' );
            webp.append ( 3, '\0' );
            for ( int side : { f.area.width (), f.area.height () } )
            {
                char word[ 4 ];
                qToLittleEndian<quint32> ( side - 1, word );
                webp.append ( word, 3 );
            }
        }
        webp.append ( payload.data (), payload.size () );
        qToLittleEndian<quint32> ( quint32 ( webp.size () - 8 ), webp.data () + 4 );
        auto patch = QImage::fromData ( webp, "webp" );
        if ( colorSpace.isValid () )
            patch.setColorSpace ( colorSpace );
        return patch;
    }

    QImage pngPatch ( int index ) const
    {
        const auto& f   = frames.at ( index );
        const auto  end = index + 1 < frames.size () ? frames.at ( index + 1 ).first : parts.size ();
        QByteArray  png ( signature );
        png.reserve ( 45 + f.bytes + shared.size () + ( end - f.first ) * 12 );
        auto header = ihdr;
        qToBigEndian<quint32> ( f.area.width (), header.data () );
        qToBigEndian<quint32> ( f.area.height (), header.data () + 4 );
        appendChunk ( png, "IHDR", header );
        png.append ( shared );
        for ( auto i = f.first; i < end; ++i )
            appendChunk ( png, "IDAT", parts.at ( i ) );
        appendChunk ( png, "IEND", {} );
        return QImage::fromData ( png, "png" );
    }

    QImage read ( int index )
    {
        const auto& f     = frames.at ( index );
        auto        patch = ihdr.isEmpty () ? webpPatch ( f ) : pngPatch ( index );
        if ( patch.size () != f.area.size () )
            return {};
        if ( !f.blend && f.area.size () == size && f.dispose != 2 )
        {
            canvas   = std::move ( patch ).convertToFormat ( QImage::Format_ARGB32_Premultiplied );
            previous = {};
            return canvas;
        }
        if ( !index )
        {
            canvas = QImage ( size, QImage::Format_ARGB32_Premultiplied );
            if ( canvas.isNull () )
                return {};
            canvas.setColorSpace ( patch.colorSpace () );
            canvas.fill ( Qt::transparent );
            previous = {};
        }
        else
        {
            const auto& last = frames.at ( index - 1 );
            if ( last.dispose )
            {
                QPainter painter ( &canvas );
                painter.setCompositionMode ( QPainter::CompositionMode_Source );
                if ( last.dispose == 1 || previous.isNull () )
                    painter.fillRect ( last.area, Qt::transparent );
                else
                    painter.drawImage ( last.area.topLeft (), previous );
                previous = {};
            }
        }
        if ( f.dispose == 2 )
        {
            previous = canvas.copy ( f.area );
            if ( previous.isNull () )
                return {};
        }
        QPainter painter ( &canvas );
        if ( !f.blend )
            painter.setCompositionMode ( QPainter::CompositionMode_Source );
        painter.drawImage ( f.area.topLeft (), patch );
        painter.end ();
        return canvas;
    }
};

struct Decoded
{
    QImage image;
    double delay;
};
} // namespace

struct DynamicPin::Source
{
    QBuffer                       buffer;
    QByteArray                    type;
    std::unique_ptr<QImageReader> reader;
    Sequence                      sequence;
    int                           total = 0, next = 0;
    QCache<int, Decoded>          cache{ 32 * 1024 * 1024 };

    bool open ( const QByteArray& data )
    {
        buffer.setData ( data.isDetached () ? data : QByteArray ( data.constData (), data.size () ) );
        if ( !buffer.open ( QIODevice::ReadOnly ) )
            return false;
        type = animationType ( buffer );
        if ( type == "png" || type == "webp" )
        {
            if ( !( type == "png" ? sequence.parsePng ( buffer.data () ) : sequence.parseWebp ( buffer.data () ) ) )
                return false;
            total = int ( sequence.frames.size () );
        }
        else
        {
            if ( type.isEmpty () || !restart () || !withinBudget ( reader->size () ) )
                return false;
            total = reader->imageCount ();
        }
        return total > 1;
    }

    bool restart ()
    {
        next = 0;
        reader.reset ();
        if ( !buffer.seek ( 0 ) )
            return false;
        reader = std::make_unique<QImageReader> ( &buffer, type );
        reader->setAutoDetectImageFormat ( false );
        return reader->canRead ();
    }

    Decoded decode ( int index )
    {
        if ( auto hit = cache.object ( index ) )
            return *hit;
        if ( !sequence.frames.empty () )
        {
            const int restart = sequence.frames.at ( index ).restart;
            if ( index < next || next < restart )
                next = restart;
        }
        else if ( index < next && !restart () )
            return {};
        Decoded decoded;
        while ( next <= index )
        {
            if ( !sequence.frames.empty () )
            {
                decoded.image = sequence.read ( next );
                decoded.delay = sequence.frames.at ( next ).delay;
            }
            else
            {
                decoded.image = reader->read ();
                decoded.delay = reader->nextImageDelay ();
            }
            if ( decoded.image.isNull () )
                return {};
            decoded.image.setDevicePixelRatio ( 1 );
            if ( decoded.delay <= 0 )
                decoded.delay = 100;
            // Bound both pixel data and bookkeeping for very small frames.
            const auto cost = qMax<qsizetype> ( decoded.image.sizeInBytes (), 256 * 1024 );
            if ( cost <= cache.maxCost () )
                cache.insert ( next, new Decoded ( decoded ), cost );
            ++next;
        }
        return decoded;
    }
};

DynamicPin* DynamicPin::fromFile ( const QString& path, QObject* parent )
{
    QFile file ( path );
    if ( !file.open ( QIODevice::ReadOnly ) || file.size () > maxSource || animationType ( file ).isEmpty ()
         || !file.seek ( 0 ) )
        return nullptr;
    const auto data = file.readAll ();
    return data.size () == file.size () ? fromData ( data, parent ) : nullptr;
}

DynamicPin* DynamicPin::fromData ( const QByteArray& data, QObject* parent )
{
    if ( data.isEmpty () || data.size () > maxSource )
        return nullptr;
    auto source = std::make_unique<Source> ();
    if ( !source->open ( data ) )
        return nullptr;
    auto pin = new DynamicPin ( std::move ( source ), parent );
    if ( !pin->seek ( 0 ) )
    {
        delete pin;
        return nullptr;
    }
    pin->schedule ();
    return pin;
}

DynamicPin::DynamicPin ( std::unique_ptr<Source> data, QObject* parent )
    : QObject ( parent )
    , source ( std::move ( data ) )
{
    timer.setSingleShot ( true );
    timer.setTimerType ( Qt::PreciseTimer );
    connect (
        &timer,
        &QTimer::timeout,
        this,
        [ this ]
        {
            const auto scheduled = remaining;
            if ( !seek ( ( current + 1 ) % count () ) )
            {
                active = false;
                emit playbackChanged ();
                return;
            }
            // Carry timer rounding and decode time into the next frame without
            // skipping it or racing through a backlog after a long UI stall.
            const auto drift = scheduled - clock.nsecsElapsed () * rate / 1.e6;
            remaining += qBound ( -remaining * .5, drift, remaining * .5 );
            schedule ();
            emit frameChanged ();
        }
    );
}

DynamicPin::~DynamicPin () = default;

int DynamicPin::count () const
{
    return source->total;
}

const QByteArray& DynamicPin::bytes () const
{
    return source->buffer.data ();
}

QString DynamicPin::suffix () const
{
    return QString::fromLatin1 ( source->type );
}

bool DynamicPin::seek ( int index )
{
    const auto next = source->decode ( index );
    if ( next.image.isNull () )
        return false;
    current   = index;
    image     = next.image;
    remaining = next.delay;
    return true;
}

void DynamicPin::schedule ()
{
    if ( !active || suspended )
        return;
    clock.start ();
    timer.start ( qMax ( 1, qRound ( remaining / rate ) ) );
}

void DynamicPin::interrupt ()
{
    if ( timer.isActive () )
    {
        remaining = qMax ( 0., remaining - clock.nsecsElapsed () * rate / 1.e6 );
        timer.stop ();
    }
}

void DynamicPin::toggle ()
{
    interrupt ();
    active = !active;
    schedule ();
    emit playbackChanged ();
}

void DynamicPin::step ( int direction )
{
    interrupt ();
    active = false;
    if ( seek ( ( current + ( direction < 0 ? count () - 1 : 1 ) ) % count () ) )
        emit frameChanged ();
    emit playbackChanged ();
}

void DynamicPin::changeSpeed ( int direction )
{
    interrupt ();
    rate = direction ? qBound ( .1, rate * ( direction > 0 ? 1.5 : 2. / 3. ), 8. ) : 1.;
    schedule ();
    emit playbackChanged ();
}

void DynamicPin::suspend ( bool hidden )
{
    if ( suspended == hidden )
        return;
    interrupt ();
    suspended = hidden;
    schedule ();
}

void DynamicPin::restore ( int index, double speed, bool playing )
{
    interrupt ();
    rate   = qIsFinite ( speed ) ? qBound ( .1, speed, 8. ) : 1.;
    active = playing;
    if ( !seek ( qBound ( 0, index, count () - 1 ) ) )
        active = false;
    schedule ();
    emit frameChanged ();
    emit playbackChanged ();
}
