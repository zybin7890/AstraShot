// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "background.h"

#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QPainter>
#include <QTest>

namespace
{
QImage fixture ( bool gradient = false, bool antialias = false )
{
    QImage image ( 560, 400, QImage::Format_ARGB32 );
    image.fill ( Qt::white );
    QPainter p ( &image );
    p.setRenderHint ( QPainter::Antialiasing, antialias );
    if ( gradient )
    {
        QLinearGradient sky ( 0, 0, image.width (), image.height () );
        sky.setColorAt ( 0, "#b1dafa" );
        sky.setColorAt ( 1, "#fbf1cd" );
        p.fillRect ( image.rect (), sky );
    }
    p.setPen ( Qt::NoPen );
    p.setBrush ( QColor ( "#0c524c" ) );
    p.drawEllipse ( QRect ( 160, 48, 240, 142 ) );
    p.setBrush ( QColor ( "#107c73" ) );
    p.drawRoundedRect ( QRect ( 100, 100, 360, 236 ), 42, 42 );
    p.setBrush ( QColor ( "#fdb657" ) );
    p.drawRoundedRect ( QRect ( 170, 174, 220, 104 ), 38, 38 );
    p.setBrush ( Qt::white );
    p.drawEllipse ( QRect ( 210, 200, 50, 50 ) );
    p.drawEllipse ( QRect ( 300, 200, 50, 50 ) );
    return image;
}

void save ( const QImage& image, QString name )
{
    const auto root = qEnvironmentVariable ( "ASTRASHOT_BACKGROUND_SHOTS" );
    if ( !root.isEmpty () )
        QVERIFY ( image.save ( QDir ( root ).filePath ( name + ".png" ) ) );
}
} // namespace

