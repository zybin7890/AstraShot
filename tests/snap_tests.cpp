#include "canvas.h"
#include "snap.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEnterEvent>
#include <QFontDatabase>
#include <QLinearGradient>
#include <QPaintEvent>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest>

namespace
{
const QRect windowBox ( 98, 72, 780, 502 ), panelBox ( 326, 177, 499, 313 ), buttonBox ( 598, 387, 178, 54 );
QImage      board ()
{
    QImage          im ( 1024, 640, QImage::Format_ARGB32_Premultiplied );
    QPainter        p ( &im );
    QLinearGradient wall ( 0, 0, 1024, 640 );
    wall.setColorAt ( 0, QColor ( "#1c344e" ) );
    wall.setColorAt ( 1, QColor ( "#6ca7af" ) );
    p.fillRect ( im.rect (), wall );
    p.setPen ( Qt::NoPen );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setBrush ( QColor ( 12, 39, 52, 61 ) );
    p.drawRoundedRect ( windowBox.translated ( 0, 9 ), 18, 18 );
    p.setBrush ( QColor ( "#edf2f4" ) );
    p.drawRoundedRect ( windowBox, 16, 16 );
    p.fillRect ( 98, 133, 780, 1, QColor ( "#cddbe1" ) );
    p.setBrush ( QColor ( "#177c77" ) );
    p.drawRoundedRect ( 126, 90, 26, 26, 8, 8 );
    auto type = [ &p ] ( int x, int y, QString text, int height, QColor color, bool bold = false )
    {
        auto f = qApp->font ();
        f.setPixelSize ( height );
        f.setBold ( bold );
        p.setFont ( f );
        p.setPen ( color );
        p.drawText ( x, y, text );
        p.setPen ( Qt::NoPen );
    };
    type ( 162, 111, "海岸手记", 19, "#1c394b", true );
    for ( int i = 0; i < 3; ++i )
    {
        p.setBrush ( QColor ( "#91aab3" ) );
        p.drawEllipse ( 783 + 23 * i, 99, 9, 9 );
    }
    p.setBrush ( QColor ( "#cee7e6" ) );
    p.drawRoundedRect ( 120, 177, 169, 46, 10, 10 );
    type ( 138, 207, "路线总览", 16, "#006658", true );
    type ( 138, 262, "沿途站点", 16, "#557080" );
    type ( 138, 314, "共享清单", 16, "#557080" );
    type ( 138, 366, "离线笔记", 16, "#557080" );
    p.setBrush ( QColor ( "#ffffff" ) );
    p.drawRoundedRect ( panelBox, 14, 14 );
    type ( 365, 229, "第 03 天    /    远足", 15, "#007872", true );
    type ( 365, 282, "北岸灯塔步道", 31, "#112e44", true );
    type ( 365, 323, "沿海崖向东，在日落前抵达灯塔。", 16, "#496374" );
    type ( 365, 417, "12.8 km    ·    3 小时", 16, "#29485b", true );
    p.setBrush ( QColor ( "#057c72" ) );
    p.drawRoundedRect ( buttonBox, 11, 11 );
    type ( 650, 421, "查看详情", 18, Qt::white, true );
    type ( 326, 538, "已保存至离线地图", 14, "#56737e" );
    return im;
}
void mouse (
    Canvas&               c,
    QPointF               pos,
    QEvent::Type          type     = QEvent::MouseMove,
    Qt::KeyboardModifiers keys     = {},
    bool                  dragging = false
)
{
    auto        button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent e (
        type,
        pos,
        c.mapToGlobal ( pos ),
        button,
        dragging || type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
        keys
    );
    qApp->sendEvent ( &c, &e );
}
void capture ( Canvas& c, QString name )
{
    auto root = qEnvironmentVariable ( "ASTRASHOT_SNAP_SHOTS" );
    if ( root.isEmpty () )
        return;
    if ( !c.preselection ().isEmpty () && name != "motion-start" )
        QTest::qWait ( 90 );
    qApp->processEvents ();
    QImage image ( c.size (), QImage::Format_ARGB32_Premultiplied );
    c.render ( &image );
    QVERIFY ( image.save ( QDir ( root ).filePath ( name + ".png" ) ) );
}
} // namespace
class Snaps final : public QObject
{
    Q_OBJECT
private slots:
    void recallGeometry ()
    {
        const auto im = board ();
        Canvas     first ( im, true );
        first.resize ( im.size () );
        first.show ();
        qApp->processEvents ();
        QTest::keyClick ( &first, Qt::Key_Tab, Qt::ControlModifier );
        QTest::keyClick ( &first, Qt::Key_Tab, Qt::ControlModifier );
        for ( auto p : QList<QPoint>{ { 160, 115 }, { 850, 115 }, { 160, 515 } } )
            QTest::mouseClick ( &first, Qt::LeftButton, {}, p );
        QTest::keyClick ( &first, Qt::Key_Return );
        auto cut = first.cropRecord ();
        QCOMPARE ( cut.rect, QRect ( 160, 115, 690, 400 ) );
        QVERIFY ( !cut.contour.isEmpty () );
        const CropRecord rounded{ im.size (), QRect ( 180, 140, 630, 355 ), {}, 45 };
        auto             wrong = rounded;
        wrong.sourceSize /= 2;
        auto fresh = im;
        fresh.fill ( QColor ( "#f2ad3d" ) );
        Canvas second ( fresh, false, { cut, wrong, rounded } );
        second.resize ( im.size () );
        second.show ();
        qApp->processEvents ();
        QTest::keyClick ( &second, Qt::Key_R );
        QCOMPARE ( second.area (), cut.rect );
        QCOMPARE ( second.result ().pixel ( 56, 40 ), fresh.pixel ( 216, 155 ) );
        QCOMPARE ( second.result ().pixel ( 640, 315 ), 0u );
        QTest::keyClick ( &second, Qt::Key_R );
        QCOMPARE ( second.area (), rounded.rect );
        QCOMPARE ( second.cropRecord ().radius, 45 );
        QCOMPARE ( second.result ().pixel ( 0, 0 ), 0u );
        QTest::keyClick ( &second, Qt::Key_R, Qt::ShiftModifier );
        QCOMPARE ( second.area (), cut.rect );
        QCOMPARE ( second.cropRecord ().radius, 0 );
        QCOMPARE ( second.result ().pixel ( 640, 315 ), 0u );
    }
    void roundedRegion ()
    {
        auto im = board ();
        im.setText ( "Description", "full source description" );
        Canvas c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        mouse ( c, { 99, 73 }, QEvent::MouseButtonPress );
        mouse ( c, { 876, 572 }, QEvent::MouseButtonRelease );
        QPushButton* round = nullptr;
        for ( auto b : c.findChildren<QPushButton*> () )
            if ( b->accessibleName () == "截图圆角" )
                round = b;
        QVERIFY ( round && round->isVisible () );
        QTest::mouseClick ( round, Qt::LeftButton );
        auto radius = c.findChild<QSpinBox*> ( "cropRadius" );
        QVERIFY ( radius && radius->isVisible () );
        radius->setValue ( 32 );
        capture ( c, "rounded" );
        const auto out = c.result ();
        QCOMPARE ( out.size (), c.area ().size () );
        QCOMPARE ( out.pixel ( 0, 0 ), 0u );
        QCOMPARE ( out.pixel ( out.width () - 1, 0 ), 0u );
        QCOMPARE ( out.pixel ( 30, 100 ), im.pixel ( 129, 173 ) );
        QVERIFY ( out.text ( "Description" ).isEmpty () );
        QTemporaryDir tmp;
        QString       error;
        auto          jpg = tmp.filePath ( "rounded.jpg" );
        QVERIFY2 ( writePicture ( out, jpg, error ), qPrintable ( error ) );
        const QImage flat ( jpg );
        QVERIFY ( flat.pixelColor ( 0, 0 ).red () > 235 );
        QTest::mouseClick ( round, Qt::LeftButton );
        QVERIFY ( !radius->isVisible () );
        QCOMPARE ( c.result (), out );
        QTest::keyClick ( &c, Qt::Key_A, Qt::ControlModifier );
        QCOMPARE ( c.result (), im );
    }
    void outsidePixelsNeverEnterEffect ()
    {
        QImage a ( 170, 100, QImage::Format_RGB32 );
        a.fill ( Qt::white );
        QImage   b = a;
        QRect    hole ( 50, 25, 70, 50 );
        QPainter p ( &b );
        p.fillRect ( hole, QColor ( "#0000ff" ) );
        p.end ();
        QPainterPath path;
        path.addRect ( QRectF ( a.rect () ) );
        path.addRect ( QRectF ( hole ) );
        for ( auto tool : { Tool::Blur, Tool::Mosaic } )
        {
            Mark mark;
            mark.tool       = tool;
            mark.start      = { 32, 19 };
            mark.end        = { 139, 83 };
            mark.mosaicSize = 18;
            const auto out  = renderArea ( a, a.rect (), { mark }, path );
            QCOMPARE ( out, renderArea ( b, b.rect (), { mark }, path ) );
            QCOMPARE ( out.pixel ( 79, 53 ), 0u );
        }
    }
    void multiPreview ()
    {
        auto   im = board ();
        Canvas c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        // v2 hides modeBar in default Rect mode before selection for zero visual clutter.
        QTest::keyClick ( &c, Qt::Key_Tab, Qt::ControlModifier );
        qApp->processEvents ();
        auto multi = c.findChild<QPushButton*> ( "cropMode3" );
        QVERIFY ( multi && multi->isVisible () );
        QTest::mouseClick ( multi, Qt::LeftButton );
        mouse ( c, { 427, 278 } );
        QTRY_COMPARE ( c.preselection (), panelBox );
        QTest::mouseClick ( &c, Qt::LeftButton, {}, { 427, 278 } );
        mouse ( c, { 120, 177 }, QEvent::MouseButtonPress );
        mouse ( c, { 288, 406 }, QEvent::MouseButtonRelease );
        QEvent leave ( QEvent::Leave );
        qApp->sendEvent ( &c, &leave );
        capture ( c, "two-regions" );
        auto done = c.findChild<QPushButton*> ( "finishCrop" );
        QVERIFY ( done && done->isEnabled () && done->isVisible () );
        QTest::mouseClick ( done, Qt::LeftButton );
        QCOMPARE ( c.result ().pixel ( 185, 34 ), 0u );
        QCOMPARE ( c.result ().pixel ( 257, 120 ), im.pixel ( 377, 297 ) );
        capture ( c, "two-ready" );
    }
    void polygonSelection ()
    {
        const auto im = board ();
        Canvas     c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        QSignalSpy spy ( &c, &Canvas::requested );
        QTest::keyClick ( &c, Qt::Key_Tab, Qt::ControlModifier );
        QTest::keyClick ( &c, Qt::Key_Tab, Qt::ControlModifier );
        for ( const auto pos : QList<QPoint>{ { 160, 115 }, { 850, 115 }, { 940, 510 } } )
            QTest::mouseClick ( &c, Qt::LeftButton, {}, pos );
        QTest::keyClick ( &c, Qt::Key_Backspace );
        QTest::mouseClick ( &c, Qt::LeftButton, {}, { 160, 515 } );
        QVERIFY ( c.result ().isNull () );
        QTest::keyClick ( &c, Qt::Key_Return );
        QCOMPARE ( spy.size (), 0 );
        QCOMPARE ( c.area (), QRect ( 160, 115, 690, 400 ) );
        auto out = c.result ();
        QCOMPARE ( out.pixel ( 75, 40 ), im.pixel ( 235, 155 ) );
        QCOMPARE ( out.pixel ( 630, 330 ), 0u );
        QTest::keyClick ( &c, Qt::Key_Right );
        QCOMPARE ( c.area ().x (), 161 );
        QCOMPARE ( c.result ().pixel ( 75, 40 ), im.pixel ( 236, 155 ) );
        QCOMPARE ( c.result ().pixel ( 630, 330 ), 0u );
        QTest::keyClick ( &c, Qt::Key_Right, Qt::ControlModifier );
        QCOMPARE ( c.area ().width (), 691 );
        QCOMPARE ( c.result ().pixel ( 630, 330 ), 0u );
        QTest::keyClick ( &c, Qt::Key_G );
        QTest::keyClick ( &c, Qt::Key_L );
        QCOMPARE ( spy.size (), 0 );
        QTest::keyClick ( &c, Qt::Key_T, Qt::ControlModifier );
        QCOMPARE ( spy.takeFirst ().first ().value<Output> (), Output::Pin );
        QTest::keyClick ( &c, Qt::Key_A, Qt::ControlModifier );
        QCOMPARE ( c.result (), im );
    }
    void freehandAtHalfScale ()
    {
        const auto im = board ();
        Canvas     c ( im );
        c.resize ( im.size () / 2 );
        c.onSelect = Output::Copy;
        c.show ();
        qApp->processEvents ();
        QSignalSpy spy ( &c, &Canvas::requested );
        QTest::keyClick ( &c, Qt::Key_Tab, Qt::ControlModifier );
        mouse ( c, { 80, 80 }, QEvent::MouseButtonPress );
        mouse ( c, { 230, 90 }, QEvent::MouseMove, {}, true );
        mouse ( c, { 260, 190 }, QEvent::MouseMove, {}, true );
        mouse ( c, { 100, 250 }, QEvent::MouseMove, {}, true );
        mouse ( c, { 80, 80 }, QEvent::MouseButtonRelease );
        QCOMPARE ( spy.count (), 1 );
        QCOMPARE ( spy.takeFirst ().first ().value<Output> (), Output::Copy );
        QCOMPARE ( c.area (), QRect ( 160, 160, 360, 340 ) );
        QCOMPARE ( c.result ().pixel ( 145, 150 ), im.pixel ( 305, 310 ) );
        QCOMPARE ( c.result ().pixel ( 334, 303 ), 0u );
        QTest::mouseClick ( &c, Qt::RightButton, {}, { 100, 100 } );
        QVERIFY ( c.result ().isNull () );
        mouse ( c, { 80, 80 }, QEvent::MouseButtonPress );
        mouse ( c, { 200, 220 }, QEvent::MouseButtonRelease );
        QCOMPARE ( spy.size (), 0 );
        QVERIFY ( c.result ().isNull () );
    }
    void lassoEdges ()
    {
        auto   im = board ();
        Canvas c ( im );
        c.resize ( im.size () / 2 );
        c.show ();
        qApp->processEvents ();
        QTest::keyClick ( &c, Qt::Key_Tab, Qt::ControlModifier );
        const int x = c.width () - 1;
        const int y = c.height () - 1;
        mouse ( c, QPoint ( 0, 0 ), QEvent::MouseButtonPress );
        mouse ( c, QPoint ( x, 0 ), QEvent::MouseMove, {}, true );
        mouse ( c, QPoint ( x, y ), QEvent::MouseMove, {}, true );
        mouse ( c, QPoint ( 0, y ), QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), im.rect () );
        QCOMPARE ( c.result (), im );
        QTest::mouseClick ( &c, Qt::RightButton, {}, { 100, 100 } );
        mouse ( c, { 35, 45 }, QEvent::MouseButtonPress );
        mouse ( c, { 50, 200 }, QEvent::MouseMove, {}, true );
        QTest::keyClick ( &c, Qt::Key_Escape );
        mouse ( c, { 260, 170 }, QEvent::MouseButtonRelease );
        QVERIFY ( c.result ().isNull () );
        QVERIFY ( c.isVisible () );
    }
    void multiRegion ()
    {
        const auto im = board ();
        Canvas     c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        QTest::keyClick ( &c, Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier );
        mouse ( c, { 427, 278 } );
        QTRY_COMPARE ( c.preselection (), panelBox );
        QTest::mouseClick ( &c, Qt::LeftButton, {}, { 427, 278 } );
        auto drag = [ &c ] ( QPoint a, QPoint b, Qt::KeyboardModifiers keys = {} )
        {
            mouse ( c, a, QEvent::MouseButtonPress, keys );
            mouse ( c, b, QEvent::MouseMove, keys, true );
            mouse ( c, b, QEvent::MouseButtonRelease, keys );
        };
        drag ( { 289, 223 }, { 120, 177 } );
        drag ( { 380, 218 }, { 530, 265 }, Qt::AltModifier );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QTest::keyClick ( &c, Qt::Key_Y, Qt::ControlModifier );
        mouse ( c, { 707, 417 } );
        capture ( c, "multi-select" );
        QTest::keyClick ( &c, Qt::Key_Return );
        QCOMPARE ( c.area (), QRect ( 120, 177, 705, 313 ) );
        auto out = c.result ();
        QCOMPARE ( out.pixel ( 35, 22 ), im.pixel ( 155, 199 ) );
        QCOMPARE ( out.pixel ( 270, 70 ), 0u );
        QCOMPARE ( out.pixel ( 194, 24 ), 0u );
        QCOMPARE ( out.pixel ( 248, 107 ), im.pixel ( 368, 284 ) );
        QCOMPARE ( out.pixel ( 704, 312 ), im.pixel ( 824, 489 ) );
        c.setTool ( Tool::Line );
        drag ( { 160, 202 }, { 620, 202 } );
        out = c.result ();
        QCOMPARE ( out.pixel ( 190, 25 ), 0u );
        QVERIFY ( out.pixel ( 85, 25 ) != im.pixel ( 205, 202 ) );
        QTemporaryDir dir;
        QString       err;
        const auto    file = dir.filePath ( "多区域.png" );
        QVERIFY2 ( writePicture ( out, file, err ), qPrintable ( err ) );
        const QImage saved ( file );
        QCOMPARE ( saved.pixel ( 194, 24 ), 0u );
        QCOMPARE ( saved.pixel ( 270, 70 ), 0u );
        capture ( c, "multi-result" );
    }
    void nested ()
    {
        const auto index = SnapIndex::build ( board () );
        qInfo () << index.size () << index.at ( { 685, 412 } ) << index.at ( { 427, 278 } )
                 << index.at ( { 245, 465 } );
        QCOMPARE ( index.at ( { 685, 412 } ), QList<QRect> ( { buttonBox, panelBox, windowBox } ) );
        QCOMPARE ( index.at ( { 427, 278 } ), QList<QRect> ( { panelBox, windowBox } ) );
        QCOMPARE ( index.at ( { 245, 465 } ), QList<QRect> ( { windowBox } ) );
        QVERIFY ( index.at ( { 11, 22 } ).isEmpty () );
        // Headings, two adjacent lines of text and button glyphs must not
        // introduce intermediate surfaces anywhere inside the card.
        for ( int y = 190; y < 480; y += 5 )
            for ( int x = 340; x < 810; x += 5 )
            {
                QPoint pt ( x, y );
                QCOMPARE ( index.at ( pt ).first (), buttonBox.contains ( pt ) ? buttonBox : panelBox );
            }
    }
    void independentSurfaces ()
    {
        QImage dark ( 1180, 760, QImage::Format_RGB32 );
        dark.fill ( QColor ( "#11151a" ) );
        QPainter    p ( &dark );
        const QRect window ( 37, 48, 570, 330 ), panel ( 101, 159, 442, 164 );
        const QRect second ( 700, 142, 360, 474 ), flush ( 0, 560, 384, 116 );
        p.fillRect ( window, QColor ( "#252c37" ) );
        p.fillRect ( panel, QColor ( "#333f52" ) );
        p.fillRect ( second, QColor ( "#c5dada" ) );
        p.fillRect ( flush, QColor ( "#247974" ) );
        p.setPen ( Qt::white );
        p.drawText ( 135, 230, "North Bay    21:06" );
        p.end ();
        const auto index = SnapIndex::build ( dark );
        QCOMPARE ( index.at ( { 170, 220 } ), QList<QRect> ( { panel, window } ) );
        QCOMPARE ( index.at ( { 728, 455 } ), QList<QRect> ( { second } ) );
        QCOMPARE ( index.at ( { 12, 607 } ), QList<QRect> ( { flush } ) );
        QVERIFY ( index.at ( { 635, 318 } ).isEmpty () );
        QImage outlined ( 768, 480, QImage::Format_RGBA8888 );
        outlined.fill ( Qt::white );
        QRect    rim ( 69, 58, 464, 288 );
        QPainter edge ( &outlined );
        edge.fillRect ( rim, QColor ( "#677587" ) );
        edge.fillRect ( rim.adjusted ( 1, 1, -1, -1 ), Qt::white );
        edge.end ();
        QCOMPARE ( SnapIndex::build ( outlined ).at ( { 218, 216 } ), QList<QRect> ( { rim } ) );
    }
    void noTargets ()
    {
        QImage flat ( 820, 520, QImage::Format_RGB32 );
        flat.fill ( QColor ( "#f4f5f6" ) );
        QCOMPARE ( SnapIndex::build ( flat ).size (), 0 );
        QPainter p ( &flat );
        p.setPen ( QColor ( "#1e3648" ) );
        for ( int i = 0; i < 18; ++i )
            p.drawText ( 51, 42 + i * 25, "North Bay  |  A coastal walk by the water.  1  2  3  4  5" );
        p.end ();
        QCOMPARE ( SnapIndex::build ( flat ).size (), 0 );
        QRandomGenerator random ( 43018 );
        for ( int y = 0; y < flat.height (); ++y )
        {
            auto row = reinterpret_cast<QRgb*> ( flat.scanLine ( y ) );
            for ( int x = 0; x < flat.width (); ++x )
                row[ x ] = random.generate () | 0xff000000u;
        }
        QCOMPARE ( SnapIndex::build ( flat ).size (), 0 );
        flat.fill ( Qt::black );
        QPainter lines ( &flat );
        for ( int i = 0; i < 14; ++i )
            lines.fillRect ( 77, 53 + i * 29, 610, 1, Qt::white );
        lines.end ();
        QCOMPARE ( SnapIndex::build ( flat ).size (), 0 );
    }
    void boundaryHit ()
    {
        const auto im = board ();
        Canvas     c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        mouse ( c, panelBox.center () );
        QTRY_COMPARE ( c.preselection (), panelBox );
        // Move back and forth across a one-pixel boundary faster than a
        // frame. Neither delayed painting nor hysteresis may affect a click.
        const QPoint edge ( buttonBox.left (), buttonBox.center ().y () );
        for ( int i = 0; i < 16; ++i )
        {
            mouse ( c, edge - QPoint ( 1, 0 ) );
            QCOMPARE ( c.preselection (), panelBox );
            mouse ( c, edge );
            QCOMPARE ( c.preselection (), buttonBox );
        }
        mouse ( c, edge, QEvent::MouseButtonPress );
        mouse ( c, edge, QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), buttonBox );
        QCOMPARE ( c.result (), im.copy ( buttonBox ) );
    }
    void hoverTransition ()
    {
        const auto im = board ();
        Canvas     c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        mouse ( c, panelBox.center () );
        QTRY_COMPARE ( c.preselection (), panelBox );
        QImage       frame ( im.size (), QImage::Format_ARGB32_Premultiplied );
        const QPoint probe ( buttonBox.left () - 5, buttonBox.center ().y () );
        auto         shaded = [ & ]
        {
            c.render ( &frame );
            return frame.pixel ( probe ) != im.pixel ( probe );
        };
        QTRY_VERIFY ( !shaded () );
        mouse ( c, buttonBox.center () );
        QCOMPARE ( c.preselection (), buttonBox );
        QVERIFY ( !shaded () );
        capture ( c, "motion-start" );
        QTRY_VERIFY_WITH_TIMEOUT ( shaded (), 500 );
        capture ( c, "motion-finish" );
        QVERIFY ( c.area ().isEmpty () );
        mouse ( c, panelBox.center () );
        QCOMPARE ( c.preselection (), panelBox );
        mouse ( c, panelBox.center (), QEvent::MouseButtonDblClick );
        QCOMPARE ( c.area (), panelBox );
        QCOMPARE ( c.result (), im.copy ( panelBox ) );
    }
    void visibleWindowChain ()
    {
        const auto      im = board ();
        const QPoint    origin ( -1920, -140 );
        const auto      desktop = im.rect ().translated ( origin );
        const auto      client  = windowBox.adjusted ( 4, 48, -4, -4 );
        const QPoint    pt      = buttonBox.center ();
        WindowSnapEntry front;
        front.frameRect  = windowBox.translated ( origin );
        front.clientRect = client.translated ( origin );
        front.children   = {
            panelBox.translated ( origin ),
            buttonBox.translated ( origin ),
            QRect ( 650, 376, 54, 58 ).translated ( origin )
        };
        WindowSnapEntry behind;
        behind.frameRect = QRect ( pt - QPoint ( 10, 10 ), QSize ( 20, 20 ) ).translated ( origin );
        PlatformSnapSnapshot snapshot ( desktop, { front, behind }, { desktop } );
        QCOMPARE ( snapshot.windowChainAt ( pt ), QList<QRect> ( { buttonBox, panelBox, client, windowBox } ) );
        QCOMPARE (
            snapshot.hierarchyAt ( pt, SnapDetectionMode::Elements, 3 ).first ().rect,
            buttonBox.adjusted ( -3, -3, 3, 3 )
        );
        QVERIFY ( snapshot.hierarchyAt ( pt, SnapDetectionMode::Pixels ).isEmpty () );

        // The pixel detector supplies both intermediate contours when the
        // application exposes only a top-level HWND and its client area.
        front.children.clear ();
        Canvas c ( im );
        c.resize ( im.size () );
        c.setPlatformSnap ( { desktop, { front, behind }, { desktop } } );
        c.show ();
        qApp->processEvents ();
        mouse ( c, pt );
        QTRY_COMPARE ( c.preselection (), buttonBox );
        for ( const auto& level : { panelBox, client, windowBox, im.rect () } )
        {
            QWheelEvent e ( pt, pt, {}, { 0, 120 }, Qt::NoButton, {}, Qt::NoScrollPhase, false );
            qApp->sendEvent ( &c, &e );
            QCOMPARE ( c.preselection (), level );
        }
        QTest::keyClick ( &c, Qt::Key_Tab );
        QCOMPARE ( c.preselection (), client );
        QTest::keyClick ( &c, Qt::Key_Tab );
        QCOMPARE ( c.preselection (), buttonBox );
    }
    void controlBeforeProvider ()
    {
        QImage im ( 800, 600, QImage::Format_ARGB32_Premultiplied );
        im.fill ( Qt::white );
        const QRect icon ( 237, 150, 44, 27 ), button ( 156, 144, 125, 42 ), edit ( 281, 144, 184, 42 );
        QPainter    painter ( &im );
        painter.fillRect ( icon, Qt::blue );
        painter.end ();
        Canvas c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        const QPoint edge ( 280, 165 );
        mouse ( c, edge );
        QTRY_COMPARE ( c.preselection (), icon );

        WindowSnapEntry window;
        window.frameRect = window.clientRect = QRect ( 100, 100, 520, 320 );
        window.children                      = { button, edit };
        window.childRoles                    = { { button, "按钮" }, { edit, "输入框" } };
        c.setPlatformSnap ( { im.rect (), { window }, { im.rect () } } );
        QCOMPARE ( c.preselection (), button );
        mouse ( c, edge + QPoint ( 1, 0 ) );
        QCOMPARE ( c.preselection (), edit );
        mouse ( c, edge );
        auto wheel = [ & ] ( int step )
        {
            QWheelEvent e ( edge, edge, {}, { 0, step }, Qt::NoButton, {}, Qt::NoScrollPhase, false );
            qApp->sendEvent ( &c, &e );
        };
        wheel ( -120 );
        QCOMPARE ( c.preselection (), icon );
        wheel ( 120 );
        QCOMPARE ( c.preselection (), button );
        QTest::keyClick ( &c, Qt::Key_Tab );
        QTest::keyClick ( &c, Qt::Key_Tab );
        QCOMPARE ( c.preselection (), icon );
        QTest::keyClick ( &c, Qt::Key_Tab );
        mouse ( c, edge, QEvent::MouseButtonPress );
        mouse ( c, edge, QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), button );
        QCOMPARE ( c.result (), im.copy ( button ) );
    }
    void gestures ()
    {
        auto   im = board ();
        Canvas c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        mouse ( c, { 427, 278 } );
        QTRY_COMPARE ( c.preselection (), panelBox );
        QVERIFY ( c.area ().isEmpty () );
        QVERIFY ( c.result ().isNull () );
        capture ( c, "after-panel" );
        mouse ( c, { 685, 412 } );
        QCOMPARE ( c.preselection (), buttonBox );
        capture ( c, "after-button" );
        auto wheel = [ & ] ( int step, Qt::KeyboardModifiers keys = {} )
        {
            QWheelEvent e ( { 685, 412 }, { 685, 412 }, {}, { 0, step }, Qt::NoButton, keys, Qt::NoScrollPhase, false );
            qApp->sendEvent ( &c, &e );
        };
        wheel ( 120, Qt::ControlModifier );
        QCOMPARE ( c.preselection (), buttonBox );
        QVERIFY ( c.toPixel ( { 330, 200 } ) != QPoint ( 330, 200 ) );
        QTest::keyClick ( &c, Qt::Key_0 );
        QCOMPARE ( c.toPixel ( { 330, 200 } ), QPoint ( 330, 200 ) );
        wheel ( 60 );
        QCOMPARE ( c.preselection (), buttonBox );
        wheel ( 60 );
        QCOMPARE ( c.preselection (), panelBox );
        mouse ( c, { 676, 408 } );
        QCOMPARE ( c.preselection (), panelBox );
        wheel ( 120 );
        QCOMPARE ( c.preselection (), windowBox );
        capture ( c, "after-outer" );
        wheel ( -120 );
        QCOMPARE ( c.preselection (), panelBox );
        wheel ( -120 );
        QCOMPARE ( c.preselection (), buttonBox );
        QTest::keyClick ( &c, Qt::Key_Tab );
        QCOMPARE ( c.preselection (), windowBox );
        QTest::keyClick ( &c, Qt::Key_Tab );
        QCOMPARE ( c.preselection (), buttonBox );
        QTest::keyPress ( &c, Qt::Key_Shift );
        QVERIFY ( c.preselection ().isEmpty () );
        QTest::keyRelease ( &c, Qt::Key_Shift );
        QCOMPARE ( c.preselection (), buttonBox );
        mouse ( c, { 685, 412 }, QEvent::MouseButtonPress );
        QVERIFY ( c.area ().isEmpty () );
        mouse ( c, { 685, 412 }, QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), buttonBox );
        QVERIFY ( c.preselection ().isEmpty () );
        QCOMPARE ( c.result (), im.copy ( buttonBox ) );
        capture ( c, "selected-button" );
        mouse ( c, { 776, 414 }, QEvent::MouseButtonPress );
        mouse ( c, { 792, 414 }, QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), buttonBox.adjusted ( 0, 0, 16, 0 ) );
        auto before = c.area ();
        wheel ( 120 );
        QCOMPARE ( c.area (), before );
        QVERIFY ( c.toPixel ( { 330, 200 } ) != QPoint ( 330, 200 ) );
    }
    void resizeAndDoubleClick ()
    {
        auto   im = board ();
        Canvas c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        c.setAttribute ( Qt::WA_DeleteOnClose, false );
        QEnterEvent enter ( { 410, 261 }, { 410, 261 }, c.mapToGlobal ( QPoint ( 410, 261 ) ) );
        qApp->sendEvent ( &c, &enter );
        QTRY_COMPARE ( c.preselection (), panelBox );
        for ( int y : { -1, 0, 1 } )
            for ( int x : { -1, 0, 1 } )
            {
                if ( !x && !y )
                    continue;
                mouse ( c, { 410, 261 }, QEvent::MouseButtonPress );
                mouse ( c, { 410, 261 }, QEvent::MouseButtonRelease );
                QCOMPARE ( c.area (), panelBox );
                const QRectF box ( panelBox );
                auto         pos = box.center () + QPointF ( box.width () * x / 2., box.height () * y / 2. );
                mouse ( c, pos, QEvent::MouseButtonPress );
                mouse ( c, pos + QPointF ( x * 8, y * 10 ), QEvent::MouseButtonRelease );
                const auto resized =
                    panelBox.adjusted ( x < 0 ? -8 : 0, y < 0 ? -10 : 0, x > 0 ? 8 : 0, y > 0 ? 10 : 0 );
                QCOMPARE ( c.area (), resized );
                QCOMPARE ( c.result (), im.copy ( resized ) );
                QTest::mouseClick ( &c, Qt::RightButton, {}, QPoint ( 410, 261 ) );
                QCOMPARE ( c.preselection (), panelBox );
            }
        QEvent leave ( QEvent::Leave );
        qApp->sendEvent ( &c, &leave );
        QVERIFY ( c.preselection ().isEmpty () );
        mouse ( c, { 683, 411 } );
        QCOMPARE ( c.preselection (), buttonBox );
        QSignalSpy spy ( &c, &Canvas::requested );
        mouse ( c, { 683, 411 }, QEvent::MouseButtonDblClick );
        QCOMPARE ( c.area (), buttonBox );
        QCOMPARE ( spy.count (), 1 );
        QCOMPARE ( spy.at ( 0 ).first ().value<Output> (), Output::Copy );
    }
    void constrainedCrop ()
    {
        const auto im = board ();
        Canvas     c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        auto drag = [ & ] ( QPointF a, QPointF b, Qt::KeyboardModifiers keys = {} )
        {
            mouse ( c, a, QEvent::MouseButtonPress, keys );
            mouse ( c, b, QEvent::MouseButtonRelease, keys );
        };
        drag ( { 200, 150 }, { 319, 229 } );
        QCOMPARE ( c.area (), QRect ( 200, 150, 120, 80 ) );
        drag ( { 241, 194 }, { 260, 202 }, Qt::ShiftModifier );
        QCOMPARE ( c.area (), QRect ( 219, 150, 120, 80 ) );
        drag ( { 260, 202 }, { 255, 222 }, Qt::ShiftModifier );
        QCOMPARE ( c.area (), QRect ( 219, 170, 120, 80 ) );
        drag ( { 339, 250 }, { 355, 260 }, Qt::ShiftModifier );
        QCOMPARE ( c.area (), QRect ( 219, 170, 136, 136 ) );
        drag ( { 219, 238 }, { 229, 238 }, Qt::ShiftModifier );
        QCOMPARE ( c.area (), QRect ( 229, 175, 126, 126 ) );
        drag ( { 229, 175 }, { 215, 166 }, Qt::AltModifier );
        QCOMPARE ( c.area (), QRect ( 215, 166, 154, 144 ) );
        drag ( { 369, 310 }, { 379, 315 }, Qt::ShiftModifier | Qt::AltModifier );
        QCOMPARE ( c.area (), QRect ( 205, 151, 174, 174 ) );
        // The left side reaches zero before the pointer reaches the far right.
        drag ( { 379, 238 }, { 740, 238 }, Qt::AltModifier );
        QCOMPARE ( c.area (), QRect ( 0, 151, 584, 174 ) );
        QCOMPARE ( c.result (), im.copy ( c.area () ) );
    }
    void moveDuringResize ()
    {
        const auto im = board ();
        Canvas     c ( im );
        c.resize ( im.size () );
        c.show ();
        qApp->processEvents ();
        mouse ( c, { 200, 150 }, QEvent::MouseButtonPress );
        mouse ( c, { 319, 229 }, QEvent::MouseButtonRelease );
        mouse ( c, { 320, 190 }, QEvent::MouseButtonPress );
        mouse ( c, { 338, 190 }, QEvent::MouseMove, {}, true );
        QCOMPARE ( c.area (), QRect ( 200, 150, 138, 80 ) );
        QTest::keyPress ( &c, Qt::Key_Space );
        mouse ( c, { 306, 204 }, QEvent::MouseMove, {}, true );
        QCOMPARE ( c.area (), QRect ( 168, 164, 138, 80 ) );
        QTest::keyRelease ( &c, Qt::Key_Space );
        mouse ( c, { 318, 204 }, QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), QRect ( 168, 164, 150, 80 ) );
        // Releasing the mouse first also ends the temporary move.
        mouse ( c, { 168, 164 }, QEvent::MouseButtonPress );
        QTest::keyPress ( &c, Qt::Key_Space );
        mouse ( c, { 200, 150 }, QEvent::MouseButtonRelease );
        QTest::keyRelease ( &c, Qt::Key_Space );
        QCOMPARE ( c.area (), QRect ( 200, 150, 150, 80 ) );
        QCOMPARE ( c.result (), im.copy ( c.area () ) );
    }
    void nudgeCropEdges ()
    {
        const auto im = board ();
        Canvas     c ( im );
        c.resize ( im.size () / 2 );
        c.show ();
        qApp->processEvents ();
        mouse ( c, { 100, 75 }, QEvent::MouseButtonPress );
        mouse ( c, { 160, 115 }, QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), QRect ( 200, 150, 121, 81 ) );
        QTest::keyClick ( &c, Qt::Key_Left );
        const auto initial = QRect ( 199, 150, 121, 81 );
        QCOMPARE ( c.area (), initial );
        for ( auto key : { Qt::Key_Left, Qt::Key_Up, Qt::Key_Right, Qt::Key_Down } )
        {
            QTest::keyClick ( &c, key, Qt::ShiftModifier );
            QCOMPARE (
                c.area (),
                initial.adjusted (
                    key == Qt::Key_Left,
                    key == Qt::Key_Up,
                    -( key == Qt::Key_Right ),
                    -( key == Qt::Key_Down )
                )
            );
            QTest::keyClick ( &c, key, Qt::ControlModifier );
            QCOMPARE ( c.area (), initial );
        }
        QTest::keyClick ( &c, Qt::Key_A, Qt::ControlModifier );
        QTest::keyClick ( &c, Qt::Key_Up, Qt::ControlModifier );
        QTest::keyClick ( &c, Qt::Key_Right, Qt::ControlModifier );
        QCOMPARE ( c.area (), im.rect () );
    }
    void precisionAndCopy ()
    {
        auto source = board ();
        source.setDevicePixelRatio ( 1.5 );
        Canvas c ( source );
        c.resize ( 768, 480 );
        c.show ();
        qApp->processEvents ();
        QPointF pos ( 513.75, 309. );
        mouse ( c, pos );
        QTRY_COMPARE ( c.preselection (), buttonBox );
        for ( int i = 0; i < 100; ++i )
        {
            mouse ( c, pos + QPointF ( i % 16 - 8, i % 10 - 5 ) );
            QCOMPARE ( c.preselection (), buttonBox );
        }
        mouse ( c, pos, QEvent::MouseButtonPress );
        mouse ( c, { 281.25, 158.25 }, QEvent::MouseMove, {}, true );
        mouse ( c, { 281.25, 158.25 }, QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), QRect ( QPoint ( 375, 211 ), QPoint ( 685, 412 ) ) );
        QCOMPARE ( c.result ().devicePixelRatio (), 1. );
        QTest::mouseClick ( &c, Qt::RightButton, {}, QPoint ( 514, 309 ) );
        mouse ( c, pos );
        QCOMPARE ( c.preselection (), buttonBox );
        mouse ( c, pos, QEvent::MouseButtonPress );
        mouse ( c, pos + QPointF ( .75, .75 ), QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), QRect ( 685, 412, 2, 2 ) );
        QTest::mouseClick ( &c, Qt::RightButton, {}, QPoint ( 514, 309 ) );
        mouse ( c, pos, QEvent::MouseButtonPress, Qt::ShiftModifier );
        mouse ( c, pos, QEvent::MouseButtonRelease, Qt::ShiftModifier );
        QCOMPARE ( c.area (), QRect ( 685, 412, 1, 1 ) );
        QTest::mouseClick ( &c, Qt::RightButton, {}, QPoint ( 514, 309 ) );
        QSignalSpy spy ( &c, &Canvas::requested );
        c.onSelect = Output::Copy;
        mouse ( c, pos, QEvent::MouseButtonPress );
        mouse ( c, pos, QEvent::MouseButtonRelease );
        QCOMPARE ( c.area (), buttonBox );
        QCOMPARE ( spy.count (), 1 );
        QCOMPARE ( spy.at ( 0 ).first ().value<Output> (), Output::Copy );
    }
    void hoverPainting ()
    {
        class PaintCounter : public QObject
        {
        public:
            int  paints = 0, partial = 0;
            bool eventFilter ( QObject* o, QEvent* e ) override
            {
                if ( e->type () == QEvent::Paint )
                {
                    ++paints;
                    if ( static_cast<QPaintEvent*> ( e )->rect () != static_cast<QWidget*> ( o )->rect () )
                        ++partial;
                }
                return false;
            }
        } count;
        Canvas c ( board () );
        c.resize ( 1024, 640 );
        c.show ();
        qApp->processEvents ();
        mouse ( c, { 423, 250 } );
        QTRY_COMPARE ( c.preselection (), panelBox );
        qApp->processEvents ();
        c.installEventFilter ( &count );
        QList<qint64> times;
        QElapsedTimer clock;
        for ( int i = 0; i < 160; ++i )
        {
            clock.start ();
            mouse ( c, { double ( 424 + i % 130 ), double ( 250 + i % 35 ) } );
            qApp->processEvents ();
            times << clock.nsecsElapsed ();
            QCOMPARE ( c.preselection (), panelBox );
        }
        std::sort ( times.begin (), times.end () );
        qInfo ().nospace () << "logical 1024x640 dpr=" << c.devicePixelRatioF () << " samples=" << times.size ()
                            << " paint_events=" << count.paints << " partial=" << count.partial
                            << " input_and_paint_median_ms=" << times[ 80 ] / 1.e6 << " p95_ms=" << times[ 151 ] / 1.e6;
        QVERIFY ( count.paints > 0 );
        QVERIFY ( count.partial > 0 );
    }
    void timing ()
    {
        for ( QSize size : { QSize ( 1920, 1080 ), QSize ( 3840, 2160 ) } )
        {
            QImage          desk ( size, QImage::Format_RGB32 );
            QPainter        p ( &desk );
            QLinearGradient gradient ( 0, 0, size.width (), size.height () );
            gradient.setColorAt ( 0, QColor ( "#152334" ) );
            gradient.setColorAt ( 1, QColor ( "#5077ad" ) );
            p.fillRect ( desk.rect (), gradient );
            const auto page = board ();
            for ( int y = 70; y + 640 < size.height (); y += 700 )
                for ( int x = 50; x + 1024 < size.width (); x += 1100 )
                    p.drawImage ( x, y, page );
            p.end ();
            QList<qint64> elapsed;
            QElapsedTimer t;
            SnapIndex     index;
            for ( int i = 0; i < 7; ++i )
            {
                t.start ();
                index = SnapIndex::build ( desk );
                elapsed << t.nsecsElapsed ();
            }
            QVERIFY ( !index.at ( { 735, 482 } ).isEmpty () );
            std::sort ( elapsed.begin (), elapsed.end () );
            int matches = 0;
            t.start ();
            for ( int i = 0; i < 20000; ++i )
                matches += index.at ( { ( i * 53 ) % size.width (), ( i * 41 ) % size.height () } ).size ();
            const auto queryNs = t.nsecsElapsed ();
            QVERIFY ( matches > 0 );
            qInfo ().nospace () << "measure " << size.width () << "x" << size.height () << " boxes=" << index.size ()
                                << " build_median_ms=" << elapsed[ 3 ] / 1.e6
                                << " build_range_ms=" << elapsed.front () / 1.e6 << ".." << elapsed.back () / 1.e6
                                << " query_mean_us=" << queryNs / 20000000.;
        }
    }
};
int main ( int argc, char** argv )
{
    QApplication app ( argc, argv );
    if ( app.platformName () != "offscreen" )
        return 2;
    app.setOrganizationName ( "AstraShotTests" );
    app.setApplicationName ( "Snapping" );
    QTemporaryDir temp ( QDir::current ().absoluteFilePath ( "snap-XXXXXX" ) );
    if ( !temp.isValid () )
        return 2;
    app.setProperty ( "storageRoot", temp.path () );
    QSettings::setDefaultFormat ( QSettings::IniFormat );
    QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, temp.path () );
#ifdef Q_OS_WIN
    QFontDatabase::addApplicationFont ( qEnvironmentVariable ( "WINDIR" ) + "/Fonts/msyh.ttc" );
    QFontDatabase::addApplicationFont ( qEnvironmentVariable ( "WINDIR" ) + "/Fonts/msyhbd.ttc" );
#endif
    theme ();
    Snaps cases;
    return QTest::qExec ( &cases, argc, argv );
}
#include "snap_tests.moc"
