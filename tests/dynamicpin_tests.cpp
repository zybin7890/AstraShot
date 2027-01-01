// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "dynamicpin.h"

#include <QBuffer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace
{
// Three synthetic 4x2 frames: red for 140ms, green for 290ms, blue for 80ms.
// Inline encoded fixtures keep this test independent of FFmpeg and the network.
const QByteArray gif = QByteArray::fromBase64 (
    "R0lGODlhBAACAIEAAAAAAP8AAAD/AAAA/yH/C05FVFNDQVBFMi4wAwEAAAAh+QQEDgAAACwAAAAABAACAAACBwzDMAzDMAUA"
    "IfkEBB0AAAAsAAAAAAQAAgAAAgcURVEURVEFACH5BAQIAAAALAAAAAAEAAIAAAIHHMdxHMdxBQA7"
);
const QByteArray png = QByteArray::fromBase64 (
    "iVBORw0KGgoAAAANSUhEUgAAAAQAAAACCAYAAAB/qH1jAAAACGFjVEwAAAADAAAAAM7tusAAAAAaZmNUTAAAAAAAAAAEAAAA"
    "AgAAAAAAAAAAAIwD6AAAhC0IEAAAABJJREFUeJxj+M/A8B8ZM6ALAAAPIQ/xBDfGnwAAABpmY1RMAAAAAQAAAAQAAAACAAAA"
    "AAAAAAABIgPoAAAbFRCWAAAADGZkQVQAAAACeJxjYPiPBtE74Fe1AAAACmZkQVQAAAADBQAHKQ/xjgNIFAAAABpmY1RMAAAA"
    "BAAAAAQAAAACAAAAAAAAAAAAUAPoAADIdDvbAAAAFWZkQVQAAAAFeJxjYGD4/x8VowkAAP8iD/FCjYcmAAAAAElFTkSuQmCC"
);
const QByteArray webp = QByteArray::fromBase64 (
    "UklGRrQAAABXRUJQVlA4WAoAAAASAAAAAwAAAQAAQU5JTQYAAAAAAAAAAABBTk1GKAAAAAAAAAAAAAMAAAEAAIwAAAJWUDhM"
    "DwAAAC8DQAAABxD9j/4HIqL/AQBBTk1GKAAAAAAAAAAAAAMAAAEAACIBAAJWUDhMDwAAAC8DQAAAB9D/iP4HIqL/AQBBTk1G"
    "KAAAAAAAAAAAAAMAAAEAAFAAAAJWUDhMDwAAAC8DQAAABxDR//4HIqL/AQA="
);
using Pin = std::unique_ptr<DynamicPin>;
} // namespace