class BackgroundTests final : public QObject
{
    Q_OBJECT
private slots:
    void empty ()
    {
        QVERIFY ( Background::mask ( {} ).isNull () );
        QVERIFY ( Background::compose ( {}, {} ).isNull () );
        QImage tiny ( 1, 1, QImage::Format_RGB32 );
        tiny.fill ( Qt::black );
        const auto alpha = Background::mask ( tiny );
        QCOMPARE ( alpha.constScanLine ( 0 )[ 0 ], 0 );
        QVERIFY ( Background::compose ( tiny, tiny ).isNull () );
    }
    void solidAndPng ()
    {
        auto source = fixture ();
        source.setDevicePixelRatio ( 2 );
        const auto copy  = source;
        const auto mask  = Background::mask ( source );
        const auto clear = Background::compose ( source, mask );
        QCOMPARE ( mask.format (), QImage::Format_Grayscale8 );
        QCOMPARE ( mask.size (), source.size () );
        QCOMPARE ( clear.devicePixelRatio (), 2. );
        QCOMPARE ( mask.devicePixelRatio (), 1. );
        QCOMPARE ( clear.pixelColor ( 42, 40 ), QColor ( Qt::transparent ) );
        QCOMPARE ( clear.pixelColor ( 226, 211 ), QColor ( Qt::white ) );
        QCOMPARE ( clear.pixelColor ( 276, 70 ), QColor ( "#0c524c" ) );
        QCOMPARE ( clear.pixelColor ( 323, 150 ), QColor ( "#107c73" ) );
        QCOMPARE ( clear.pixelColor ( 276, 218 ), QColor ( "#fdb657" ) );
        const auto white = Background::compose ( source, mask, Qt::white );
        QCOMPARE ( white, source );
        const auto blue = Background::compose ( source, mask, QColor ( "#2074ba" ) );
        QCOMPARE ( blue.pixelColor ( 559, 399 ), QColor ( "#2074ba" ) );
        QCOMPARE ( blue.pixelColor ( 226, 211 ), QColor ( Qt::white ) );
        QCOMPARE ( source, copy );
        QByteArray png;
        QBuffer    buffer ( &png );
        buffer.open ( QIODevice::WriteOnly );
        QVERIFY ( clear.save ( &buffer, "PNG" ) );
        const auto restored = QImage::fromData ( png, "PNG" );
        QCOMPARE ( restored.pixelColor ( 12, 16 ), QColor ( Qt::transparent ) );
        QCOMPARE ( restored.pixelColor ( 276, 218 ), QColor ( "#fdb657" ) );
        save ( source, "solid" );
        save ( clear, "transparent" );
        save ( blue, "blue" );
    }
    void gradientAndEdges ()
    {
        const auto source = fixture ( true, true );
        const auto mask   = Background::mask ( source );
        const auto clear  = Background::compose ( source, mask );
        QCOMPARE ( clear.pixelColor ( 11, 100 ), QColor ( Qt::transparent ) );
        QCOMPARE ( clear.pixelColor ( 525, 380 ), QColor ( Qt::transparent ) );
        QCOMPARE ( clear.pixelColor ( 323, 150 ), QColor ( "#107c73" ) );
        QCOMPARE ( clear.pixelColor ( 226, 211 ), QColor ( Qt::white ) );
        save ( source, "gradient" );
        save ( clear, "gradient-clear" );
        auto     clipped = fixture ();
        QPainter p ( &clipped );
        p.fillRect ( 0, 0, 145, 147, QColor ( "#107c73" ) );
        p.end ();
        const auto alpha = Background::mask ( clipped );
        QCOMPARE ( alpha.constScanLine ( 0 )[ 0 ], 255 );
        QCOMPARE ( alpha.constScanLine ( 0 )[ 380 ], 0 );
    }
    void colorAndTolerance ()
    {
        QImage image ( 120, 60, QImage::Format_RGB32 );
        image.fill ( "#ffffff" );
        QPainter p ( &image );
        p.fillRect ( 0, 5, 65, 50, QColor ( "#20af57" ) );
        p.fillRect ( 60, 5, 30, 50, QColor ( "#35af57" ) );
        p.end ();
        const auto exact = Background::mask ( image, 0, QColor ( "#20af57" ) );
        const auto soft  = Background::mask ( image, 25, QColor ( "#20af57" ) );
        const auto wide  = Background::mask ( image, 80, QColor ( "#20af57" ) );
        QCOMPARE ( exact.constScanLine ( 12 )[ 15 ], 0 );
        QCOMPARE ( exact.constScanLine ( 12 )[ 70 ], 255 );
        QVERIFY ( soft.constScanLine ( 12 )[ 70 ] > 0 && soft.constScanLine ( 12 )[ 70 ] < 255 );
        QCOMPARE ( wide.constScanLine ( 12 )[ 70 ], 0 );
        QCOMPARE ( wide.constScanLine ( 12 )[ 98 ], 255 );
    }
    void paintAndRestore ()
    {
        auto       source    = fixture ();
        auto       alpha     = Background::mask ( source );
        auto       untouched = alpha;
        const auto dirty     = Background::brush ( alpha, { 164, 300 }, { 340, 300 }, 20, false );
        QVERIFY ( dirty.contains ( QPoint ( 340, 300 ) ) );
        QVERIFY ( dirty.contains ( QPoint ( 240, 309 ) ) );
        QVERIFY ( !dirty.contains ( QPoint ( 240, 316 ) ) );
        QCOMPARE ( untouched.constScanLine ( 300 )[ 240 ], 255 );
        QCOMPARE ( alpha.constScanLine ( 300 )[ 240 ], 0 );
        QCOMPARE ( alpha.constScanLine ( 316 )[ 240 ], 255 );
        save ( Background::compose ( source, alpha ), "erase" );
        Background::brush ( alpha, { 247, 300 }, { 247, 300 }, 28, true );
        QCOMPARE ( alpha.constScanLine ( 300 )[ 247 ], 255 );
        QCOMPARE ( alpha.constScanLine ( 300 )[ 218 ], 0 );
        const auto repaired = Background::compose ( source, alpha );
        QCOMPARE ( repaired.pixelColor ( 247, 300 ), source.pixelColor ( 247, 300 ) );
        save ( repaired, "restore" );
        const auto edge = Background::brush ( alpha, { -12, 0 }, { 3, 6 }, 16, true );
        QVERIFY ( alpha.rect ().contains ( edge ) );
        QVERIFY ( !edge.isEmpty () );
    }
    void antialias ()
    {
        QImage source ( 64, 64, QImage::Format_RGB32 );
        source.fill ( Qt::white );
        QPainter painter ( &source );
        painter.fillRect ( 16, 16, 32, 32, QColor ( 255, 128, 128 ) );
        painter.fillRect ( 17, 17, 30, 30, Qt::red );
        painter.end ();
        auto       mask = Background::mask ( source );
        const auto cut  = Background::compose ( source, mask );
        const auto edge = cut.pixelColor ( 16, 30 );
        QCOMPARE ( edge.red (), 255 );
        QCOMPARE ( edge.green (), 0 );
        QCOMPARE ( edge.blue (), 0 );
        QVERIFY ( qAbs ( edge.alpha () - 127 ) <= 1 );
        const auto black = Background::compose ( source, mask, Qt::black );
        QCOMPARE ( black.pixelColor ( 16, 30 ).green (), 0 );
        Background::brush ( mask, { 16, 30 }, { 16, 30 }, 6, true );
        QCOMPARE ( Background::compose ( source, mask ).pixelColor ( 16, 30 ), source.pixelColor ( 16, 30 ) );
    }
    void alpha ()
    {
        QImage image ( 64, 64, QImage::Format_ARGB32 );
        image.fill ( Qt::transparent );
        image.setPixelColor ( 30, 32, QColor ( 37, 85, 124, 177 ) );
        const auto mask   = Background::mask ( image );
        const auto result = Background::compose ( image, mask );
        QCOMPARE ( result.pixelColor ( 30, 32 ), image.pixelColor ( 30, 32 ) );
        QCOMPARE ( result.pixelColor ( 0, 0 ), QColor ( Qt::transparent ) );
        const auto blue = Background::compose ( image, mask, Qt::blue );
        QCOMPARE ( blue.pixelColor ( 30, 32 ).alpha (), 255 );
        QCOMPARE ( blue.pixelColor ( 0, 0 ), QColor ( Qt::blue ) );
    }
    void large ()
    {
        auto image = fixture ( true, true ).scaled ( 3840, 2160, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
        QElapsedTimer clock;
        clock.start ();
        const auto mask     = Background::mask ( image );
        const auto maskTime = clock.restart ();
        const auto result   = Background::compose ( image, mask );
        qInfo () << "3840x2160 gradient, mask" << maskTime << "ms, compose" << clock.elapsed () << "ms";
        QCOMPARE ( result.pixelColor ( 0, 0 ), QColor ( Qt::transparent ) );
        QCOMPARE ( result.pixelColor ( 1920, 1080 ), QColor ( "#fdb657" ) );
    }
};

QTEST_GUILESS_MAIN ( BackgroundTests )
#include "background_tests.moc"
