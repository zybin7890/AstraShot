// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "cursorlayer.h"

#include <cstring>
#include <QPainter>
#include <QScopeGuard>
#include <QtCore/qt_windows.h>
#include <QTest>

namespace
{
// Create private test handles. No global cursor or pointer position is changed.
HCURSOR colorCursor ()
{
    BITMAPINFO surface{};
    surface.bmiHeader.biSize     = sizeof ( BITMAPINFOHEADER );
    surface.bmiHeader.biWidth    = 16;
    surface.bmiHeader.biHeight   = -16;
    surface.bmiHeader.biPlanes   = 1;
    surface.bmiHeader.biBitCount = 32;
    void*      pixels            = nullptr;
    const auto color             = CreateDIBSection ( nullptr, &surface, DIB_RGB_COLORS, &pixels, nullptr, 0 );
    if ( !color )
        return nullptr;
    const auto clearColor = qScopeGuard (
        [ color ]
        {
            DeleteObject ( color );
        }
    );
    std::memset ( pixels, 0, 16 * 16 * 4 );
    auto image          = static_cast<QRgb*> ( pixels );
    image[ 9 * 16 + 5 ] = qRgb ( 251, 10, 88 );
    // CreateIconIndirect expects straight alpha in the DIB.
    image[ 9 * 16 + 6 ] = qRgba ( 230, 114, 40, 128 );
    const auto mask     = CreateBitmap ( 16, 16, 1, 1, QByteArray ( 32, char ( 255 ) ).constData () );
    if ( !mask )
        return nullptr;
    const auto release = qScopeGuard (
        [ mask ]
        {
            DeleteObject ( mask );
        }
    );
    ICONINFO info{ FALSE, 5, 9, mask, color };
    return CreateIconIndirect ( &info );
}
} // namespace

class CursorLayerTests final : public QObject
{
    Q_OBJECT
private slots:
    void hotspot ()
    {
        const auto cursor = colorCursor ();
        QVERIFY ( cursor );
        const auto release = qScopeGuard (
            [ cursor ]
            {
                DestroyCursor ( cursor );
            }
        );
        QImage frame ( 164, 160, QImage::Format_RGB32 );
        frame.fill ( qRgb ( 40, 80, 130 ) );
        frame.setDevicePixelRatio ( 1.5 );
        const auto old   = frame.copy ();
        auto       layer = CursorLayer::render ( quintptr ( cursor ), { 108, 123 }, frame );
        QCOMPARE ( layer.position, QPoint ( 103, 114 ) );
        QCOMPARE ( layer.image.size (), QSize ( 16, 16 ) );
        QCOMPARE ( layer.image.devicePixelRatio (), 1. );
        QCOMPARE ( layer.image.pixel ( 5, 9 ), qRgb ( 251, 10, 88 ) );
        QCOMPARE ( layer.image.pixel ( 3, 4 ), QRgb ( 0 ) );
        auto drawn = frame.copy ();
        drawn.setDevicePixelRatio ( 1 );
        QPainter paint ( &drawn );
        paint.drawImage ( layer.position, layer.image );
        paint.end ();
        QCOMPARE ( drawn.pixel ( 108, 123 ), qRgb ( 251, 10, 88 ) );
        QCOMPARE ( drawn.pixel ( 105, 116 ), frame.pixel ( 105, 116 ) );
        const auto blend = drawn.pixelColor ( 109, 123 );
        qInfo () << "Native shadow against captured pixels" << blend.red () << blend.green () << blend.blue ();
        QVERIFY (
            qAbs ( blend.red () - 135 ) <= 1 && qAbs ( blend.green () - 97 ) <= 1 && qAbs ( blend.blue () - 85 ) <= 1
        );
        QCOMPARE ( frame, old );
        auto edge = CursorLayer::render ( quintptr ( cursor ), {}, frame );
        QCOMPARE ( edge.position, QPoint () );
        QCOMPARE ( edge.image.size (), QSize ( 11, 7 ) );
        QCOMPARE ( edge.image.pixel ( 0, 0 ), qRgb ( 251, 10, 88 ) );
        edge = CursorLayer::render ( quintptr ( cursor ), { 163, 159 }, frame );
        QCOMPARE ( edge.position, QPoint ( 158, 150 ) );
        QCOMPARE ( edge.image.size (), QSize ( 6, 10 ) );
        QCOMPARE ( edge.image.pixel ( 5, 9 ), qRgb ( 251, 10, 88 ) );
        QVERIFY ( CursorLayer::render ( quintptr ( cursor ), { -40, 2 }, frame ).image.isNull () );
        QVERIFY ( CursorLayer::capture ( nullptr, frame ).image.isNull () );
    }
    void monochrome ()
    {
        QByteArray bits ( 64, 0 );
        std::memset ( bits.data (), 255, 32 );
        bits[ 32 ]      = char ( 0x80 );
        const auto mask = CreateBitmap ( 16, 32, 1, 1, bits.constData () );
        QVERIFY ( mask );
        const auto clear = qScopeGuard (
            [ mask ]
            {
                DeleteObject ( mask );
            }
        );
        ICONINFO   info{ FALSE, 0, 0, mask, nullptr };
        const auto cursor = CreateIconIndirect ( &info );
        QVERIFY ( cursor );
        const auto release = qScopeGuard (
            [ cursor ]
            {
                DestroyCursor ( cursor );
            }
        );
        QImage frame ( 128, 128, QImage::Format_RGB32 );
        frame.fill ( qRgb ( 20, 55, 100 ) );
        const auto layer = CursorLayer::render ( quintptr ( cursor ), { 50, 60 }, frame );
        QCOMPARE ( layer.image.size (), QSize ( 16, 16 ) );
        QCOMPARE ( layer.image.pixel ( 0, 0 ), qRgb ( 235, 200, 155 ) );
        QCOMPARE ( layer.image.pixel ( 1, 0 ), QRgb ( 0 ) );
    }
    void systemShape ()
    {
        const auto cursor = LoadCursorW ( nullptr, IDC_ARROW );
        QVERIFY ( cursor );
        QImage frame ( 128, 128, QImage::Format_RGB32 );
        frame.fill ( qRgb ( 79, 132, 149 ) );
        const auto layer = CursorLayer::render ( quintptr ( cursor ), { 30, 30 }, frame );
        QVERIFY ( !layer.image.isNull () );
        int opaque = 0;
        for ( int y = 0; y < layer.image.height (); ++y )
            for ( int x = 0; x < layer.image.width (); ++x )
                opaque += qAlpha ( layer.image.pixel ( x, y ) ) != 0;
        QVERIFY ( opaque > 0 && opaque < layer.image.width () * layer.image.height () );
        const auto before = GetGuiResources ( GetCurrentProcess (), GR_GDIOBJECTS );
        for ( int i = 0; i < 100; ++i )
            QCOMPARE ( CursorLayer::render ( quintptr ( cursor ), { 30, 30 }, frame ).image, layer.image );
        QCOMPARE ( GetGuiResources ( GetCurrentProcess (), GR_GDIOBJECTS ), before );
    }
};
QTEST_GUILESS_MAIN ( CursorLayerTests )
#include "cursorlayer_tests.moc"