class DynamicPinTests final : public QObject
{
    Q_OBJECT

private slots:
    void playback_data ()
    {
        QTest::addColumn<QByteArray> ( "encoded" );
        QTest::addColumn<QString> ( "suffix" );
        QTest::newRow ( "gif" ) << gif << QString ( "gif" );
        QTest::newRow ( "apng" ) << png << QString ( "png" );
        QTest::newRow ( "webp" ) << webp << QString ( "webp" );
    }
    void playback ()
    {
        QFETCH ( QByteArray, encoded );
        QFETCH ( QString, suffix );
        QTemporaryDir dir;
        QVERIFY ( dir.isValid () );
        QFile file ( dir.filePath ( "测试." + suffix ) );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        QCOMPARE ( file.write ( encoded ), encoded.size () );
        file.close ();
        Pin pin ( DynamicPin::fromFile ( file.fileName () ) );
        QVERIFY ( pin );
        QVERIFY ( file.remove () );
        QCOMPARE ( pin->bytes (), encoded );
        QCOMPARE ( pin->suffix (), suffix );
        QCOMPARE ( pin->count (), 3 );
        QCOMPARE ( pin->frame ().size (), QSize ( 4, 2 ) );
        QCOMPARE ( pin->frame ().pixelColor ( 1, 1 ), QColor ( Qt::red ) );
        QCOMPARE ( pin->speed (), 1. );
        QVERIFY ( pin->playing () );
        QSignalSpy    frames ( pin.get (), &DynamicPin::frameChanged );
        QElapsedTimer watch;
        watch.start ();
        for ( const int index : { 1, 2, 0 } )
        {
            QVERIFY ( frames.wait ( 2000 ) );
            const auto ms = watch.restart ();
            qInfo () << "displayed" << index << "after" << ms << "ms";
            QCOMPARE ( pin->index (), index );
            QCOMPARE (
                pin->frame ().pixelColor ( 1, 0 ),
                QColor (
                    index == 0   ? Qt::red
                    : index == 1 ? Qt::green
                                 : Qt::blue
                )
            );
            if ( index == 2 )
                QVERIFY ( ms >= 220 );
        }
        pin->step ( -1 );
        QVERIFY ( !pin->playing () );
        QCOMPARE ( pin->index (), 2 );
        QCOMPARE ( pin->frame ().pixelColor ( 3, 0 ), QColor ( Qt::blue ) );
        QVERIFY ( !frames.wait ( 150 ) );
        pin->step ( 1 );
        QCOMPARE ( pin->index (), 0 );
        pin->step ( 1 );
        QCOMPARE ( pin->index (), 1 );
        pin->changeSpeed ( 1 );
        QCOMPARE ( pin->speed (), 1.5 );
        pin->changeSpeed ( -1 );
        QCOMPARE ( pin->speed (), 1. );
        pin->changeSpeed ( -1 );
        QCOMPARE ( pin->speed (), 2. / 3. );
        for ( int i = 0; i < 20; ++i )
            pin->changeSpeed ( 1 );
        QCOMPARE ( pin->speed (), 8. );
        for ( int i = 0; i < 20; ++i )
            pin->changeSpeed ( -1 );
        QCOMPARE ( pin->speed (), .1 );
        pin->changeSpeed ( 0 );
        QCOMPARE ( pin->speed (), 1. );
        QVERIFY ( !pin->playing () );
        pin->suspend ( true );
        pin->toggle ();
        QVERIFY ( pin->playing () );
        QVERIFY ( !frames.wait ( 330 ) );
        pin->suspend ( false );
        QVERIFY ( frames.wait ( 1200 ) );
        QCOMPARE ( pin->index (), 2 );
        pin->restore ( 1, 1.5, false );
        QCOMPARE ( pin->frame ().pixelColor ( 0, 0 ), QColor ( Qt::green ) );
        QCOMPARE ( pin->speed (), 1.5 );
        QVERIFY ( !pin->playing () );
    }

    void apngDisposal ()
    {
        // Standalone black poster, partial first frame, split fdAT, OVER,
        // PREVIOUS, BACKGROUND and finally a fully transparent SOURCE patch.
        const auto data = QByteArray::fromBase64 (
            "iVBORw0KGgoAAAANSUhEUgAAAAQAAAACCAYAAAB/qH1jAAAACGFjVEwAAAAEAAAAAHzNZtAAAAAQSURBVHicY2BgYPiPhlEF"
            "AHumB/l/OmyWAAAAGmZjVEwAAAAAAAAAAgAAAAIAAAAAAAAAAACMA+gAABnxAwMAAAAVZmRBVAAAAAF4nGP4z8DwH4QZYAwA"
            "R8oH+WAFInsAAAAaZmNUTAAAAAIAAAACAAAAAgAAAAEAAAAAAIwD6AIBcNhdPgAAAAxmZEFUAAAAA3icY2D4z9AAerdO7QAA"
            "AAxmZEFUAAAABMYwBgA07AX9pXmh8wAAABpmY1RMAAAABQAAAAIAAAACAAAAAgAAAAAAjAPoAQDDqcDEAAAAFGZkQVQAAAAG"
            "eJxjYGD4/x+CoQwAP9IH+aUI5oIAAAAaZmNUTAAAAAcAAAABAAAAAgAAAAAAAAAAAIwD6AAAzB4dBAAAABRmZEFUAAAACHic"
            "Y/j16xcDA4gAACBEBd1KTNk6AAAAAElFTkSuQmCC"
        );
        Pin pin ( DynamicPin::fromData ( data ) );
        QVERIFY ( pin );
        QCOMPARE ( pin->count (), 4 );
        auto pixel = [ & ] ( int x )
        {
            return pin->frame ().pixelColor ( x, 0 );
        };
        QCOMPARE ( pixel ( 0 ), QColor ( Qt::red ) );
        QCOMPARE ( pixel ( 3 ), QColor ( Qt::transparent ) );
        pin->step ( 1 );
        QCOMPARE ( pixel ( 1 ), QColor ( 127, 128, 0 ) );
        QCOMPARE ( pixel ( 2 ), QColor ( 0, 255, 0, 128 ) );
        pin->step ( 1 );
        QCOMPARE ( pixel ( 1 ), QColor ( Qt::red ) );
        QCOMPARE ( pixel ( 3 ), QColor ( Qt::blue ) );
        pin->step ( 1 );
        QCOMPARE ( pixel ( 0 ), QColor ( Qt::transparent ) );
        QCOMPARE ( pixel ( 1 ), QColor ( Qt::red ) );
        QCOMPARE ( pixel ( 2 ), QColor ( Qt::transparent ) );
        pin->step ( -1 );
        QCOMPARE ( pixel ( 3 ), QColor ( Qt::blue ) );
    }

