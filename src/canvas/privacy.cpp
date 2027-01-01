// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "privacy.h"

#include "qrcode.h"
#include "toolprocess.h"

#include <algorithm>
#include <QBuffer>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QPainter>
#include <QRegularExpression>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>
#include <QXmlStreamReader>

namespace
{
using Stop = std::shared_ptr<std::atomic_bool>;

struct Result
{
    QList<PrivacyTarget> targets;
    QString              warning;
};

struct Line
{
    QString      text;
    QList<QRect> cells;
    QRect        bounds;
};

// Keep the OCR content and QR payloads private to the worker. Only anonymous
// groups and clipped image coordinates cross the boundary to the editor.
struct Targets
{
    QRect               page;
    QHash<QString, int> ids;
    Result              result;

    void add ( QRect r, PrivacyKind kind, const QString& key, int padding = 0 )
    {
        r = r.adjusted ( -padding, -padding, padding, padding ).intersected ( page );
        if ( r.isEmpty () )
            return;
        // An alias spotted next to an avatar and the same word in another
        // message should toggle together without exposing either string.
        const auto family = kind == PrivacyKind::Nickname ? PrivacyKind::Text : kind;
        const auto name   = QString::number ( int ( family ) ) + '/' + key.simplified ().toCaseFolded ();
        auto       it     = ids.constFind ( name );
        const int  id     = it != ids.cend () ? it.value () : int ( ids.size () ) + 1;
        if ( it == ids.cend () )
            ids.insert ( name, id );
        result.targets.append ( { r, id, kind, kind != PrivacyKind::Text } );
    }
};

// Chat avatars are compact, structured regions on a fairly uniform background.
// Use low resolution for the component walk, then map back to actual pixels.
struct Portrait
{
    QRect  rect;
    QImage sample;
    int    id;
    bool   repeated = false;
};

int difference ( QRgb a, QRgb b )
{
    return std::abs ( qRed ( a ) - qRed ( b ) ) + std::abs ( qGreen ( a ) - qGreen ( b ) )
         + std::abs ( qBlue ( a ) - qBlue ( b ) );
}

bool similar ( const QImage& a, const QImage& b )
{
    int sum = 0;
    for ( int y = 0; y < a.height (); ++y )
        for ( int x = 0; x < a.width (); ++x )
            sum += difference ( a.pixel ( x, y ), b.pixel ( x, y ) );
    return sum < a.width () * a.height () * 42;
}

QList<Portrait> portraits ( const QImage& image, const QList<QrCode>& codes, const Stop& stop )
{
    QList<Portrait> found;
    if ( image.width () < 56 || image.height () < 28 )
        return found;
    const auto small =
        ( qMax ( image.width (), image.height () ) > 2048
                ? image.scaled ( 2048, 2048, Qt::KeepAspectRatio, Qt::FastTransformation )
                : image )
            .convertToFormat ( QImage::Format_RGB32 );
    const int w = small.width (), h = small.height ();
    if ( !w || !h )
        return found;
    const QTransform map = QTransform::fromScale ( double ( image.width () ) / w, double ( image.height () ) / h );
    // Sample the most frequent colour instead of assuming a light theme.
    QHash<QRgb, int> histogram;
    QRgb             paper = 0;
    int              most  = 0;
    for ( int y = 0; y < h; y += 7 )
        for ( int x = 0; x < w; x += 7 )
        {
            const QRgb color = small.pixel ( x, y ) & 0xfff8f8f8;
            const int  count = ++histogram[ color ];
            if ( count > most )
            {
                most  = count;
                paper = color;
            }
        }
    if ( most * 49 < w * h / 8 )
        return found;
    QByteArray mask ( w * h, Qt::Uninitialized );
    auto*      pixels = mask.data ();
    for ( int y = 0; y < h; ++y )
    {
        const auto row = reinterpret_cast<const QRgb*> ( small.constScanLine ( y ) );
        for ( int x = 0; x < w; ++x )
            pixels[ y * w + x ] = difference ( row[ x ], paper ) > 90;
    }
    QList<int> todo;
    const int  minSide = qMax ( 10, qRound ( 21 / map.m11 () ) );
    for ( int offset = 0; offset < w * h && found.size () < 256; ++offset )
    {
        if ( !pixels[ offset ] )
            continue;
        if ( stop->load () )
            return {};
        todo.clear ();
        todo.append ( offset );
        pixels[ offset ] = 0;
        int  first = w, last = 0, bottom = 0, top = offset / w;
        auto visit = [ & ] ( int i )
        {
            if ( pixels[ i ] )
            {
                pixels[ i ] = 0;
                todo.append ( i );
            }
        };
        for ( int k = 0; k < todo.size (); ++k )
        {
            const int i = todo.at ( k ), x = i % w, y = i / w;
            first  = qMin ( first, x );
            last   = qMax ( last, x );
            bottom = qMax ( bottom, y );
            if ( x > 0 )
                visit ( i - 1 );
            if ( x + 1 < w )
                visit ( i + 1 );
            if ( y > 0 )
                visit ( i - w );
            if ( y + 1 < h )
                visit ( i + w );
        }
        const QRect area ( QPoint ( first, top ), QPoint ( last, bottom ) );
        const int   a = area.width (), b = area.height ();
        if ( a < minSide || b < minSide || a > 260 || a * 5 > b * 6 || b * 5 > a * 6 || todo.size () * 10 < a * b * 5
             || a * 3 > w )
            continue;
        // Dense Chinese characters can be as square as a small avatar. Reject
        // components made mostly of thin strokes before erasing them for OCR.
        const int radius = qMax ( 2, qRound ( qMin ( a, b ) / 12.0 ) );
        int       solid  = 0;
        for ( int y = top + radius; y <= bottom - radius; ++y )
        {
            const auto row   = reinterpret_cast<const QRgb*> ( small.constScanLine ( y ) );
            const auto above = reinterpret_cast<const QRgb*> ( small.constScanLine ( y - radius ) );
            const auto below = reinterpret_cast<const QRgb*> ( small.constScanLine ( y + radius ) );
            for ( int x = first + radius; x <= last - radius; ++x )
                solid += difference ( row[ x ], paper ) > 90 && difference ( row[ x - radius ], paper ) > 90
                      && difference ( row[ x + radius ], paper ) > 90 && difference ( above[ x ], paper ) > 90
                      && difference ( below[ x ], paper ) > 90;
        }
        if ( solid * 6 < a * b )
            continue;
        const auto rect = map.mapRect ( area );
        if ( std::any_of (
                 codes.begin (),
                 codes.end (),
                 [ & ] ( const QrCode& code )
                 {
                     return code.corners.boundingRect ().intersects ( rect );
                 }
             ) )
            continue;
        auto sample = small.copy ( area ).scaled ( 12, 12, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
        int  varied = 0;
        for ( int y = 1; y < 11; ++y )
            for ( int x = 1; x < 11; ++x )
                varied += difference ( sample.pixel ( x, y ), sample.pixel ( 6, 6 ) ) > 75;
        if ( varied < 6 )
            continue;
        Portrait p{ rect, sample, int ( found.size () ) };
        for ( auto& previous : found )
            if ( similar ( previous.sample, sample ) )
            {
                p.id       = previous.id;
                p.repeated = previous.repeated = true;
                break;
            }
        found.append ( std::move ( p ) );
    }
    return found;
}

// hOCR character boxes avoid masking the "Email:" label along with the address
// when an OCR word contains both. Track each normalized character's original box.
QList<Line> linesFrom ( const QByteArray& xml, const QTransform& toSource, QRect page )
{
    QList<Line>                     lines;
    QXmlStreamReader                reader ( xml );
    static const QRegularExpression box ( R"(x_bboxes (\d+) (\d+) (\d+) (\d+))" );
    Line                            line;
    bool                            newWord = false;
    auto                            flush   = [ & ]
    {
        if ( !line.text.isEmpty () )
            lines.append ( std::move ( line ) );
        line = {};
    };
    while ( !reader.atEnd () )
    {
        if ( reader.readNext () != QXmlStreamReader::StartElement || reader.name () != u"span" )
            continue;
        const auto attrs = reader.attributes ();
        const auto type  = attrs.value ( "class" );
        if ( type == u"ocr_line" )
            flush ();
        if ( type == u"ocrx_word" )
            newWord = true;
        if ( type != u"ocrx_cinfo" )
            continue;
        const auto match = box.match ( attrs.value ( "title" ).toString () );
        if ( !match.hasMatch () )
            continue;
        const int  left = match.captured ( 1 ).toInt (), top = match.captured ( 2 ).toInt ();
        const int  right = match.captured ( 3 ).toInt (), bottom = match.captured ( 4 ).toInt ();
        const auto rect =
            toSource.mapRect ( QRectF ( left, top, right - left, bottom - top ) ).toAlignedRect ().intersected ( page );
        auto value = reader.readElementText ().normalized ( QString::NormalizationForm_KC ).trimmed ();
        if ( rect.isEmpty () || value.isEmpty () )
            continue;
        if ( !line.text.isEmpty () )
        {
            const int gap    = rect.left () - line.cells.last ().right () - 1;
            const int height = qMax ( rect.height (), line.bounds.height () );
            if ( gap > height * 1.3 || line.text.size () > 2048 )
                flush ();
            else if (
                newWord && gap * 5 > height && line.text.back ().isLetterOrNumber ()
                && value.front ().isLetterOrNumber ()
            )
            {
                line.text += ' ';
                line.cells.append ( QRect () );
            }
        }
        newWord = false;
        value.replace ( QChar ( 0x3002 ), '.' );
        line.text += value;
        for ( int i = 0; i < value.size (); ++i )
            line.cells.append ( rect );
        line.bounds |= rect;
    }
    flush ();
    return lines;
}

// Sparse OCR can report a field label while dropping a short value after it.
// Only use ink on that row when the separator is visible and the value is
// otherwise unaccounted for. Do not send guessed text to the editor.
QRect unreadName ( const QImage& gray, const Line& label )
{
    const auto row = label.bounds;
    const int  h   = row.height ();
    if ( gray.isNull () || h < 6 || h > 256 )
        return {};
    const auto band      = row.adjusted ( 0, -h / 8, 16 * h, h / 8 ).intersected ( gray.rect () );
    bool       separator = label.text.endsWith ( ':' ) || label.text.endsWith ( '=' );
    bool       dots      = false;
    QRect      ink;
    for ( int x = row.right () + 1; x <= band.right (); ++x )
    {
        if ( ink.isEmpty () && x - row.right () > h * 2 )
            break;
        int  runs = 0;
        bool dark = false;
        for ( int y = band.top (); y <= band.bottom (); ++y )
        {
            const bool on = gray.constScanLine ( y )[ x ] < 128;
            if ( on )
            {
                ink |= QRect ( x, y, 1, 1 );
                runs += !dark;
            }
            dark = on;
        }
        if ( runs )
            dots |= runs == 2;
        else if ( !ink.isEmpty () && !separator )
        {
            if ( !dots || ink.width () * 3 > h || ink.height () * 2 < h || ink.height () > h )
                return {};
            separator = true;
            ink       = {};
        }
        else if ( !ink.isEmpty () && x - ink.right () > h / 2 )
            break;
    }
    return separator && ink.width () >= h / 2 && ink.height () >= h / 2 ? ink : QRect ();
}

void detectText ( const Line& line, bool byAvatar, Targets& output )
{
    const auto& text = line.text;
    QByteArray  used ( text.size (), 0 );
    const int   margin = qBound ( 2, line.bounds.height () / 6, 8 );
    auto        add    = [ & ] ( PrivacyKind kind, int start, int end )
    {
        if ( start < 0 || start >= end || end > text.size () )
            return;
        QRect rect;
        for ( int i = start; i < end; ++i )
        {
            if ( used.at ( i ) )
                return;
            rect |= line.cells[ i ];
        }
        auto key = text.mid ( start, end - start );
        if ( kind == PrivacyKind::Phone )
        {
            key.remove ( QRegularExpression ( R"([^0-9])" ) );
            if ( key.size () == 13 && key.startsWith ( "86" ) )
                key.remove ( 0, 2 );
        }
        if ( key.isEmpty () || rect.isEmpty () )
            return;
        std::fill ( used.begin () + start, used.begin () + end, 1 );
        output.add ( rect, kind, key, margin );
    };
    static const QRegularExpression email (
        R"(([a-z0-9_%+-]+(?:\.[a-z0-9_%+-]+)*@[a-z0-9-]+(?:\.[a-z0-9-]+)*\.[a-z]{2,32})(?![a-z0-9]))",
        QRegularExpression::CaseInsensitiveOption
    );
    static const QRegularExpression url (
        R"(((?:(?:https?|ftp)://|www\.)[a-z0-9._:-]+|(?:[a-z0-9-]+\.)+(?:com|net|org|cn|io|me|dev|edu|gov|info|app|xyz|co|test|example|invalid)(?![a-z0-9-]))(?:[/?#][a-z0-9!$&'()*+,;=:@%_.~/?#-]*)?)",
        QRegularExpression::CaseInsensitiveOption
    );
    static const QRegularExpression ip ( R"((?<![0-9.])(?:[0-9]{1,3}\.){3}[0-9]{1,3}(?![0-9.]))" );
    static const QRegularExpression version (
        R"((?:版本号?|\b(?:version|ver|v))[\s:=]*$)",
        QRegularExpression::CaseInsensitiveOption
    );
    static const QRegularExpression v6 (
        R"((?<![a-z0-9:])(?:[a-f0-9]{0,4}:){2,8}[a-f0-9]{0,4}(?![a-z0-9:]))",
        QRegularExpression::CaseInsensitiveOption
    );
    static const QRegularExpression phone (
        R"((?<![0-9])(?:(?:\+?86[ -]?)?1[3-9][0-9][ -]?[0-9]{4}[ -]?[0-9]{4}|0[1-9][0-9]{1,2}[- ][0-9]{7,8}|\+[1-9](?:[ ()-]*[0-9]){7,14}|\([0-9]{3}\)[ -]?[0-9]{3}-[0-9]{4})(?![0-9]))"
    );
    static const QRegularExpression nickname (
        R"((?:昵称|用户名|姓名|联系人|微信号|\b(?:display ?name|nick(?:name)?|user(?:name)?|name)\b)\s*[:=]\s*(@?[\p{L}\p{N}_.-]{1,36}(?: +[\p{L}'-]{1,24}(?![\p{L}:])){0,2}))",
        QRegularExpression::CaseInsensitiveOption
    );
    static const QRegularExpression handle ( R"(@[\p{L}\p{N}_-]{2,32})" );
    auto                            matches = [ & ] ( const QRegularExpression& re, PrivacyKind kind, int part = 0 )
    {
        auto it = re.globalMatch ( text );
        while ( it.hasNext () )
        {
            const auto match = it.next ();
            if ( kind == PrivacyKind::Ip && !match.captured ().contains ( ':' ) )
            {
                const auto numbers = match.captured ().split ( '.' );
                if ( version.match ( text.left ( match.capturedStart () ) ).hasMatch ()
                     || std::any_of (
                         numbers.begin (),
                         numbers.end (),
                         [] ( const QString& s )
                         {
                             return s.toInt () > 255;
                         }
                     ) )
                    continue;
            }
            else if ( kind == PrivacyKind::Ip )
            {
                const auto value = match.captured ();
                const auto count = value.split ( ':', Qt::SkipEmptyParts ).size ();
                if ( value.contains ( ":::" ) || value.count ( "::" ) > 1 || count == 0
                     || ( value.startsWith ( ':' ) && !value.startsWith ( "::" ) )
                     || ( value.endsWith ( ':' ) && !value.endsWith ( "::" ) )
                     || ( value.contains ( "::" ) ? count >= 8 : count != 8 ) )
                    continue;
            }
            add ( kind, match.capturedStart ( part ), match.capturedEnd ( part ) );
        }
    };
    matches ( email, PrivacyKind::Email );
    matches ( url, PrivacyKind::Url );
    matches ( ip, PrivacyKind::Ip );
    matches ( v6, PrivacyKind::Ip );
    matches ( phone, PrivacyKind::Phone );
    matches ( nickname, PrivacyKind::Nickname, 1 );
    matches ( handle, PrivacyKind::Nickname );
    static const QRegularExpression hasLetter ( R"(\p{L})" ), hasWord ( R"([\p{L}\p{N}])" );
    static const QRegularExpression punctuation ( R"([,.!?:;，。！？])" );
    if ( byAvatar && text.size () <= 24 && text.contains ( hasLetter ) )
    {
        int prefix = 0;
        while (
            prefix < text.size () && ( text[ prefix ] == ':' || text[ prefix ] == '=' || text[ prefix ].isSpace () )
        )
            ++prefix;
        if ( !text.mid ( prefix ).contains ( punctuation ) )
            add ( PrivacyKind::Nickname, prefix, text.size () );
    }
    // Ordinary words are still click targets, but start out unmasked.
    int start = 0;
    for ( int i = 0; i <= text.size (); ++i )
    {
        if ( i < text.size () && !used.at ( i ) && !text.at ( i ).isSpace () )
            continue;
        if ( start < i && text.mid ( start, i - start ).contains ( hasWord ) )
            add ( PrivacyKind::Text, start, i );
        start = i + 1;
    }
}

Result scan ( QImage image, const QString& engine, const QString& language, const Stop& stop )
{
    if ( stop->load () )
        return {};
    if ( image.isNull () || image.width () < 3 || image.height () < 3 )
        return { {}, "请先框选需要识别的区域。" };
    if ( image.sizeInBytes () > 512LL * 1024 * 1024 || image.width () > 32000 || image.height () > 32000 )
        return { {}, "图片过大，请分区识别。" };
    image.setDevicePixelRatio ( 1.0 );
    Targets    output{ image.rect (), {}, {} };
    const auto codes = readQrCodes ( image );
    for ( const auto& qr : codes )
    {
        const auto rect = qr.corners.boundingRect ().toAlignedRect ();
        output.add ( rect, PrivacyKind::Qr, qr.text, qMax ( 3, rect.width () / 25 ) );
    }
    if ( stop->load () )
        return {};
    const auto avatars = portraits ( image, codes, stop );
    if ( stop->load () )
        return {};
    QList<Line> lines;
    QImage      textImage;
    if ( engine.isEmpty () )
        output.result.warning = "未找到文字识别组件，无法自动识别文字。";
    else
    {
        QImage     gray;
        const auto background = PrivacyScan::textBackground ( image );
        if ( background == Qt::transparent )
            gray = image.convertToFormat ( QImage::Format_Grayscale8 );
        else
        {
            gray = QImage ( image.size (), QImage::Format_Grayscale8 );
            if ( !gray.isNull () )
            {
                gray.fill ( background );
                QPainter p ( &gray );
                p.drawImage ( 0, 0, image );
            }
        }
        if ( gray.isNull () )
            return { output.result.targets, "无法准备文字识别图像。" };
        int dark = 0, total = 0;
        for ( int y = 0; y < gray.height (); y += 9 )
            for ( int x = 0; x < gray.width (); x += 9 )
            {
                dark += gray.constScanLine ( y )[ x ] < 128;
                ++total;
            }
        if ( dark * 2 > total )
            gray.invertPixels ();
        {
            QPainter p ( &gray );
            for ( const auto& code : output.result.targets )
                p.fillRect ( code.rect, Qt::white );
            for ( const auto& avatar : avatars )
                p.fillRect ( avatar.rect, Qt::white );
        }
        textImage = gray;
        if ( gray.width () < 1000 && gray.height () < 1200 )
            gray = gray.scaled ( gray.size () * 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
        const auto map = QTransform::fromScale (
            double ( image.width () ) / gray.width (),
            double ( image.height () ) / gray.height ()
        );
        QBuffer bytes;
        bytes.open ( QIODevice::WriteOnly );
        if ( !gray.save ( &bytes, "PNG" ) )
            return { output.result.targets, "无法准备文字识别图像。" };
        if ( stop->load () )
            return {};
        QProcess process;
        auto     env = QProcessEnvironment::systemEnvironment ();
        // A single Tesseract worker avoids OpenMP start/sync costs on UI crops
        // and leaves CPU capacity for the live preview. Do not change the host.
        env.insert ( "OMP_THREAD_LIMIT", "1" );
#ifdef Q_OS_WIN
        if ( engine == QCoreApplication::applicationDirPath () + "/Tools/OCR/tesseract.exe" )
        {
            process.setWorkingDirectory ( QFileInfo ( engine ).absolutePath () );
            env.insert ( "TESSDATA_PREFIX", "tessdata" );
        }
#endif
        process.setProcessEnvironment ( env );
        // The portable OCR component ships with TSV only. Explicit hOCR flags
        // produce per-character positions without extra files or a disk image.
        process.start (
            engine,
            { "stdin",
                "stdout",
                "-l",
                language,
                "--psm",
                "11",
                "-c",
                "tessedit_create_hocr=1",
                "-c",
                "hocr_char_boxes=1" }
        );
        process.write ( bytes.data () );
        process.closeWriteChannel ();
        QElapsedTimer timer;
        timer.start ();
        while ( !process.waitForFinished ( 40 ) && process.state () != QProcess::NotRunning )
        {
            if ( stop->load () || timer.elapsed () > 20000 )
            {
                process.kill ();
                process.waitForFinished ();
                break;
            }
        }
        if ( stop->load () )
            return {};
        const auto xml = process.readAllStandardOutput ();
        if ( process.exitStatus () != QProcess::NormalExit || process.exitCode () || xml.isEmpty () )
            output.result.warning = "文字识别未完成，请检查未遮挡的区域。";
        else
            lines = linesFrom ( xml, map, image.rect () );
    }
    QList<bool> names ( lines.size (), false );
    for ( const auto& p : avatars )
    {
        const int  side     = p.rect.height ();
        const bool left     = p.rect.center ().x () < image.width () / 2;
        bool       adjacent = false;
        for ( int i = 0; i < lines.size (); ++i )
        {
            const auto& line = lines[ i ].bounds;
            const int   dx   = left ? line.left () - p.rect.right () : p.rect.left () - line.right ();
            if ( dx < -2 || dx > side * 1.8 || line.bottom () < p.rect.top () || line.top () > p.rect.bottom ()
                 || line.height () > side * .8 )
                continue;
            adjacent = true;
            if ( line.height () <= side * .55 && std::abs ( line.top () - p.rect.top () ) <= side * .23 )
                names[ i ] = true;
        }
        if ( adjacent || p.repeated )
            output.add ( p.rect, PrivacyKind::Avatar, QString::number ( p.id ), qMax ( 2, side / 18 ) );
    }
    static const QRegularExpression label (
        R"((?:昵称|用户名|姓名|联系人|微信号|\b(?:display ?name|nick(?:name)?|user(?:name)?|name))\s*[:=]?$)",
        QRegularExpression::CaseInsensitiveOption
    );
    for ( int i = 0; i < lines.size (); ++i )
    {
        const auto& field = lines[ i ];
        if ( !label.match ( field.text ).hasMatch () )
            continue;
        if ( i + 1 < lines.size () )
        {
            const auto& next = lines[ i + 1 ].bounds;
            const int   gap  = next.left () - field.bounds.right ();
            if ( gap >= 0 && gap <= next.height () * 2
                 && qAbs ( field.bounds.center ().y () - next.center ().y () ) <= next.height () / 2 )
            {
                names[ i + 1 ] = true;
                continue;
            }
        }
        const auto area = unreadName ( textImage, field );
        if ( area.isEmpty ()
             || std::any_of (
                 lines.cbegin (),
                 lines.cend (),
                 [ & ] ( const Line& l )
                 {
                     return area.intersects ( l.bounds );
                 }
             ) )
            continue;
        output.add (
            area,
            PrivacyKind::Nickname,
            QStringLiteral ( "/unread/%1" ).arg ( i ),
            qBound ( 2, area.height () / 6, 8 )
        );
    }
    for ( int i = 0; i < lines.size (); ++i )
        detectText ( lines[ i ], names[ i ], output );
    return output.result;
}
} // namespace

Qt::GlobalColor PrivacyScan::textBackground ( const QImage& image )
{
    if ( !image.hasAlphaChannel () )
        return Qt::transparent;
    // Transparent PNGs can contain either dark or light glyphs. Discarding
    // alpha here would make black text disappear into transparent black.
    const int step        = qMax ( 2, qMax ( image.width (), image.height () ) / 320 );
    int       contrast    = 0;
    bool      transparent = false;
    for ( int y = 0; y < image.height (); y += step )
        for ( int x = 0; x < image.width (); x += step )
        {
            const auto c = image.pixelColor ( x, y );
            transparent |= c.alpha () != 255;
            contrast += c.alpha () * ( qGray ( c.rgb () ) < 128 ? 1 : -1 );
        }
    if ( !transparent )
        return Qt::transparent;
    return contrast >= 0 ? Qt::white : Qt::black;
}

PrivacyScan::PrivacyScan ( QObject* parent )
    : QObject ( parent )
{
}

PrivacyScan::~PrivacyScan ()
{
    cancel ();
}

bool PrivacyScan::running () const
{
    return bool ( pending );
}

void PrivacyScan::cancel ()
{
    if ( pending )
        pending->store ( true );
    pending.reset ();
}

void PrivacyScan::start ( QImage image )
{
    cancel ();
    pending             = std::make_shared<std::atomic_bool> ( false );
    const auto stop     = pending;
    const auto engine   = tesseractExecutable ();
    const auto language = QSettings ().value ( "language", "chi_sim+eng" ).toString ();
    auto*      watcher  = new QFutureWatcher<Result> ( this );
    connect (
        watcher,
        &QFutureWatcher<Result>::finished,
        this,
        [ this, watcher, stop ]
        {
            watcher->deleteLater ();
            if ( pending != stop )
                return;
            pending.reset ();
            auto result = watcher->result ();
            emit finished ( std::move ( result.targets ), std::move ( result.warning ) );
        }
    );
    watcher->setFuture ( QtConcurrent::run ( scan, std::move ( image ), engine, language, stop ) );
}