    void webpDisposal ()
    {
        // A half-width green patch must be cleared before drawing the blue patch.
        const auto data = QByteArray::fromBase64 (
            "UklGRrQAAABXRUJQVlA4WAoAAAASAAAAAwAAAQAAQU5JTQYAAAAAAAAAAABBTk1GKAAAAAAAAAAAAAMAAAEAAIwAAAJWUDhM"
            "DwAAAC8DQAAABxD9j/4HIqL/AQBBTk1GKAAAAAAAAAAAAAEAAAEAACIBAAFWUDhMDwAAAC8BQAAAB9D/iP4HIqL/AQBBTk1G"
            "KAAAAAEAAAAAAAEAAAEAAFAAAAJWUDhMDwAAAC8BQAAABxDR//4HIqL/AQA="
        );
        Pin pin ( DynamicPin::fromData ( data ) );
        QVERIFY ( pin );
        pin->step ( 1 );
        QCOMPARE ( pin->frame ().pixelColor ( 0, 0 ), QColor ( Qt::green ) );
        QCOMPARE ( pin->frame ().pixelColor ( 3, 0 ), QColor ( Qt::red ) );
        pin->step ( 1 );
        QCOMPARE ( pin->frame ().pixelColor ( 0, 0 ), QColor ( Qt::transparent ) );
        QCOMPARE ( pin->frame ().pixelColor ( 3, 0 ), QColor ( Qt::blue ) );
    }

    void longSequence ()
    {
        // More frames than the cache can retain. Re-enter a previous loop.
        const int start = int ( gif.indexOf ( QByteArray::fromHex ( "21f904" ) ) );
        QVERIFY ( start > 0 );
        const auto cycle = gif.sliced ( start, gif.size () - start - 1 );
        auto       bytes = gif.left ( start ) + cycle.repeated ( 80 ) + gif.last ( 1 );
        Pin        pin ( DynamicPin::fromData ( QByteArray::fromRawData ( bytes.constData (), bytes.size () ) ) );
        QVERIFY ( pin );
        bytes.fill ( 0 );
        QCOMPARE ( pin->count (), 240 );
        for ( int i = 0; i < 241; ++i )
        {
            pin->step ( 1 );
            QCOMPARE ( pin->index (), ( i + 1 ) % 240 );
            QCOMPARE (
                pin->frame ().pixelColor ( 1, 0 ),
                QColor (
                    i % 3 == 0   ? Qt::green
                    : i % 3 == 1 ? Qt::blue
                                 : Qt::red
                )
            );
        }
        pin->step ( -1 );
        pin->step ( -1 );
        QCOMPARE ( pin->index (), 239 );
        QCOMPARE ( pin->frame ().pixelColor ( 1, 0 ), QColor ( Qt::blue ) );
        pin->restore ( 17, 2., false );
        QCOMPARE ( pin->index (), 17 );
        QCOMPARE ( pin->frame ().pixelColor ( 1, 0 ), QColor ( Qt::blue ) );
    }

    void stillAndMalformed ()
    {
        QImage still ( 10, 12, QImage::Format_ARGB32 );
        still.fill ( Qt::black );
        QBuffer buffer;
        QVERIFY ( buffer.open ( QIODevice::WriteOnly ) );
        QVERIFY ( still.save ( &buffer, "PNG" ) );
        QVERIFY ( !DynamicPin::fromData ( buffer.data () ) );
        QVERIFY ( !DynamicPin::fromData ( png.chopped ( 6 ) ) );
        QVERIFY ( !DynamicPin::fromData ( webp.chopped ( 11 ) ) );
        auto wrong = png;
        wrong[ wrong.indexOf ( "fdAT" ) + 9 ] ^= 1;
        QVERIFY ( !DynamicPin::fromData ( wrong ) );
        auto outside                              = webp;
        outside[ outside.indexOf ( "ANMF" ) + 8 ] = 3;
        QVERIFY ( !DynamicPin::fromData ( outside ) );
        const auto frame = QByteArray::fromHex ( "21f904" );
        const auto one   = gif.left ( gif.indexOf ( frame, gif.indexOf ( frame ) + 4 ) ) + gif.last ( 1 );
        QVERIFY ( !DynamicPin::fromData ( one ) );
    }
};

QTEST_GUILESS_MAIN ( DynamicPinTests )
#include "dynamicpin_tests.moc"
