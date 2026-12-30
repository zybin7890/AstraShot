#include "profile.h"
#include "recorder.h"
#include "screencast.h"
#include "scrolljoin.h"
#include "scrollpage.h"
#include "settings_center.h"
#include "studio.h"
#include "video.h"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFontDatabase>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QtTest>

namespace
{
QImage specimen ( int width = 1440, int height = 960 )
{
    QImage frame ( width, height, QImage::Format_ARGB32_Premultiplied );
    frame.fill ( QColor ( "#e8edf2" ) );
    QPainter p ( &frame );
    p.setRenderHint ( QPainter::Antialiasing );
    p.scale ( width / 1440., height / 960. );
    QLinearGradient g ( 120, 100, 1280, 680 );
    g.setColorAt ( 0, QColor ( "#154c61" ) );
    g.setColorAt ( 1, QColor ( "#13746f" ) );
    p.setPen ( Qt::NoPen );
    p.setBrush ( g );
    p.drawRoundedRect ( 190, 135, 1060, 580, 32, 32 );
    p.setBrush ( QColor ( "#fff3bb" ) );
    p.drawEllipse ( 895, 230, 145, 145 );
    p.setBrush ( QColor ( "#4c9888" ) );
    p.drawPolygon (
        QPolygonF{ { 300, 610 }, { 720, 345 }, { 890, 445 }, { 1080, 320 }, { 1250, 459 }, { 1250, 645 }, { 300, 645 } }
    );
    p.setBrush ( QColor ( "#287475" ) );
    p.drawPolygon (
        QPolygonF{ { 190, 475 }, { 550, 392 }, { 830, 552 }, { 1150, 408 }, { 1250, 465 }, { 1250, 644 }, { 190, 644 } }
    );
    p.setBrush ( QColor ( "#fffef8" ) );
    p.drawRoundedRect ( 190, 559, 1060, 156, 28, 28 );
    p.drawRect ( 190, 559, 1060, 48 );
    QFont f = qApp->font ();
    f.setPixelSize ( 56 );
    f.setBold ( true );
    p.setFont ( f );
    p.setPen ( Qt::white );
    p.drawText ( 267, 300, "NORTH RIDGE" );
    f.setPixelSize ( 22 );
    f.setBold ( false );
    p.setFont ( f );
    p.drawText ( 270, 348, "WALKING NOTES    /    26  DEC" );
    p.setPen ( QColor ( "#22415a" ) );
    p.drawText ( 266, 627, "山脊露营地          08:30     —     11:20" );
    p.drawText ( 266, 668, "距离  6.8 km       海拔  1,960 m" );
    p.setBrush ( QColor ( "#127467" ) );
    p.setPen ( Qt::NoPen );
    p.drawRoundedRect ( 954, 602, 220, 65, 17, 17 );
    p.setPen ( Qt::white );
    p.drawText ( 1015, 644, "查看路线" );
    return frame;
}
void view ( QWidget& w, QString title )
{
    qApp->processEvents ();
    QImage out ( w.size (), QImage::Format_ARGB32_Premultiplied );
    out.fill ( Qt::transparent );
    w.render ( &out );
    QVERIFY ( out.save ( title + ".png" ) );
}
void drag ( Canvas& c, QPoint from, QPoint to )
{
    QTest::mousePress ( &c, Qt::LeftButton, Qt::NoModifier, from );
    QTest::mouseMove ( &c, ( from + to ) / 2 );
    QTest::mouseRelease ( &c, Qt::LeftButton, Qt::NoModifier, to );
}
void localDrag ( Canvas& c, QPointF from, QPointF to, Qt::KeyboardModifiers mods = {} )
{
    auto send = [ & ] ( QEvent::Type type, QPointF pos )
    {
        QMouseEvent event (
            type,
            pos,
            c.mapToGlobal ( pos ),
            type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
            mods
        );
        qApp->sendEvent ( &c, &event );
    };
    send ( QEvent::MouseButtonPress, from );
    send ( QEvent::MouseMove, ( from + to ) / 2. );
    send ( QEvent::MouseButtonRelease, to );
}
QPushButton* findButton ( QWidget& root, QString tip )
{
    for ( auto b : root.findChildren<QPushButton*> () )
        if ( b->toolTip ().startsWith ( tip ) || b->text ().startsWith ( tip ) )
            return b;
    return nullptr;
}
} // namespace

namespace
{
// A reproducible scrolling document, including a header and footer that do
// not move with the body. Expected output is rendered independently.
class PageFixture
{
public:
    static constexpr int Width = 560, View = 390, Header = 46, Footer = 34;
    QImage               paper{ Width, 2180, QImage::Format_ARGB32_Premultiplied };
    PageFixture ()
    {
        paper.fill ( QColor ( "#fbfdfd" ) );
        QPainter p ( &paper );
        p.setRenderHint ( QPainter::Antialiasing );
        QFont f = qApp->font ();
        f.setPixelSize ( 16 );
        f.setBold ( true );
        p.setFont ( f );
        QStringList names =
            { "云杉小径", "溪谷营地", "白石山口", "湖边木屋", "杉林桥", "北侧观景台", "星光湖", "雾峰森林" };
        for ( int i = 0; i < 30; ++i )
        {
            int y = i * 74;
            p.setPen ( Qt::NoPen );
            p.setBrush ( QColor::fromHsv ( ( i * 53 + 140 ) % 360, 115, 194 ) );
            p.drawRoundedRect ( QRect ( 21, y + 10, 49, 49 ), 12, 12 );
            p.setPen ( Qt::white );
            p.drawText ( QRect ( 21, y + 10, 49, 49 ), Qt::AlignCenter, QString::number ( i + 1 ) );
            p.setPen ( QColor ( "#173944" ) );
            p.drawText ( 88, y + 27, names[ i % names.size () ] );
            p.setPen ( QColor ( "#617885" ) );
            p.drawText ( 88, y + 51, QString ( "海拔 %1 m      步行 %2 分钟" ).arg ( 932 + i * 31 ).arg ( i * 7 + 9 ) );
            p.drawText ( 437, y + 38, QString::number ( 2.5 + i * .7, 'f', 1 ) + " km" );
            p.setPen ( QColor ( "#e0e8ea" ) );
            p.drawLine ( 22, y + 70, 538, y + 70 );
        }
    }
    QImage page ( int offset, int visible = View ) const
    {
        QImage out ( Width, Header + visible + Footer, QImage::Format_ARGB32_Premultiplied );
        out.fill ( QColor ( "#13595e" ) );
        QPainter p ( &out );
        p.setPen ( Qt::white );
        p.drawText ( 21, 29, "山间漫步    /    路线记录" );
        p.drawImage ( { 0, Header }, paper, QRect ( 0, offset, Width, visible ) );
        p.fillRect ( 0, Header + visible, Width, Footer, QColor ( "#d9f4ee" ) );
        p.setPen ( QColor ( "#076b63" ) );
        p.drawText ( 21, Header + visible + 22, "沿途站点    ·    本地行程" );
        p.end ();
        return out;
    }
    QImage screen ( int offset ) const
    {
        QImage full ( 640, 530, QImage::Format_ARGB32_Premultiplied );
        full.fill ( QColor ( "#8b9da6" ) );
        QPainter p ( &full );
        p.drawImage ( 31, 24, page ( offset ) );
        p.end ();
        return full;
    }
};
class WideFixture
{
public:
    static constexpr int Height = 300, View = 520, Leading = 94, Trailing = 26;
    const QRect          selection{ 19, 25, Leading + View + Trailing, Height };
    QImage               paper{ 2100, Height, QImage::Format_ARGB32_Premultiplied };
    WideFixture ()
    {
        paper.fill ( QColor ( "#fcfdfd" ) );
        QPainter p ( &paper );
        p.setRenderHint ( QPainter::Antialiasing );
        QFont font = qApp->font ();
        font.setPixelSize ( 15 );
        font.setBold ( true );
        p.setFont ( font );
        QStringList names = { "迎风坡", "朝霞营地", "杉林桥", "北山", "湖边木屋", "山海栈道", "白石谷", "山麓车站" };
        for ( int x = 0, i = 0; x < paper.width (); x += 168, ++i )
        {
            p.fillRect ( x, 0, 168, 55, QColor ( "#e5f5f2" ) );
            p.setPen ( QColor ( "#155d65" ) );
            p.drawText ( x + 18, 34, QString ( "12 月 %1 日" ).arg ( i + 10 ) );
            p.setPen ( QColor ( "#dce8e7" ) );
            p.drawLine ( x, 0, x, Height );
            for ( int y : { 112, 169, 226 } )
                p.drawLine ( x, y, x + 168, y );
            const int y = 69 + 57 * ( i % 3 );
            p.setPen ( Qt::NoPen );
            p.setBrush ( QColor::fromHsv ( ( i * 29 + 165 ) % 360, 123, 178 ) );
            p.drawRoundedRect ( x + 10, y, 112 + 13 * ( i % 4 ), 31, 9, 9 );
            p.setPen ( Qt::white );
            p.drawText ( x + 24, y + 21, names[ i % names.size () ] );
        }
        QPolygonF profile;
        for ( int x = 0; x < paper.width (); ++x )
            profile << QPointF ( x, 261 + 16 * qSin ( x * .047 ) + 10 * qCos ( x * .013 ) );
        p.setPen ( QPen ( QColor ( "#38a89a" ), 3 ) );
        p.drawPolyline ( profile );
    }
    QImage page ( int offset, int visible = View ) const
    {
        QImage out ( Leading + visible + Trailing, Height, QImage::Format_ARGB32_Premultiplied );
        out.fill ( QColor ( "#145863" ) );
        QPainter p ( &out );
        p.setPen ( Qt::white );
        int y = 34;
        for ( QString name : { "行程规划", "上午", "下午", "傍晚", "海拔" } )
        {
            p.drawText ( 16, y, name );
            y += 57;
        }
        p.drawImage ( { Leading, 0 }, paper, QRect ( offset, 0, visible, Height ) );
        p.fillRect ( Leading + visible, 0, Trailing, Height, QColor ( "#d9f4ee" ) );
        p.end ();
        return out;
    }
    QImage screen ( int offset ) const
    {
        QImage full ( 680, 350, QImage::Format_ARGB32_Premultiplied );
        full.fill ( QColor ( "#8b9da6" ) );
        QPainter p ( &full );
        p.drawImage ( selection.topLeft (), page ( offset ) );
        p.end ();
        return full;
    }
};
QPushButton* visibleAction ( QWidget& root, const QString& text )
{
    for ( auto b : root.findChildren<QPushButton*> () )
        if ( b->text () == text && b->isVisible () )
            return b;
    return nullptr;
}
} // namespace

class Offline final : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase ()
    {
        QCOMPARE ( qApp->platformName (), QString ( "offscreen" ) );
        QVERIFY ( QDir ().mkpath ( "previews" ) );
        QVERIFY ( QDir::setCurrent ( "previews" ) );
    }
    void exactLocalCoordinates ()
    {
        Canvas canvas ( specimen () );
        canvas.resize ( 960, 640 );
        canvas.show ();
        auto send = [ & ] ( QEvent::Type event, QPointF local )
        {
            auto        button = event == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
            auto        held   = event == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
            QMouseEvent mouse ( event, local, canvas.mapToGlobal ( local ), button, held, Qt::NoModifier );
            qApp->sendEvent ( &canvas, &mouse );
        };
        for ( int direction = 0; direction < 4; ++direction )
        {
            const QPointF first ( direction & 1 ? 839. : 80., direction & 2 ? 511. : 64. );
            const QPointF last ( direction & 1 ? 80. : 839., direction & 2 ? 64. : 511. );
            send ( QEvent::MouseButtonPress, first );
            send ( QEvent::MouseMove, ( first + last ) / 2 );
            send ( QEvent::MouseButtonRelease, last );
            QCOMPARE ( canvas.area (), QRect ( 120, 96, 1139, 671 ) );
            QCOMPARE ( canvas.area ().bottomRight (), QPoint ( 1258, 766 ) );
            QTest::mouseClick ( &canvas, Qt::RightButton, Qt::NoModifier, { 300, 300 } );
            QVERIFY ( canvas.area ().isEmpty () );
        }
        // Fractional logical positions straddling one source-pixel boundary.
        QCOMPARE ( canvas.toPixel ( { 80.66, 64.66 } ), QPoint ( 120, 96 ) );
        QCOMPARE ( canvas.toPixel ( { 80.67, 64.67 } ), QPoint ( 121, 97 ) );
    }
    void selectionAndUndo ()
    {
        auto source = specimen ();
        source.setDevicePixelRatio ( 1.5 );
        Canvas c ( source );
        c.resize ( 960, 640 );
        c.show ();
        QMouseEvent hover (
            QEvent::MouseMove,
            QPointF ( 330, 222 ),
            QPointF ( 330, 222 ),
            Qt::NoButton,
            Qt::NoButton,
            Qt::NoModifier
        );
        qApp->sendEvent ( &c, &hover );
        view ( c, "lens" );
        drag ( c, { 80, 64 }, { 839, 511 } );
        QCOMPARE ( c.area (), QRect ( 120, 96, 1139, 671 ) );
        QCOMPARE ( c.toPixel ( { 100, 150 } ), QPoint ( 150, 225 ) );
        drag ( c, { 839, 300 }, { 855, 300 } );
        QCOMPARE ( c.area ().width (), 1163 );
        drag ( c, { 440, 220 }, { 450, 230 } );
        QCOMPARE ( c.area ().topLeft (), QPoint ( 135, 111 ) );
        QTest::keyClick ( &c, Qt::Key_Right );
        QCOMPARE ( c.area ().left (), 136 );
        auto raw = c.result ();
        QCOMPARE ( raw.size (), c.area ().size () );
        QCOMPARE ( raw.devicePixelRatio (), 1.0 );
        QCOMPARE ( raw.pixel ( 500, 140 ), source.pixel ( c.area ().topLeft () + QPoint ( 500, 140 ) ) );
        auto arrow = findButton ( c, "箭头" );
        QVERIFY ( arrow );
        QTest::mouseClick ( arrow, Qt::LeftButton );
        drag ( c, { 512, 295 }, { 674, 398 } );
        auto drawing = c.result ();
        QVERIFY ( drawing != raw );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), raw );
        QTest::keyClick ( &c, Qt::Key_Y, Qt::ControlModifier );
        QCOMPARE ( c.result (), drawing );
        QTest::keyClick ( &c, Qt::Key_1, Qt::ShiftModifier );
        drag ( c, { 625, 389 }, { 794, 456 } );
        c.setTool ( Tool::Index );
        QTest::mouseClick ( &c, Qt::LeftButton, Qt::NoModifier, { 602, 420 } );
        view ( c, "editor" );
        QSignalSpy spy ( &c, &Canvas::requested );
        QTest::keyClick ( &c, Qt::Key_T, Qt::ControlModifier );
        QCOMPARE ( spy.count (), 1 );
        QCOMPARE ( spy.first ().first ().value<Output> (), Output::Pin );
        QTest::keyClick ( &c, Qt::Key_Space );
        QVERIFY ( !arrow->isVisible () );
    }
    void tools ()
    {
        Canvas c ( specimen ( 960, 640 ), true );
        c.resize ( 960, 640 );
        c.show ();
        for (
            auto tool :
            { Tool::Box,
                Tool::Oval,
                Tool::Line,
                Tool::Arrow,
                Tool::Index,
                Tool::Pen,
                Tool::Highlight,
                Tool::Mosaic,
                Tool::Spotlight,
                Tool::Text }
        )
        {
            c.setTool ( tool );
            auto before = c.result ();
            drag ( c, { 560, 110 }, { 745, 295 } );
            if ( tool == Tool::Text )
            {
                auto input = c.findChild<QPlainTextEdit*> ( "annotationText" );
                QVERIFY ( input && input->isVisible () );
                input->setPlainText ( "图像标注" );
                view ( c, "text" );
                QTest::keyClick ( input, Qt::Key_Return );
                QVERIFY ( !input->isVisible () );
            }
            QVERIFY2 ( c.result () != before, qPrintable ( QString ( "tool %1" ).arg ( int ( tool ) ) ) );
            QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
            QCOMPARE ( c.result (), before );
        }
    }
    void refineAndSample ()
    {
        auto   frame = specimen ( 960, 640 );
        Canvas c ( frame, true );
        c.setAttribute ( Qt::WA_DeleteOnClose, false );
        c.resize ( 960, 640 );
        c.show ();
        c.setTool ( Tool::Box );
        drag ( c, { 140, 140 }, { 300, 270 } );
        c.setTool ( Tool::Select );
        drag ( c, { 140, 200 }, { 190, 210 } );
        QVERIFY ( c.result ().pixelColor ( 190, 210 ).red () > 190 );
        auto blue = findButton ( c, "#2887EF" );
        QVERIFY ( blue && blue->isVisible () );
        QTest::mouseClick ( blue, Qt::LeftButton );
        QVERIFY ( c.result ().pixelColor ( 190, 210 ).blue () > 190 );
        QTest::keyClick ( &c, Qt::Key_Delete );
        QCOMPARE ( c.result (), frame );
        auto size = c.findChild<QSpinBox*> ( "markSize" );
        QVERIFY ( size );
        QCOMPARE ( size->maximum (), 150 );
        const auto originalPixel = c.toPixel ( { 380, 320 } );
        QTest::keyClick ( &c, Qt::Key_Equal );
        QVERIFY ( c.toPixel ( { 380, 320 } ) != originalPixel );
        QTest::keyClick ( &c, Qt::Key_Minus );
        QCOMPARE ( c.toPixel ( { 380, 320 } ), originalPixel );
        QTest::mouseMove ( &c, { 214, 145 } );
        QTest::keyClick ( &c, Qt::Key_C );
        QCOMPARE ( qApp->clipboard ()->text (), frame.pixelColor ( 214, 145 ).name ().toUpper () );
        QVERIFY ( !c.isVisible () );
    }
    void handleEditing ()
    {
        auto   source = specimen ( 960, 640 );
        Canvas c ( source, true );
        c.resize ( source.size () );
        c.show ();
        c.setTool ( Tool::Box );
        localDrag ( c, { 180, 150 }, { 360, 250 } );
        auto original = c.result ();
        localDrag ( c, { 360, 250 }, { 420, 290 } );
        auto resized = c.result ();
        QCOMPARE ( resized.pixelColor ( 420, 220 ), QColor ( "#f24b4e" ) );
        QCOMPARE ( resized.pixelColor ( 360, 220 ), source.pixelColor ( 360, 220 ) );
        QVERIFY ( original != resized );
        auto size = c.findChild<QSpinBox*> ( "markSize" );
        QVERIFY ( size && size->isVisible () );
        size->setValue ( 8 );
        QCOMPARE ( c.result ().pixelColor ( 423, 220 ), QColor ( "#f24b4e" ) );
        const auto wide = c.result ();
        localDrag ( c, { 300, 121 }, { 399, 220 }, Qt::ShiftModifier );
        const auto rotated = c.result ();
        QCOMPARE ( rotated.pixelColor ( 370, 220 ), QColor ( "#f24b4e" ) );
        QCOMPARE ( rotated.pixelColor ( 420, 220 ), source.pixelColor ( 420, 220 ) );
        localDrag ( c, { 230, 340 }, { 210, 370 } );
        const auto scaled = c.result ();
        QCOMPARE ( scaled.pixelColor ( 210, 220 ), QColor ( "#f24b4e" ) );
        QCOMPARE ( scaled.pixelColor ( 370, 220 ), QColor ( "#f24b4e" ) );
        QCOMPARE ( scaled.pixelColor ( 300, 100 ), QColor ( "#f24b4e" ) );
        QCOMPARE ( scaled.pixelColor ( 300, 370 ), QColor ( "#f24b4e" ) );
        QTest::keyClick ( &c, Qt::Key_Right, Qt::AltModifier );
        QVERIFY ( c.result () != scaled );
        view ( c, "markup-geometry" );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), scaled );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), rotated );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), wide );
        QTest::keyClick ( &c, Qt::Key_Y, Qt::ControlModifier );
        QCOMPARE ( c.result (), rotated );
        c.setTool ( Tool::Select );
        localDrag ( c, { 370, 200 }, { 370, 200 } );
        auto fill = findButton ( c, "实心填充" );
        QVERIFY ( fill && fill->isVisible () );
        QTest::mouseClick ( fill, Qt::LeftButton );
        QCOMPARE ( c.result ().pixelColor ( 300, 220 ), QColor ( "#f24b4e" ) );
        auto filled = c.result ();
        QTest::keyClick ( &c, Qt::Key_D, Qt::ControlModifier );
        QVERIFY ( c.result () != filled );
        QTest::keyClick ( &c, Qt::Key_Delete );
        QCOMPARE ( c.result (), filled );
    }
    void markupHitAndEndpoints ()
    {
        auto   source = specimen ( 960, 640 );
        Canvas c ( source, true );
        c.resize ( source.size () );
        c.show ();
        c.setTool ( Tool::Arrow );
        localDrag ( c, { 180, 130 }, { 430, 310 } );
        const auto original = c.result ();
        c.setTool ( Tool::Select );
        localDrag ( c, { 190, 300 }, { 215, 300 } );
        QCOMPARE ( c.result (), original );
        localDrag ( c, { 305, 220 }, { 305, 220 } );
        localDrag ( c, { 430, 310 }, { 430, 130 } );
        const auto level = c.result ();
        QVERIFY ( level != original );
        QCOMPARE ( level.pixelColor ( 350, 130 ), QColor ( "#f24b4e" ) );
        QCOMPARE ( level.pixelColor ( 350, 252 ), source.pixelColor ( 350, 252 ) );
        view ( c, "markup-arrow" );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), original );
        Mark pen;
        pen.tool = Tool::Pen;
        pen.path = { { 20, 20 }, { 200, 200 }, { 400, 20 } };
        QVERIFY ( !pen.hit ( { 200, 20 }, 5 ) );
        QVERIFY ( pen.hit ( { 210, 190 }, 5 ) );
        Mark oval;
        oval.tool  = Tool::Oval;
        oval.start = { 20, 20 };
        oval.end   = { 200, 200 };
        QVERIFY ( !oval.hit ( { 110, 110 }, 5 ) );
        QVERIFY ( oval.hit ( { 110, 200 }, 5 ) );
        oval.filled = true;
        QVERIFY ( oval.hit ( { 110, 110 }, 5 ) );
    }
    void eraseShortcut ()
    {
        const auto frame = specimen ( 960, 640 );
        Canvas     c ( frame, true );
        c.resize ( frame.size () );
        c.show ();
        const auto clean = c.result ();
        c.setTool ( Tool::Box );
        localDrag ( c, { 100, 180 }, { 330, 320 } );
        const auto marked = c.result ();
        QVERIFY ( marked != clean );
        QTest::keyClick ( &c, Qt::Key_9, Qt::ShiftModifier );
        QTest::mouseClick ( &c, Qt::LeftButton, {}, { 100, 240 } );
        QCOMPARE ( c.result (), clean );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), marked );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier );
        QCOMPARE ( c.result (), clean );
    }
    void blurAndMosaic ()
    {
        auto     frame = specimen ( 960, 640 );
        QPainter p ( &frame );
        p.fillRect ( 160, 245, 180, 135, Qt::black );
        p.fillRect ( 340, 245, 180, 135, Qt::white );
        p.end ();
        Canvas c ( frame, true );
        c.resize ( frame.size () );
        c.show ();
        c.setTool ( Tool::Mosaic );
        localDrag ( c, { 220, 260 }, { 460, 320 } );
        auto size = c.findChild<QSpinBox*> ( "markSize" );
        QVERIFY ( size );
        size->setValue ( 12 );
        auto blocks = c.result ();
        c.setTool ( Tool::Blur );
        localDrag ( c, { 220, 320 }, { 460, 380 } );
        auto softened = c.result ();
        QCOMPARE ( softened.pixelColor ( 220, 248 ), frame.pixelColor ( 220, 248 ) );
        QCOMPARE ( softened.pixelColor ( 339, 286 ), QColor ( Qt::black ) );
        QCOMPARE ( softened.pixelColor ( 340, 286 ), QColor ( Qt::white ) );
        QVERIFY ( softened.pixelColor ( 339, 342 ).red () > 65 );
        QVERIFY ( softened.pixelColor ( 340, 342 ).red () < 190 );
        QVERIFY ( softened.pixelColor ( 332, 342 ).red () < softened.pixelColor ( 339, 342 ).red () );
        size->setValue ( 24 );
        QVERIFY ( c.result () != softened );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), softened );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), blocks );
        c.setTool ( Tool::Mosaic );
        localDrag ( c, { 171, 155 }, { 289, 208 } );
        c.setTool ( Tool::Blur );
        localDrag ( c, { 294, 155 }, { 463, 208 } );
        view ( c, "markup-effects" );
        Mark mark;
        mark.tool        = Tool::Blur;
        mark.start       = { 245, 265 };
        mark.end         = { 435, 335 };
        mark.angle       = 37;
        const auto  full = renderArea ( frame, frame.rect (), { mark } );
        const QRect crop ( 210, 163, 322, 268 );
        QCOMPARE ( renderArea ( frame, crop, { mark } ), full.copy ( crop ) );
        QCOMPARE ( full.pixelColor ( 249, 269 ), frame.pixelColor ( 249, 269 ) );
        QVERIFY ( full.pixelColor ( 340, 295 ) != frame.pixelColor ( 340, 295 ) );
    }
    void transparentMasks ()
    {
        QImage frame ( 240, 120, QImage::Format_ARGB32_Premultiplied );
        frame.fill ( Qt::transparent );
        QPainter painter ( &frame );
        // Synthetic opaque strokes on a transparent label and a control outside it.
        for ( int x = 48; x < 166; x += 6 )
            painter.fillRect ( QRect ( x, 47, 2, 25 ), Qt::black );
        painter.fillRect ( QRect ( 4, 4, 8, 8 ), Qt::blue );
        painter.end ();
        Mark mask;
        mask.privacyMask = true;
        mask.mosaicSize  = 20;
        mask.start       = { 30, 30 };
        mask.end         = { 190, 90 };
        for ( const auto type : { Tool::Mosaic, Tool::Blur } )
        {
            mask.tool         = type;
            const auto output = renderArea ( frame, frame.rect (), { mask } );
            QCOMPARE ( output.pixel ( 5, 5 ), frame.pixel ( 5, 5 ) );
            QCOMPARE ( qAlpha ( output.pixel ( 3, 3 ) ), 0 );
            // The original strokes must not show through the filtered alpha.
            for ( int x = 48; x < 166; x += 6 )
            {
                const auto ink = qAlpha ( output.pixel ( x, 56 ) );
                const auto gap = qAlpha ( output.pixel ( x + 2, 56 ) );
                QVERIFY ( ink > 0 && ink < 180 );
                QVERIFY ( std::abs ( ink - gap ) < 55 );
            }
        }
    }
    void overlappingBrushAndFocus ()
    {
        auto   frame = specimen ( 960, 640 );
        Canvas c ( frame, true );
        c.resize ( frame.size () );
        c.show ();
        c.setTool ( Tool::Pen );
        localDrag ( c, { 110, 200 }, { 280, 200 } );
        auto first = c.result ();
        localDrag ( c, { 110, 200 }, { 110, 370 } );
        auto both = c.result ();
        QCOMPARE ( both.pixelColor ( 190, 200 ), QColor ( "#f24b4e" ) );
        QCOMPARE ( both.pixelColor ( 110, 270 ), QColor ( "#f24b4e" ) );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), first );
        c.setTool ( Tool::Select );
        localDrag ( c, { 190, 200 }, { 190, 220 } );
        qApp->processEvents ();
        QCOMPARE ( c.result ().pixelColor ( 190, 220 ), QColor ( "#f24b4e" ) );
        QCOMPARE ( QApplication::focusWidget (), static_cast<QWidget*> ( &c ) );
        auto size = c.findChild<QSpinBox*> ( "markSize" );
        QVERIFY ( size );
        QSignalSpy spy ( &c, &Canvas::requested );
        QTest::mouseClick ( size, Qt::LeftButton, Qt::NoModifier, { 2, 2 } );
        QVERIFY ( size->isVisible () );
        auto line = size->findChild<QLineEdit*> ();
        QVERIFY ( line );
        QTest::mouseClick ( line, Qt::LeftButton );
        QVERIFY ( size->hasFocus () );
        size->selectAll ();
        QTest::keyClicks ( size, "13" );
        QTest::keyClick ( size, Qt::Key_Return );
        QCOMPARE ( size->value (), 13 );
        QCOMPARE ( QApplication::focusWidget (), static_cast<QWidget*> ( &c ) );
        view ( c, "markup-focus" );
        QCOMPARE ( spy.count (), 0 );
        QTest::mouseClick ( line, Qt::LeftButton );
        size->selectAll ();
        QTest::keyClicks ( size, "42" );
        QTest::keyClick ( size, Qt::Key_Escape );
        QCOMPARE ( size->value (), 13 );
        QVERIFY ( c.isVisible () );
        QCOMPARE ( c.result ().pixelColor ( 190, 225 ), QColor ( "#f24b4e" ) );
        auto wide = c.result ();
        QTest::keyClick ( &c, Qt::Key_Right, Qt::AltModifier );
        QVERIFY ( c.result () != wide );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), wide );
    }
    void styledText ()
    {
        auto   source = specimen ( 960, 640 );
        Canvas c ( source, true );
        c.resize ( source.size () );
        c.show ();
        c.setTool ( Tool::Text );
        auto size = c.findChild<QSpinBox*> ( "markSize" );
        QVERIFY ( size );
        size->setValue ( 24 );
        localDrag ( c, { 255, 272 }, { 255, 272 } );
        auto input = c.findChild<QPlainTextEdit*> ( "annotationText" );
        QVERIFY ( input );
        input->setPlainText ( "山间步道  A-12" );
        QTest::keyClick ( input, Qt::Key_Return );
        for ( auto name : { "文字底色", "下划线", "斜体", "加粗", "文字描边" } )
        {
            auto before = c.result ();
            auto b      = findButton ( c, name );
            QVERIFY2 ( b && b->isVisible (), name );
            QTest::mouseClick ( b, Qt::LeftButton );
            QVERIFY2 ( c.result () != before, name );
        }
        auto text = c.result ();
        QTest::keyClick ( &c, Qt::Key_Right, Qt::AltModifier | Qt::ShiftModifier );
        QVERIFY ( c.result () != text );
        view ( c, "markup-text" );
        c.resize ( 640, 460 );
        view ( c, "markup-compact" );
        for ( auto w : c.findChildren<QWidget*> ( "strip" ) )
        {
            if ( w->isVisible () )
                QVERIFY2 ( c.rect ().contains ( w->geometry () ), qPrintable ( w->accessibleName () ) );
        }
        c.resize ( source.size () );
        QTest::keyClick ( &c, Qt::Key_Left, Qt::AltModifier | Qt::ShiftModifier );
        QCOMPARE ( c.result (), text );
        QTest::mouseDClick ( &c, Qt::LeftButton, Qt::NoModifier, { 282, 294 } );
        QPlainTextEdit* active = nullptr;
        for ( auto edit : c.findChildren<QPlainTextEdit*> () )
            if ( edit->isVisible () )
                active = edit;
        QVERIFY ( active );
        QCOMPARE ( active->toPlainText (), QString ( "山间步道  A-12" ) );
        active->setPlainText ( "更新文字" );
        QTest::keyClick ( active, Qt::Key_Return );
        QVERIFY ( c.result () != text );
        QTest::keyClick ( &c, Qt::Key_Z, Qt::ControlModifier );
        QCOMPARE ( c.result (), text );
    }
    void stitching ()
    {
        QImage           pattern ( 320, 1000, QImage::Format_ARGB32_Premultiplied );
        QRandomGenerator rng ( 4523 );
        for ( int y = 0; y < pattern.height (); ++y )
            for ( int x = 0; x < pattern.width (); ++x )
                pattern.setPixel ( x, y, rng.generate () | 0xff000000 );
        auto a = pattern.copy ( 0, 0, 320, 540 ), b = pattern.copy ( 0, 378, 320, 622 );
        QCOMPARE ( overlapRows ( a, b ), 162 );
        QCOMPARE ( stitch ( a, b, 162 ), pattern );
        QCOMPARE ( overlapRows ( a, a ), 540 );
        QVERIFY ( stitch ( a, b, -1 ).isNull () );
        LongWindow joined ( a, QRect ( 0, 378, 320, 622 ), pattern.size () );
        joined.captured ( pattern );
        QCOMPARE ( joined.result (), pattern );
        auto adjust = joined.findChild<QSpinBox*> ( "manualOverlap" );
        QVERIFY ( adjust );
        adjust->setValue ( 100 );
        QCOMPARE ( joined.result ().height (), 1062 );
        auto undo = findButton ( joined, "移除末段" );
        QVERIFY ( undo );
        undo->click ();
        QCOMPARE ( joined.result (), a );
        auto       page = specimen ( 960, 640 );
        LongWindow preview ( page.copy ( 0, 0, 960, 460 ) );
        preview.append ( page.copy ( 0, 320, 960, 320 ) );
        preview.show ();
        view ( preview, "stitch" );
    }
    void horizontalStitching ()
    {
        QImage           pattern ( 1100, 200, QImage::Format_ARGB32_Premultiplied );
        QRandomGenerator rng ( 4523 );
        for ( int y = 0; y < pattern.height (); ++y )
            for ( int x = 0; x < pattern.width (); ++x )
                pattern.setPixel ( x, y, qPremultiply ( rng.generate () | 0x60000000 ) );
        const auto first = pattern.copy ( 0, 0, 520, 200 );
        LongWindow panel ( first, QRect ( 404, 0, 696, 200 ), pattern.size () );
        panel.show ();
        auto across  = panel.findChild<QPushButton*> ( "manualHorizontal" );
        auto down    = panel.findChild<QPushButton*> ( "manualVertical" );
        auto overlap = panel.findChild<QSpinBox*> ( "manualOverlap" );
        auto crop    = panel.findChild<QCheckBox*> ( "manualAutoCrop" );
        auto undo    = visibleAction ( panel, "移除末段" );
        QVERIFY ( across && down && down->isChecked () && overlap && crop && undo );
        QTest::mouseClick ( across, Qt::LeftButton );
        panel.captured ( pattern );
        QCOMPARE ( overlap->value (), 116 );
        QCOMPARE ( panel.result (), pattern );
        auto less = findButton ( panel, "减少重叠" ), more = findButton ( panel, "增加重叠" );
        QVERIFY ( less && more );
        QTest::mouseClick ( less, Qt::LeftButton );
        QCOMPARE ( panel.result ().width (), 1101 );
        QTest::mouseClick ( more, Qt::LeftButton );
        QCOMPARE ( panel.result (), pattern );
        QVERIFY ( !down->isEnabled () );
        overlap->setValue ( 94 );
        QCOMPARE ( panel.result ().size (), QSize ( 1122, 200 ) );
        undo->click ();
        QCOMPARE ( panel.result (), first );
        QVERIFY ( down->isEnabled () );
        panel.append ( first.copy ( 0, 0, 520, 199 ) );
        QCOMPARE ( panel.result (), first );
        crop->setChecked ( false );
        auto add = [ & ] ( int x )
        {
            auto piece = pattern.copy ( x, 0, 520, 200 );
            piece.setDevicePixelRatio ( 1.5 );
            panel.captured ( piece );
        };
        add ( 150 );
        add ( 340 );
        add ( 220 );
        QCOMPARE ( panel.result (), pattern.copy ( 0, 0, 860, 200 ) );
        crop->setChecked ( true );
        add ( 220 );
        QCOMPARE ( panel.result (), pattern.copy ( 0, 0, 740, 200 ) );
        add ( 430 );
        add ( 98 );
        QCOMPARE ( panel.result (), pattern.copy ( 0, 0, 618, 200 ) );
        add ( 280 );
        undo->click ();
        QCOMPARE ( panel.result (), pattern.copy ( 0, 0, 618, 200 ) );
        add ( 0 );
        QCOMPARE ( panel.result (), first );
    }
    void horizontalScrolling ()
    {
        WideFixture doc;
        ScrollJoin  join ( { Qt::Horizontal }, true );
        auto        accept = [ & ] ( const QImage& frame )
        {
            join.observe ( frame );
            return join.observe ( frame );
        };
        QCOMPARE ( accept ( doc.page ( 0 ) ), ScrollJoin::First );
        QCOMPARE ( join.observe ( doc.page ( 0 ) ), ScrollJoin::Duplicate );
        for ( int x : { 1, 4, 31, 141, 313, 545 } )
        {
            QCOMPARE ( accept ( doc.page ( x ) ), ScrollJoin::Appended );
            const auto expected = doc.page ( 0, doc.View + x );
            QCOMPARE ( join.image (), expected );
            QCOMPARE ( join.image ( 115 ), expected.copy ( expected.width () - 115, 0, 115, doc.Height ) );
        }
        QCOMPARE ( accept ( doc.page ( 422 ) ), ScrollJoin::Cropped );
        QCOMPARE ( join.image (), doc.page ( 0, doc.View + 422 ) );
        QCOMPARE ( accept ( doc.page ( 141 ) ), ScrollJoin::Cropped );
        QCOMPARE ( join.image (), doc.page ( 0, doc.View + 141 ) );
        QVERIFY ( join.undo () );
        QCOMPARE ( join.image (), doc.page ( 0, doc.View + 31 ) );
        auto     shifted = doc.page ( 92 );
        QPainter p ( &shifted );
        p.drawImage ( 0, 2, doc.page ( 92 ) );
        p.end ();
        QCOMPARE ( accept ( shifted ), ScrollJoin::Uncertain );
        QCOMPARE ( accept ( doc.page ( 1470 ) ), ScrollJoin::Uncertain );
        QCOMPARE ( join.image (), doc.page ( 0, doc.View + 31 ) );
        join = ScrollJoin ( { Qt::Horizontal } );
        QCOMPARE ( accept ( doc.page ( 0 ) ), ScrollJoin::First );
        QCOMPARE ( accept ( doc.page ( 174 ) ), ScrollJoin::Appended );
        QCOMPARE ( accept ( doc.page ( 12 ) ), ScrollJoin::Reverse );
        QCOMPARE ( join.image (), doc.page ( 0, doc.View + 174 ) );
        QCOMPARE ( join.observe ( doc.page ( 0 ).copy ( 0, 0, 410, doc.Height ) ), ScrollJoin::Resized );
        QImage repeat ( 640, 250, QImage::Format_RGB32 );
        for ( int y = 0; y < 250; ++y )
            for ( int x = 0; x < 640; ++x )
                repeat.setPixel ( x, y, qRgb ( x % 32 * 6, y % 80, x % 32 ) );
        join = ScrollJoin ( { Qt::Horizontal } );
        QCOMPARE ( accept ( repeat.copy ( 0, 0, 400, 250 ) ), ScrollJoin::First );
        QCOMPARE ( accept ( repeat.copy ( 25, 0, 400, 250 ) ), ScrollJoin::Uncertain );
        QCOMPARE ( join.sections (), 1 );
    }
    void horizontalBudget ()
    {
        const StitchAxis axis{ Qt::Horizontal };
        ScrollJoin       join ( axis, true );
        QCOMPARE ( join.observe ( QImage ( 32001, 24, QImage::Format_RGB32 ) ), ScrollJoin::Limit );
        QVERIFY ( axis.fits ( { 30000, 3000 } ) );
        QVERIFY ( !axis.fits ( { 30000, 3001 } ) );
        QImage           paper ( 2900, 768, QImage::Format_ARGB32_Premultiplied );
        QRandomGenerator rng ( 601 );
        for ( int y = 0; y < paper.height (); ++y )
        {
            auto row = reinterpret_cast<QRgb*> ( paper.scanLine ( y ) );
            for ( int x = 0; x < paper.width (); ++x )
                row[ x ] = rng.generate () | 0xff000000;
        }
        // Every full viewport is 6 MiB. Keep only the last eight undo steps
        // and the stitched strips, including the last overlapping viewport.
        for ( int i = 0; i <= 12; ++i )
        {
            auto frame = paper.copy ( 70 * i, 0, 2048, 768 );
            QCOMPARE ( join.observe ( frame ), ScrollJoin::Waiting );
            QCOMPARE ( join.observe ( frame ), i ? ScrollJoin::Appended : ScrollJoin::First );
        }
        qsizetype bytes = 0;
        for ( const auto& part : join.content () )
            bytes += part.source.sizeInBytes ();
        QCOMPARE ( bytes, ( join.width () + join.content ().last ().skip ) * 768 * 4 );
        qInfo () << "memory: strips including last frame" << bytes << "bytes";
        QCOMPARE ( join.image (), paper.copy ( 0, 0, 2888, 768 ) );
        auto base = paper.copy ( 0, 0, 2048, 768 );
        join.observe ( base );
        QCOMPARE ( join.observe ( base ), ScrollJoin::Reverse );
        QCOMPARE ( join.width (), 2888 );
        for ( int i = 0; i < 8; ++i )
            QVERIFY ( join.undo () );
        QVERIFY ( !join.undo () );
        QCOMPARE ( join.image (), paper.copy ( 0, 0, 2328, 768 ) );
        QImage strip ( 32000, 24, QImage::Format_ARGB32_Premultiplied );
        for ( int y = 0; y < 24; ++y )
            for ( int x = 0; x < 32000; ++x )
                strip.setPixel ( x, y, rng.generate () | 0xff000000 );
        LongWindow manual ( strip.copy ( 0, 0, 31500, 24 ) );
        auto       across  = manual.findChild<QPushButton*> ( "manualHorizontal" );
        auto       overlap = manual.findChild<QSpinBox*> ( "manualOverlap" );
        QVERIFY ( across && overlap );
        across->click ();
        manual.append ( strip.copy ( 31100, 0, 900, 24 ) );
        QCOMPARE ( overlap->minimum (), 400 );
        overlap->setValue ( 380 );
        QCOMPARE ( overlap->value (), 400 );
        QCOMPARE ( manual.result (), strip );
        manual.append ( strip.copy ( 0, 0, 200, 24 ) );
        QCOMPARE ( manual.result (), strip );
    }

    void pixelAlignedCapture ()
    {
        for ( double dpi : { 1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 3.0 } )
        {
            const QSize size ( 1537, 865 ), full = size * dpi;
            const QRect entire ( QPoint (), full );
            for (
                QRect crop :
                { QRect ( 13, 37, 333, 217 ),
                    QRect ( 0, 0, 117, 205 ),
                    QRect ( full.width () - 357, full.height () - 199, 357, 199 ) }
            )
            {
                auto read = logicalCaptureRect ( crop, full, size, dpi );
                QVERIFY ( QRect ( QPoint (), size ).contains ( read ) );
                QRect source ( read.topLeft () * dpi, read.size () * dpi );
                QVERIFY ( source.contains ( crop ) );
                QCOMPARE ( read.x () * dpi, double ( source.x () ) );
                QCOMPARE ( read.y () * dpi, double ( source.y () ) );
                QVERIFY ( source.width () - crop.width () < 8 * dpi );
                QVERIFY ( source.height () - crop.height () < 8 * dpi );
            }
            QVERIFY ( logicalCaptureRect ( entire, full, size, dpi ).isEmpty () );
            QVERIFY ( logicalCaptureRect ( { 8, 12, 37, 110 }, full + QSize ( 2, 0 ), size, dpi ).isEmpty () );
        }
    }

    void liveScrollWithoutPauses ()
    {
        PageFixture doc;
        ScrollJoin  join;
        QCOMPARE ( join.observe ( doc.page ( 0 ) ), ScrollJoin::Waiting );
        QCOMPARE ( join.observe ( doc.page ( 166 ) ), ScrollJoin::First );
        for ( int offset : { 301, 451, 680, 826, 1050, 1288 } )
            QCOMPARE ( join.observe ( doc.page ( offset ) ), ScrollJoin::Appended );
        QCOMPARE ( join.finishPending (), ScrollJoin::Appended );
        QCOMPARE ( join.image (), doc.page ( 0, doc.View + 1288 ) );
        QCOMPARE ( join.finishPending (), ScrollJoin::Waiting );
        QVERIFY ( join.undo () );
        QCOMPARE ( join.image (), doc.page ( 0, doc.View + 1050 ) );
        auto resize = ScrollJoin ();
        QCOMPARE ( resize.observe ( doc.page ( 0 ) ), ScrollJoin::Waiting );
        QCOMPARE ( resize.observe ( doc.page ( 1, 153 ) ), ScrollJoin::Resized );

        WideFixture wide;
        ScrollJoin  horizontal ( { Qt::Horizontal }, true );
        QCOMPARE ( horizontal.observe ( wide.page ( 0 ) ), ScrollJoin::Waiting );
        for ( int x : { 165, 330, 495, 660, 825 } )
            horizontal.observe ( wide.page ( x ) );
        QCOMPARE ( horizontal.finishPending (), ScrollJoin::Appended );
        QCOMPARE ( horizontal.image (), wide.page ( 0, wide.View + 825 ) );
        horizontal.observe ( wide.page ( 666 ) );
        QCOMPARE ( horizontal.finishPending (), ScrollJoin::Reverse );
        QCOMPARE ( horizontal.image (), wide.page ( 0, wide.View + 825 ) );
    }

    void selectBeforeCapture ()
    {
        for ( const auto action : { Output::Long, Output::Record } )
        {
            for ( const bool global : { true, false } )
            {
                Canvas canvas ( specimen ( 960, 640 ) );
                canvas.resize ( 960, 640 );
                if ( global )
                    canvas.onSelect = action;
                canvas.show ();
                QSignalSpy calls ( &canvas, &Canvas::requested );
                if ( !global )
                    QTest::keyClick ( &canvas, action == Output::Long ? Qt::Key_L : Qt::Key_G );
                QCOMPARE ( calls.size (), 0 );
                QCOMPARE ( canvas.onSelect, action );
                const auto first = QPoint ( 110, 85 ), last = QPoint ( 565, 422 );
                localDrag ( canvas, first, last, Qt::ShiftModifier );
                QCOMPARE ( calls.size (), 1 );
                QCOMPARE ( calls.first ().first ().value<Output> (), action );
                QCOMPARE ( canvas.area (), QRect ( first, last ) );
            }
        }
    }
    void anchoredScrolling ()
    {
        PageFixture doc;
        // Live frames already start below the selection: an implementation
        // that re-captures the first frame would silently lose the first 129 rows.
        const QList<int> offsets{ 129, 307, 456, 661, 832, 1010, 1215, 1370 };
        int              n = 0;
        LongWindow       panel (
            doc.page ( 0 ),
            QRect ( 31, 24, 560, 470 ),
            { 640, 530 },
            [ & ]
            {
                return doc.screen ( offsets.at ( qMin ( n++, int ( offsets.size () ) - 1 ) ) );
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        QVERIFY ( panel.startFromSelection () );
        QVERIFY ( panel.autoActive () );
        QVERIFY ( !panel.isVisible () );
        QCOMPARE ( panel.result (), doc.page ( 0 ) );
        QWidget* ribbon = nullptr;
        for ( auto* w : qApp->topLevelWidgets () )
            if ( w->objectName () == "scrollRibbon" && w->isVisible () )
                ribbon = w;
        QVERIFY ( ribbon );
        view ( *ribbon, "scroll-ribbon" );
        QTRY_VERIFY_WITH_TIMEOUT ( n >= int ( offsets.size () ), 3500 );
        auto finish = visibleAction ( *ribbon, "完成" );
        QVERIFY ( finish );
        QTest::mouseClick ( finish, Qt::LeftButton );
        QVERIFY ( !panel.autoActive () && panel.isVisible () && !ribbon->isVisible () );
        QCOMPARE ( panel.result (), doc.page ( 0, doc.View + 1370 ) );
        view ( panel, "scroll-final" );
    }
    void scrollImmediateFinish ()
    {
        PageFixture doc;
        LongWindow  panel (
            doc.page ( 0 ),
            QRect ( 31, 24, 560, 470 ),
            { 640, 530 },
            [ & ]
            {
                return doc.screen ( 223 );
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        QVERIFY ( panel.startFromSelection () );
        panel.finishScroll ();
        QVERIFY ( !panel.autoActive () && panel.isVisible () );
        QCOMPARE ( panel.result (), doc.page ( 0 ) );
    }
    void continuousWindow ()
    {
        PageFixture   doc;
        QList<QImage> frames;
        for ( int x : { 0, 0, 0, 129, 307, 456, 661, 832, 1010, 1215, 1370 } )
            frames << doc.screen ( x );
        int        n = 0;
        LongWindow panel (
            {},
            QRect ( 31, 24, 560, 470 ),
            { 640, 530 },
            [ & ] ()
            {
                return frames.at ( qMin ( n++, int ( frames.size () ) - 1 ) );
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        auto start = visibleAction ( panel, "滚动自动拼接" );
        QVERIFY ( start );
        start->click ();
        auto minimize = panel.findChild<QCheckBox*> ( "scrollMinimize" );
        QVERIFY ( minimize );
        minimize->setChecked ( false );
#ifdef Q_OS_WIN
        auto wheel = panel.findChild<QCheckBox*> ( "scrollWheel" );
        QVERIFY ( wheel && !wheel->isChecked () );
#endif
        auto begin = visibleAction ( panel, "开始拼接" );
        QVERIFY ( begin );
        QElapsedTimer clock;
        clock.start ();
        begin->click ();
        QTRY_VERIFY_WITH_TIMEOUT ( n >= int ( frames.size () ), 3000 );
        panel.finishScroll ();
        qInfo () << "continuous scroll" << n - 1 << "samples," << clock.elapsed () << "ms";
        QCOMPARE ( panel.result (), doc.page ( 0, doc.View + 1370 ) );
        view ( panel, "continuous-scroll" );
    }

    void qrSelectionAndPin ()
    {
        // Independent QR matrices from Segno 1.6.6, byte mode with error correction M.
        QImage sample ( 640, 340, QImage::Format_ARGB32_Premultiplied );
        sample.fill ( Qt::white );
        auto draw = [ & ] ( int side, int x, const char* encoded )
        {
            const auto bits = QByteArray::fromBase64 ( encoded );
            QPainter   painter ( &sample );
            for ( int k = 0; k < side * side; ++k )
                if ( uchar ( bits.at ( k / 8 ) ) & ( 0x80 >> ( k % 8 ) ) )
                    painter.fillRect ( x + ( k % side ) * 7, 65 + ( k / side ) * 7, 7, 7, Qt::black );
        };
        draw (
            29,
            57,
            "/omD/BXFkG6wart04eXbr7muwSzlB/qqr+ADswCfzHS4pSSts4F5KRiptJ+q2rDwp1X9ajNmrbAmVYciiUfndMW4ol7z4bQYz+t//"
            "wBBLGP6qWsQVWsTup6/xdVgCK6V+28EKUvf6dfoAA=="
        );
        draw (
            25,
            390,
            "/nk/wRaQbpCrt01l26BK7BepB/qq/gBjAJbG0DKTNJDsoJ0X0nWlwJInh1655lyBbE7DbPgAUsd/m6rQW1GLpX+V1Uty6JnbBH+k/"
            "rz5gA=="
        );
        Canvas canvas ( sample, true );
        canvas.resize ( 1080, 620 );
        canvas.show ();
        auto chip = canvas.findChild<QPushButton*> ( "qrResult" );
        QVERIFY ( chip );
        QTRY_VERIFY_WITH_TIMEOUT ( chip->isVisible (), 4500 );
        QVERIFY ( chip->text ().contains ( "2" ) );
        view ( canvas, "qr-selection" );
        QTest::keyClick ( &canvas, Qt::Key_Q );
        QVERIFY ( !chip->isVisible () );
        QTest::keyClick ( &canvas, Qt::Key_Q );
        QTRY_VERIFY ( chip->isVisible () );
        QTest::mouseClick ( chip, Qt::LeftButton );
        QTRY_VERIFY ( qApp->activeModalWidget () );
        auto dialog = qApp->activeModalWidget ();
        auto choice = dialog->findChild<QComboBox*> ();
        auto text   = dialog->findChild<QTextBrowser*> ( "qrBody" );
        QVERIFY ( choice && text && text->isReadOnly () );
        QCOMPARE ( choice->count (), 2 );
        QStringList decoded;
        for ( int i = 0; i < 2; ++i )
        {
            choice->setCurrentIndex ( i );
            auto value = text->toPlainText ();
            decoded << value;
            QCOMPARE ( visibleAction ( *dialog, "打开链接" ) != nullptr, value.startsWith ( "https://" ) );
            auto copy = visibleAction ( *dialog, "复制内容" );
            QVERIFY ( copy );
            view ( *dialog, "qr-result-" + QString::number ( i ) );
            copy->click ();
            QCOMPARE ( qApp->clipboard ()->text (), value );
        }
        QVERIFY ( decoded.contains ( "识别测试 · AstraShot" ) );
        QVERIFY ( decoded.contains ( "https://example.org/a?x=1&y=2" ) );
        dialog->close ();
        QTRY_VERIFY ( !qApp->activeModalWidget () );
        canvas.hide ();
        PinWindow pin ( sample );
        pin.show ();
        QTest::keyClick ( &pin, Qt::Key_D, Qt::ShiftModifier );
        QTRY_VERIFY ( qApp->activeModalWidget () );
        auto sheet = qApp->activeModalWidget ();
        QTRY_COMPARE_WITH_TIMEOUT ( sheet->findChild<QComboBox*> ()->count (), 2, 4500 );
        sheet->close ();
    }

    void stableScrolling ()
    {
        PageFixture doc;
        ScrollJoin  join;
        auto        accept = [ & ] ( const QImage& frame )
        {
            join.observe ( frame );
            return join.observe ( frame );
        };
        QCOMPARE ( join.observe ( doc.page ( 0 ) ), ScrollJoin::Waiting );
        QCOMPARE ( join.observe ( doc.page ( 0 ) ), ScrollJoin::First );
        QCOMPARE ( join.observe ( doc.page ( 0 ) ), ScrollJoin::Duplicate );
        int previous = 0;
        for ( int delta : { 1, 1, 2, 5, 16, 39, 75, 121, 167, 240, 119, 6, 1 } )
        {
            auto page = doc.page ( previous + delta );
            QCOMPARE ( accept ( page ), ScrollJoin::Appended );
            previous += delta;
            QCOMPARE ( join.lastDelta (), delta );
            QCOMPARE ( join.image (), doc.page ( 0, PageFixture::View + previous ) );
            QCOMPARE ( join.image ( 115 ), join.image ().copy ( 0, join.height () - 115, join.width (), 115 ) );
        }
        QCOMPARE ( join.observe ( doc.page ( previous + 24 ) ), ScrollJoin::Waiting );
        QCOMPARE ( join.observe ( doc.page ( previous + 48 ) ), ScrollJoin::Waiting );
        QCOMPARE ( join.observe ( doc.page ( previous + 65 ) ), ScrollJoin::Waiting );
        QCOMPARE ( join.observe ( doc.page ( previous + 65 ) ), ScrollJoin::Appended );
        QCOMPARE ( join.lastDelta (), 65 );
        QCOMPARE ( accept ( doc.page ( previous - 20 ) ), ScrollJoin::Reverse );
        QCOMPARE ( join.image (), doc.page ( 0, PageFixture::View + previous + 65 ) );
        QVERIFY ( join.undo () );
        QCOMPARE ( join.image (), doc.page ( 0, PageFixture::View + previous ) );
        QCOMPARE ( accept ( doc.page ( previous + 83 ) ), ScrollJoin::Appended );
        QCOMPARE ( join.image (), doc.page ( 0, PageFixture::View + previous + 83 ) );
        join = ScrollJoin ( {}, true );
        QCOMPARE ( accept ( doc.page ( 0 ) ), ScrollJoin::First );
        QCOMPARE ( accept ( doc.page ( 168 ) ), ScrollJoin::Appended );
        QCOMPARE ( accept ( doc.page ( 94 ) ), ScrollJoin::Cropped );
        QCOMPARE ( join.image (), doc.page ( 0, PageFixture::View + 94 ) );
    }
    void slowScrollHistory ()
    {
        PageFixture doc;
        ScrollJoin  join;
        for ( int i = 0; i <= 45; i++ )
        {
            auto next = doc.page ( i ).convertToFormat ( QImage::Format_RGB32 );
            next.setDevicePixelRatio ( 1.5 );
            QCOMPARE ( join.observe ( next ), ScrollJoin::Waiting );
            QCOMPARE ( join.observe ( next ), i ? ScrollJoin::Appended : ScrollJoin::First );
        }
        QCOMPARE ( join.image (), doc.page ( 0, PageFixture::View + 45 ) );
        for ( int i = 0; i < 32; ++i )
            QVERIFY ( join.undo () );
        QVERIFY ( !join.undo () );
        QCOMPARE ( join.image (), doc.page ( 0, PageFixture::View + 13 ) );
        ScrollJoin max;
        QCOMPARE ( max.observe ( QImage ( 24, 32001, QImage::Format_RGB32 ) ), ScrollJoin::Limit );
    }
    void rejectAmbiguous ()
    {
        PageFixture doc;
        ScrollJoin  join;
        const auto  start  = doc.page ( 0 );
        auto        accept = [ & ] ( const QImage& frame )
        {
            join.observe ( frame );
            return join.observe ( frame );
        };
        QCOMPARE ( accept ( start ), ScrollJoin::First );
        auto     shifted = doc.page ( 92 );
        QPainter p ( &shifted );
        p.drawImage ( 3, 0, doc.page ( 92 ) );
        p.end ();
        QCOMPARE ( accept ( shifted ), ScrollJoin::Uncertain );
        QCOMPARE ( accept ( doc.page ( 1300 ) ), ScrollJoin::Uncertain );
        QCOMPARE ( join.image (), start );
        QCOMPARE ( accept ( doc.page ( 113 ) ), ScrollJoin::Appended );
        QCOMPARE ( join.image (), doc.page ( 0, PageFixture::View + 113 ) );
        QCOMPARE ( join.observe ( start.copy ( 0, 0, 335, 266 ) ), ScrollJoin::Resized );
        ScrollJoin repeat;
        QImage     list ( 260, 640, QImage::Format_RGB32 );
        for ( int y = 0; y < 640; ++y )
            for ( int x = 0; x < 260; ++x )
                list.setPixel ( x, y, qRgb ( y % 32 * 6, x % 80, y % 32 ) );
        auto base = list.copy ( 0, 0, 260, 400 ), other = list.copy ( 0, 25, 260, 400 );
        repeat.observe ( base );
        repeat.observe ( base );
        repeat.observe ( other );
        QCOMPARE ( repeat.observe ( other ), ScrollJoin::Uncertain );
        QCOMPARE ( repeat.sections (), 1 );
    }
    void horizontalWindow ()
    {
        WideFixture doc;
        QImage      current = doc.screen ( 0 );
        int         samples = 0;
        LongWindow  panel (
            doc.paper.copy ( 0, 0, 720, doc.Height ),
            doc.selection,
            current.size (),
            [ & ]
            {
                ++samples;
                return current;
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.resize ( 1060, 620 );
        panel.show ();
        auto click = [ & ] ( QString name )
        {
            auto action = visibleAction ( panel, name );
            QVERIFY2 ( action && action->isEnabled (), qPrintable ( name ) );
            QTest::mouseClick ( action, Qt::LeftButton );
        };
        click ( "横向" );
        panel.append ( doc.paper.copy ( 515, 0, 700, doc.Height ) );
        QCOMPARE ( panel.result (), doc.paper.copy ( 0, 0, 1215, doc.Height ) );
        auto manual = panel.findChild<QScrollArea*> ( "manualPreview" );
        QVERIFY ( manual );
        auto bar = manual->horizontalScrollBar ();
        QTRY_VERIFY ( bar->maximum () > 0 && bar->value () > 0 );
        QCOMPARE ( bar->value (), 720 - bar->pageStep () / 2 );
        view ( panel, "horizontal-manual" );
        panel.resize ( 640, 480 );
        QTRY_COMPARE ( bar->value (), 720 - bar->pageStep () / 2 );
        view ( panel, "horizontal-narrow" );
        QWheelEvent
            wheel ( { 23, 33 }, { 23, 33 }, {}, { 0, 120 }, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false );
        const int pos = bar->value ();
        qApp->sendEvent ( manual->viewport (), &wheel );
        QVERIFY ( bar->value () < pos );
        auto crop = panel.findChild<QCheckBox*> ( "manualAutoCrop" );
        QVERIFY ( crop );
        crop->setChecked ( true );
        click ( "滚动自动拼接" );
        auto across   = panel.findChild<QPushButton*> ( "scrollHorizontal" );
        auto trim     = panel.findChild<QCheckBox*> ( "scrollAutoCrop" );
        auto minimize = panel.findChild<QCheckBox*> ( "scrollMinimize" );
        auto width    = panel.findChild<QSpinBox*> ( "crop宽" );
        auto start    = visibleAction ( panel, "开始拼接" );
        QVERIFY ( across && across->isChecked () && trim && trim->isChecked () && minimize && width && start );
        minimize->setChecked ( false );
        width->setValue ( 47 );
        QVERIFY ( !start->isEnabled () );
        click ( "纵向" );
        QVERIFY ( start->isEnabled () );
        click ( "横向" );
        QVERIFY ( !start->isEnabled () );
        width->setValue ( doc.selection.width () );
        QVERIFY ( start->isEnabled () );
        view ( panel, "horizontal-pick-narrow" );
        panel.resize ( 1060, 620 );
        view ( panel, "horizontal-pick" );
        click ( "开始拼接" );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( 0 ), 1500 );
        for ( int x : { 112, 281, 489 } )
        {
            current = doc.screen ( x );
            QTRY_COMPARE_WITH_TIMEOUT ( panel.result ().width (), doc.selection.width () + x, 1600 );
        }
        auto live = panel.findChild<QScrollArea*> ( "scrollPreview" );
        QVERIFY ( live );
        bar = live->horizontalScrollBar ();
        QTRY_VERIFY ( bar->maximum () > 0 && bar->value () == bar->maximum () );
        view ( panel, "horizontal-live" );
        current = doc.screen ( 332 );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( 0, doc.View + 332 ), 1600 );
        click ( "暂停拼接" );
        int atPause = samples;
        QTest::qWait ( 280 );
        QCOMPARE ( samples, atPause );
        click ( "撤销上次拼接" );
        QCOMPARE ( panel.result (), doc.page ( 0, doc.View + 281 ) );
        current = doc.screen ( 428 );
        click ( "继续拼接" );
        const auto expected = doc.page ( 0, doc.View + 428 );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), expected, 1600 );
        click ( "停止并预览" );
        QVERIFY ( !panel.autoActive () );
        panel.resize ( 640, 480 );
        QTRY_COMPARE ( bar->value (), bar->maximum () );
        view ( panel, "horizontal-finished" );
        QSignalSpy spy ( &panel, &LongWindow::action );
        click ( "保存" );
        QCOMPARE ( spy.count (), 1 );
        auto args = spy.takeFirst ();
        QCOMPARE ( args[ 0 ].value<Output> (), Output::Save );
        QString error;
        QVERIFY ( writePicture ( args[ 1 ].value<QImage> (), "horizontal-output.png", error ) );
        QCOMPARE ( loadPicture ( "horizontal-output.png" ).convertToFormat ( expected.format () ), expected );
        click ( "返回手动模式" );
        QCOMPARE ( panel.result (), doc.paper.copy ( 0, 0, 1215, doc.Height ) );
        click ( "滚动自动拼接" );
        QCOMPARE ( panel.result (), expected );
    }
    void scrollRestartShortcut ()
    {
        PageFixture doc;
        int         offset = 0;
        LongWindow  panel (
            {},
            QRect ( 31, 24, 560, 470 ),
            QSize ( 640, 530 ),
            [ & ]
            {
                return doc.screen ( offset );
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        panel.activateWindow ();
        QTRY_VERIFY ( panel.isActiveWindow () );
        QTest::keyClick ( &panel, Qt::Key_A );
        QTRY_VERIFY ( visibleAction ( panel, "开始拼接" ) );
        panel.findChild<QCheckBox*> ( "scrollMinimize" )->setChecked ( false );
        QTest::keyClick ( &panel, Qt::Key_L );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( 0 ), 1800 );
        offset = 120;
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( 0, PageFixture::View + offset ), 1800 );
        const auto stitched = panel.result ();
        QTest::keyClick ( &panel, Qt::Key_L );
        auto prompt = panel.findChild<QMessageBox*> ( "scrollRestartPrompt" );
        QVERIFY ( prompt && prompt->isVisible () && prompt->defaultButton () );
        prompt->defaultButton ()->click ();
        QTRY_VERIFY ( visibleAction ( panel, "暂停拼接" ) );
        QCOMPARE ( panel.result (), stitched );
        QTRY_VERIFY ( panel.isActiveWindow () );
        QTest::keyClick ( &panel, Qt::Key_L );
        auto again = qobject_cast<QMessageBox*> ( QApplication::activeModalWidget () );
        QVERIFY ( again );
        for ( auto button : again->buttons () )
            if ( again->buttonRole ( button ) == QMessageBox::DestructiveRole )
                button->click ();
        QTRY_VERIFY ( visibleAction ( panel, "开始拼接" ) );
        QVERIFY ( panel.result ().isNull () );
        QTRY_VERIFY ( panel.isActiveWindow () );
        QTest::keyClick ( &panel, Qt::Key_L );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( offset ), 1800 );
    }
    void viewportCutShortcuts ()
    {
        PageFixture doc;
        int         offset = 0;
        LongWindow  panel (
            {},
            QRect ( 31, 24, 560, 470 ),
            QSize ( 640, 530 ),
            [ & ]
            {
                return doc.screen ( offset );
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        panel.activateWindow ();
        QTRY_VERIFY ( panel.isActiveWindow () );
        QTest::keyClick ( &panel, Qt::Key_A );
        QTRY_VERIFY ( visibleAction ( panel, "开始拼接" ) );
        panel.findChild<QCheckBox*> ( "scrollMinimize" )->setChecked ( false );
        panel.findChild<QCheckBox*> ( "scrollAutoCrop" )->setChecked ( false );
        QTest::keyClick ( &panel, Qt::Key_L );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( 0 ), 1800 );
        for ( int n : { 120, 270 } )
        {
            offset = n;
            QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( 0, PageFixture::View + n ), 1800 );
        }
        offset            = 120;
        const auto labels = panel.findChildren<QLabel*> ();
        QTRY_VERIFY (
            std::any_of (
                labels.cbegin (),
                labels.cend (),
                [] ( QLabel* item )
                {
                    return item->text ().contains ( "正在回滚" );
                }
            )
        );
        QTest::keyClick ( &panel, Qt::Key_K );
        QCOMPARE ( panel.result (), doc.page ( 0, PageFixture::View + 120 ) );
        QTest::keyClick ( &panel, Qt::Key_J );
        QCOMPARE ( panel.result (), doc.page ( 120 ) );
        QSignalSpy edited ( &panel, &LongWindow::edit );
        QTest::keyClick ( &panel, Qt::Key_E );
        QTRY_COMPARE ( edited.size (), 1 );
        QCOMPARE ( edited.first ().first ().value<QImage> (), doc.page ( 120 ) );
    }
    void autoScrollWindow ()
    {
        PageFixture doc;
        int         offset = 0, samples = 0;
        auto        screen = [ & ] ()
        {
            ++samples;
            return doc.screen ( offset );
        };
        LongWindow panel ( {}, QRect ( 31, 24, 560, 470 ), QSize ( 640, 530 ), screen );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        auto click = [ & ] ( QString name )
        {
            auto action = visibleAction ( panel, name );
            QVERIFY2 ( action && action->isEnabled (), qPrintable ( name ) );
            action->click ();
        };
        click ( "滚动自动拼接" );
        auto picker = panel.findChild<RegionPreview*> ();
        QVERIFY ( picker && picker->isVisible () );
        QCOMPARE ( picker->area (), QRect ( 31, 24, 560, 470 ) );
        auto x = panel.findChild<QSpinBox*> ( "cropX" );
        QVERIFY ( x );
        x->setValue ( 32 );
        QCOMPARE ( picker->area ().x (), 32 );
        x->setValue ( 31 );
        view ( panel, "scroll-pick" );
        auto minimize = panel.findChild<QCheckBox*> ( "scrollMinimize" );
        QVERIFY ( minimize && minimize->isChecked () );
        minimize->setChecked ( false );
        click ( "开始拼接" );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( 0 ), 1500 );
        for ( int scroll : { 130, 338, 573 } )
        {
            offset = scroll;
            QTRY_COMPARE_WITH_TIMEOUT ( panel.result ().height (), 470 + offset, 1700 );
        }
        view ( panel, "scroll-live" );
        click ( "暂停拼接" );
        int atPause = samples;
        QTest::qWait ( 300 );
        QCOMPARE ( samples, atPause );
        click ( "撤销上次拼接" );
        QCOMPARE ( panel.result (), doc.page ( 0, PageFixture::View + 338 ) );
        offset = 478;
        click ( "继续拼接" );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result ().height (), 470 + offset, 1600 );
        click ( "停止并预览" );
        QVERIFY ( !panel.autoActive () );
        auto stopped = samples;
        QTest::qWait ( 180 );
        QCOMPARE ( stopped, samples );
        view ( panel, "scroll-finished" );
        auto expected = doc.page ( 0, PageFixture::View + 478 );
        QCOMPARE ( panel.result (), expected );
        QSignalSpy spy ( &panel, &LongWindow::action );
        click ( "保存" );
        QCOMPARE ( spy.count (), 1 );
        auto args = spy.takeFirst ();
        QCOMPARE ( args[ 0 ].value<Output> (), Output::Save );
        QString error;
        QVERIFY ( writePicture ( args[ 1 ].value<QImage> (), "scroll-output.png", error ) );
        QCOMPARE ( loadPicture ( "scroll-output.png" ).convertToFormat ( expected.format () ), expected );
        click ( "返回手动模式" );
        QVERIFY ( visibleAction ( panel, "从文件添加" ) );
        click ( "滚动自动拼接" );
        QCOMPARE ( panel.result (), expected );
    }
    void scrollLifecycle ()
    {
        PageFixture doc;
        int         samples = 0;
        QImage      current = doc.screen ( 0 );
        LongWindow  panel (
            doc.page ( 17 ),
            QRect ( 31, 24, 560, 470 ),
            current.size (),
            [ & ]
            {
                ++samples;
                return current;
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        auto click = [ & ] ( QString name )
        {
            auto action = visibleAction ( panel, name );
            QVERIFY2 ( action && action->isEnabled (), qPrintable ( name ) );
            action->click ();
        };
        click ( "滚动自动拼接" );
        click ( "取消选择" );
        QCOMPARE ( panel.result (), doc.page ( 17 ) );
        click ( "滚动自动拼接" );
        click ( "开始拼接" );
        QTRY_VERIFY ( panel.isMinimized () );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result (), doc.page ( 0 ), 1600 );
        current = doc.screen ( 106 );
        QTRY_COMPARE_WITH_TIMEOUT ( panel.result ().height (), 576, 1600 );
        current = doc.screen ( 1300 );
        QTRY_VERIFY_WITH_TIMEOUT ( panel.windowTitle ().contains ( "未接上" ), 1600 );
        panel.showNormal ();
        QTRY_VERIFY ( visibleAction ( panel, "继续拼接" ) );
        current    = doc.screen ( 207 );
        int paused = samples;
        QTest::qWait ( 330 );
        QCOMPARE ( samples, paused );
        panel.finishScroll ();
        QVERIFY ( !panel.autoActive () );
        QCOMPARE ( panel.result (), doc.page ( 0, PageFixture::View + 106 ) );
        click ( "撤销上次拼接" );
        QCOMPARE ( panel.result (), doc.page ( 0 ) );
        click ( "重新选择画面" );
        click ( "取消选择" );
        QCOMPARE ( panel.result (), doc.page ( 0 ) );
        click ( "返回手动模式" );
        QCOMPARE ( panel.result (), doc.page ( 17 ) );
        click ( "滚动自动拼接" );
        click ( "重新选择画面" );
        click ( "开始拼接" );
        panel.reject ();
        int done = samples;
        QTest::qWait ( 440 );
        QCOMPARE ( samples, done );
        QVERIFY ( !panel.autoActive () );
    }
    void pinImageShortcuts ()
    {
        QImage sample ( 280, 144, QImage::Format_ARGB32 );
        sample.fill ( qRgba ( 11, 17, 23, 255 ) );
        sample.setPixel ( 0, 0, qRgba ( 88, 160, 61, 201 ) );
        PinWindow pin ( sample );
        QImage    actual;
        connect (
            &pin,
            &PinWindow::action,
            this,
            [ & ] ( Output op, QImage image )
            {
                if ( op == Output::Copy )
                    actual = image;
            }
        );
        auto check = [ & ] ( Qt::Key key )
        {
            QTest::keyClick ( &pin, key );
            QTest::keyClick ( &pin, Qt::Key_C, Qt::ControlModifier );
            return actual;
        };
        QCOMPARE ( check ( Qt::Key_3 ).pixel ( 279, 0 ), sample.pixel ( 0, 0 ) );
        QCOMPARE ( check ( Qt::Key_4 ).pixel ( 279, 143 ), sample.pixel ( 0, 0 ) );
        QCOMPARE ( check ( Qt::Key_0 ), sample );
        QCOMPARE ( check ( Qt::Key_6 ).pixel ( 0, 0 ), qRgba ( 167, 95, 194, 201 ) );
        QCOMPARE ( check ( Qt::Key_0 ), sample );
        QCOMPARE ( check ( Qt::Key_7 ).pixel ( 0, 0 ), qRgba ( 114, 186, 87, 201 ) );
        QCOMPARE ( check ( Qt::Key_8 ), sample );
        QVERIFY ( check ( Qt::Key_5 ).allGray () );
        QCOMPARE ( check ( Qt::Key_0 ), sample );
        QTest::keyClick ( &pin, Qt::Key_BracketLeft );
        QCOMPARE ( pin.view ().alpha, .9 );
        QTest::keyClick ( &pin, Qt::Key_BracketRight );
        QCOMPARE ( pin.view ().alpha, 1. );
        QTest::keyClick ( &pin, Qt::Key_1, Qt::KeypadModifier );
        QCOMPARE ( check ( Qt::Key_2 ), sample );
    }
    void pinTools ()
    {
        PinWindow pin ( specimen ( 540, 360 ) );
        pin.show ();
        auto z     = pin.zoomLevel ();
        auto wheel = [ & ] ( auto mods )
        {
            QWheelEvent e ( { 110, 120 }, { 110, 120 }, {}, { 0, -120 }, Qt::NoButton, mods, Qt::NoScrollPhase, false );
            qApp->sendEvent ( &pin, &e );
        };
        QTest::keyClick ( &pin, Qt::Key_L );
        QVERIFY ( pin.isLocked () );
        wheel ( Qt::NoModifier );
        QCOMPARE ( pin.zoomLevel (), z );
        QTest::keyClick ( &pin, Qt::Key_L );
        wheel ( Qt::NoModifier );
        QVERIFY ( qAbs ( pin.zoomLevel () - z + .10 ) < .00001 );
        wheel ( Qt::AltModifier );
        QVERIFY ( qAbs ( pin.zoomLevel () - z + .11 ) < .00001 );
        wheel ( Qt::ControlModifier );
        auto pix = pin.grab ().toImage ();
        QVERIFY ( pix.pixelColor ( pix.rect ().center () ).alpha () < 255 );
        QSignalSpy spy ( &pin, &PinWindow::action );
        QTest::keyClick ( &pin, Qt::Key_C, Qt::ControlModifier );
        QCOMPARE ( spy.count (), 1 );
        QTest::keyClick ( &pin, Qt::Key_1 );
        QVERIFY ( pin.height () > pin.width () );
    }
    void historyAndExport ()
    {
        QSettings prefs;
        prefs.setValue ( "history", 2 );
        prefs.setValue ( "folder", QDir::currentPath () );
        auto frame = specimen ( 720, 480 );
        QVERIFY ( remember ( frame ) );
        QVERIFY ( remember ( frame.copy ( 80, 42, 560, 338 ) ) );
        QVERIFY ( remember ( frame.copy ( 90, 67, 500, 270 ) ) );
        QCOMPARE ( historyFiles ().size (), 2 );
        auto    path = QDir::current ().absoluteFilePath ( "saved.png" );
        QString error;
        QVERIFY ( writePicture ( frame, path, error ) );
        QCOMPARE ( loadPicture ( path ).convertToFormat ( frame.format () ), frame );
        QVERIFY ( saveAs ( nullptr, frame, true ) );
        Studio studio ( false );
        studio.show ();
        view ( studio, "home" );
        QVERIFY ( !glyph ( Logo ).pixmap ( 24 ).isNull () );
        studio.resize ( studio.minimumSize () );
        view ( studio, "home-narrow" );
        for ( const auto& caption : { "截图", "贴图", "打开图片", "长截图" } )
        {
            QPushButton* command = nullptr;
            for ( auto candidate : studio.findChildren<QPushButton*> () )
                if ( candidate->text () == caption )
                {
                    command = candidate;
                    break;
                }
            QVERIFY ( command && command->isVisible () );
            const auto keys = command->findChild<QLabel*> ();
            QVERIFY ( keys );
            const int textEdge =
                12 + command->iconSize ().width () + 6 + command->fontMetrics ().horizontalAdvance ( caption );
            QVERIFY2 ( textEdge + 4 <= keys->x (), caption );
            command->setFocus ();
            QCOMPARE ( studio.focusWidget (), static_cast<QWidget*> ( command ) );
        }
        auto copy = findButton ( studio, "复制" );
        QVERIFY ( copy );
        copy->click ();
        QVERIFY ( !qApp->clipboard ()->image ().isNull () );
        auto erase = findButton ( studio, "从历史中移除" );
        QVERIFY ( erase );
        erase->click ();
        QCOMPARE ( historyFiles ().size (), 1 );
        trimHistory ( 0 );
        prefs.setValue ( "history", 0 );
        QVERIFY ( remember ( frame ) );
        QVERIFY ( historyFiles ().isEmpty () );
    }
    void preferences ()
    {
        QSettings ().setValue ( "folder", QDir::currentPath () );
        Studio studio ( false );
        studio.show ();
        auto settings = findButton ( studio, "偏好设置" );
        QVERIFY ( settings );
        settings->click ();
        auto* dlg = studio.findChild<SettingsCenter*> ();
        QVERIFY ( dlg && dlg->isVisible () );
        dlg->showPage ( SettingsCenter::CapturePage );
        QApplication::processEvents ();
        QSpinBox* delayBox = nullptr;
        for ( auto* sb : dlg->findChildren<QSpinBox*> () )
            if ( sb->suffix () == " 秒" )
                delayBox = sb;
        QCheckBox* automatic = nullptr;
        QCheckBox* sync      = nullptr;
        for ( auto* cb : dlg->findChildren<QCheckBox*> () )
        {
            if ( cb->text ().contains ( "自动马赛克预选" ) )
                automatic = cb;
            else if ( cb->text ().contains ( "同步遮盖相同内容" ) )
                sync = cb;
        }
        QVERIFY ( delayBox && automatic && sync );
        delayBox->setValue ( 7 );
        automatic->click ();
        sync->click ();
        QApplication::processEvents ();
        QCOMPARE ( QSettings ().value ( "delay" ).toInt (), 7 );
        QVERIFY ( !QSettings ().value ( "privacy/automatic", true ).toBool () );
        QVERIFY ( !QSettings ().value ( "privacy/sync", true ).toBool () );
        dlg->close ();
        QSettings ().remove ( "privacy" );
    }
    void importedAnnotationPreferences ()
    {
        QImage base ( 930, 570, QImage::Format_RGB32 );
        base.fill ( Qt::white );
        for ( bool enabled : { true, false } )
        {
            const QJsonObject prefs{
                { "Mark.rememberLastToolInPin", enabled },
                { "Mark.rememberLastToolInScreenShot", enabled },
                { "Screenshot.ConfirmOnCloseByKey", enabled }
            };
            QFile raw ( qApp->property ( "storageRoot" ).toString () + "/tools.json" );
            QVERIFY ( raw.open ( QIODevice::WriteOnly ) );
            raw.write ( QJsonDocument ( prefs ).toJson () );
            raw.close ();
            QString error;
            QVERIFY2 ( PixProfile::importFile ( raw.fileName (), error ), qPrintable ( error ) );
            PixProfile::load ();
            if ( enabled )
            {
                Canvas shot ( base );
                QTest::keyClick ( &shot, Qt::Key_A, Qt::ControlModifier );
                QTest::keyClick ( &shot, Qt::Key_3, Qt::ShiftModifier );
                Canvas pin ( base, true );
                pin.setPinEditor ( {} );
                QTest::keyClick ( &pin, Qt::Key_7, Qt::ShiftModifier );
            }
            for ( bool pin : { false, true } )
            {
                Canvas c ( base, pin );
                c.setAttribute ( Qt::WA_DeleteOnClose, false );
                c.resize ( base.size () );
                if ( pin )
                    c.setPinEditor ( {} );
                c.show ();
                QCoreApplication::processEvents ();
                if ( !pin )
                    QTest::keyClick ( &c, Qt::Key_A, Qt::ControlModifier );
                QTest::mousePress ( &c, Qt::LeftButton, {}, QPoint ( 260, 190 ) );
                QTest::mouseMove ( &c, QPoint ( 540, 305 ) );
                QTest::mouseRelease ( &c, Qt::LeftButton, {}, QPoint ( 540, 305 ) );
                QCOMPARE ( c.annotations ().size (), enabled ? 1 : 0 );
                if ( enabled )
                    QCOMPARE ( c.annotations ().first ().tool, pin ? Tool::Mosaic : Tool::Arrow );
                if ( pin )
                    continue;
                int  prompts = 0;
                auto escape  = [ & ] ( QMessageBox::StandardButton answer )
                {
                    QTimer::singleShot (
                        0,
                        &c,
                        [ &prompts, answer ]
                        {
                            if ( auto* box = qobject_cast<QMessageBox*> ( QApplication::activeModalWidget () ) )
                            {
                                ++prompts;
                                box->button ( answer )->click ();
                            }
                        }
                    );
                    QTest::keyClick ( &c, Qt::Key_Escape );
                    QCoreApplication::processEvents ();
                };
                if ( enabled )
                {
                    escape ( QMessageBox::No );
                    QVERIFY ( c.isVisible () );
                }
                escape ( QMessageBox::Yes );
                QCOMPARE ( prompts, enabled ? 2 : 0 );
                QVERIFY ( !c.isVisible () );
            }
        }
        QSettings ().remove ( "annotation" );
        QVERIFY ( QFile::remove ( PixProfile::filePath () ) );
        PixProfile::load ();
    }
    void migratePixPin ()
    {
        QString root = qApp->property ( "storageRoot" ).toString ();
        QFile   raw ( root + "/preferences.json" );
        QVERIFY ( raw.open ( QIODevice::WriteOnly ) );
        QJsonObject fixture;
        auto        put = [ & ] ( QString key, QJsonValue value )
        {
            fixture.insert ( key, QJsonObject{ { "v", value } } );
        };
        put ( "MarkBar.Arrow.PenWidth", 7 );
        put ( "MarkBar.Geometry.PenWidth", 6 );
        put ( "MarkBar.Common.Color", "ff056789" );
        put ( "Action.Pin#s.win", QJsonObject{ { "showOnTray", true }, { "script", "unused" } } );
        for ( const auto action : { "Pin selected file", "Switch pin group" } )
            put (
                QString ( "Action.%1#s.win" ).arg ( action ),
                QJsonObject{ { "shortCut", "" }, { "showOnTray", false }, { "script", "unused" } }
            );
        put ( "Shortcuts/Actions.disableOnGameFullScreen", true );
        put ( "Save.AutoSave.enable", true );
        put ( "Save.AutoSave.saveTypes", 127 );
        put ( "Save.AutoSave.autoCleanupEnabled", true );
        put ( "Save.SaveQuality", 97 );
        put ( "Save.AfterSaveActions", 1 );
        put ( "Screenshot.SaveAndCopy", true );
        put ( "Screenshot.Long Screenshot.AutoCrop", true );
        put ( "unrelated", "ignore" );
        raw.write ( QJsonDocument ( fixture ).toJson () );
        raw.close ();
        QString error;
        QVERIFY2 ( PixProfile::importFile ( raw.fileName (), error ), qPrintable ( error ) );
        PixProfile::load ();
        const auto stored = QJsonDocument ( PixProfile::values () ).toJson ();
        QVERIFY ( !stored.contains ( "unused" ) && !stored.contains ( "ignore" ) );
        for ( const auto action : { "Pin selected file", "Switch pin group" } )
        {
            const auto item  = PixProfile::values ().value ( QString ( "Action.%1#s.win" ).arg ( action ) ).toObject ();
            const auto value = item.value ( "v" ).toObject ();
            QCOMPARE ( value.value ( "shortCut" ), QJsonValue ( "" ) );
            QCOMPARE ( value.value ( "showOnTray" ), QJsonValue ( false ) );
        }
        QVERIFY ( PixProfile::values ().value ( "Shortcuts/Actions.disableOnGameFullScreen" ).toBool () );
        QVERIFY ( PixProfile::copyAfterSave () );
        auto source = specimen ( 720, 480 );
        {
            auto frame = source;
            frame.fill ( QColor ( "#04a9f7" ) );
            Canvas picker ( frame );
            picker.setAttribute ( Qt::WA_DeleteOnClose, false );
            picker.resize ( frame.size () );
            picker.show ();
            localDrag ( picker, { 90, 75 }, { 520, 310 } );
            const auto top = picker.area ().topLeft ();
            QCOMPARE ( top, QPoint ( 90, 75 ) );
            QTest::mouseMove ( &picker, { 215, 147 } );
            QTest::keyClick ( &picker, Qt::Key_P );
            QTest::keyClick ( &picker, Qt::Key_C, Qt::AltModifier );
            QCOMPARE ( qApp->clipboard ()->text (), QString ( "125, 72" ) );
            picker.show ();
            QTest::keyClick ( &picker, Qt::Key_P );
            QTest::mouseMove ( &picker, { 217, 149 } );
            QTest::keyClick ( &picker, Qt::Key_C, Qt::AltModifier );
            QCOMPARE ( qApp->clipboard ()->text (), QString ( "217, 149" ) );
            picker.show ();
            QTest::keyClick ( &picker, Qt::Key_5, Qt::ShiftModifier );
            auto size = picker.findChild<QSpinBox*> ( "markSize" );
            QVERIFY ( size );
            QCOMPARE ( size->maximum (), 75 );
            size->setValue ( 102 );
            QCOMPARE ( size->value (), 75 );
            QTest::keyClick ( &picker, Qt::Key_C );
            QCOMPARE ( qApp->clipboard ()->text (), QString ( "rgb(4, 169, 247)" ) );
            picker.show ();
            QTest::keyClick ( &picker, Qt::Key_Shift );
            QTest::keyClick ( &picker, Qt::Key_C );
            QCOMPARE ( qApp->clipboard ()->text (), QString ( "#04a9f7" ) );
        }
        Canvas c ( source, true );
        c.resize ( 720, 480 );
        c.show ();
        c.setTool ( Tool::Box );
        drag ( c, { 150, 110 }, { 390, 220 } );
        auto output = c.result ();
        QCOMPARE ( output.pixelColor ( 152, 157 ), QColor ( "#056789" ) );
        QCOMPARE ( output.pixelColor ( 154, 157 ), source.pixelColor ( 154, 157 ) );
        auto folder = root + "/exports";
        QSettings ().setValue ( "folder", folder );
        qApp->clipboard ()->clear ();
        QVERIFY ( saveAs ( nullptr, output, true ) );
        QCOMPARE ( qApp->clipboard ()->image ().convertToFormat ( output.format () ), output );
        QVERIFY ( PixProfile::autoSave ( output, error ) );
        QDir saves ( root + "/AstraShot/AutoSave" );
        auto saved = saves.entryList ( { "AstraShot-Auto-*.png" }, QDir::Files );
        QCOMPARE ( saved.size (), 1 );
        QCOMPARE ( loadPicture ( saves.filePath ( saved.first () ) ).convertToFormat ( output.format () ), output );
        QFile old ( saves.filePath ( saved.first () ) ), other ( saves.filePath ( "keep.png" ) );
        QVERIFY ( old.open ( QIODevice::ReadWrite ) );
        QVERIFY ( other.open ( QIODevice::ReadWrite ) );
        for ( auto file : { &old, &other } )
        {
            QVERIFY (
                file->setFileTime ( QDateTime::currentDateTime ().addDays ( -8 ), QFileDevice::FileModificationTime )
            );
            file->close ();
        }
        QVERIFY ( PixProfile::autoSave ( output, error ) );
        QVERIFY ( !old.exists () );
        QVERIFY ( other.exists () );
        QImage rows ( 100, 500, QImage::Format_ARGB32_Premultiplied );
        for ( int y = 0; y < 500; ++y )
            for ( int x = 0; x < 100; ++x )
                rows.setPixel ( x, y, qRgb ( y % 251, y / 2, ( y * 97 + x ) % 255 ) );
        LongWindow join ( rows.copy ( 0, 0, 100, 300 ) );
        join.captured ( rows.copy ( 0, 200, 100, 300 ) );
        QCOMPARE ( join.result (), rows );
        join.captured ( rows.copy ( 0, 140, 100, 300 ) );
        QCOMPARE ( join.result (), rows.copy ( 0, 0, 100, 440 ) );
        QVERIFY ( raw.open ( QIODevice::WriteOnly | QIODevice::Truncate ) );
        raw.write ( "{}" );
        raw.close ();
        QVERIFY ( !PixProfile::importFile ( raw.fileName (), error ) );
        PixProfile::load ();
        QCOMPARE ( QJsonDocument ( PixProfile::values () ).toJson (), stored );
        QVERIFY ( QFile::remove ( PixProfile::filePath () ) );
        PixProfile::load ();
    }
    void shortClips_data ()
    {
        QTest::addColumn<int> ( "format" );
        QTest::addColumn<QString> ( "ext" );
        QTest::newRow ( "silent-mp4" ) << 0 << QString ( "mp4" );
        QTest::newRow ( "silent-gif" ) << 1 << QString ( "gif" );
        QTest::newRow ( "silent-webp" ) << 2 << QString ( "webp" );
    }
    void shortClips ()
    {
        QFETCH ( int, format );
        QFETCH ( QString, ext );
        if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty ()
             || QStandardPaths::findExecutable ( "ffprobe" ).isEmpty () )
            QSKIP ( "FFmpeg and ffprobe needed for synthetic video checks" );
        const auto art = specimen ( 640, 420 );
        int        n   = 0;
        Recorder   dialog (
            QRect ( 32, 38, 576, 345 ),
            art.size (),
            [ & ]
            {
                QImage   frame = art;
                QPainter p ( &frame );
                p.setPen ( Qt::NoPen );
                p.setBrush ( QColor ( "#ff654d" ) );
                p.drawEllipse ( QPoint ( 115 + ( n++ * 17 ) % 400, 172 ), 24, 24 );
                p.end ();
                return frame;
            }
        );
        dialog.setAttribute ( Qt::WA_DeleteOnClose, false );
        QSignalSpy done ( &dialog, &Recorder::fileReady );
        dialog.show ();
        QTRY_VERIFY_WITH_TIMEOUT ( dialog.isRecording (), 1500 );
        auto region = dialog.findChild<RegionPreview*> ();
        QVERIFY ( region && !region->isVisible () );
        QVERIFY ( !dialog.findChild<QComboBox*> ( "videoFormat" ) );
        auto start = findButton ( dialog, "停止录制" );
        QVERIFY ( start );
        view ( dialog, "record-" + ext );
        QTRY_VERIFY_WITH_TIMEOUT ( n >= 10, 3500 );
        auto pause = findButton ( dialog, "暂停" );
        QVERIFY ( pause && pause->isVisible () );
        pause->click ();
        auto paused = n;
        QTest::qWait ( 240 );
        QCOMPARE ( n, paused );
        if ( !format )
            view ( dialog, "record-paused" );
        pause->click ();
        QTRY_VERIFY_WITH_TIMEOUT ( n >= paused + 17, 3500 );
        start->click ();
        QTRY_COMPARE_WITH_TIMEOUT ( done.count (), 1, 8000 );
        const int afterStop = n;
        QVERIFY ( !dialog.isRecording () );
        auto type = dialog.findChild<QComboBox*> ( "replayFormat" );
        auto rate = dialog.findChild<QComboBox*> ( "replayRate" );
        QVERIFY ( type && rate && type->isVisible () && rate->isVisible () );
        type->setCurrentIndex ( type->findData ( format == 2 ? 3 : format ) );
        rate->setCurrentIndex ( rate->findData ( 20 ) );
        const auto path = QDir::current ().absoluteFilePath ( "synthetic." + ext );
        QString    error;
        QVERIFY2 ( dialog.saveTo ( path, error ), qPrintable ( error ) );
        QVERIFY ( QFileInfo ( path ).size () > 100 );
        QCOMPARE ( afterStop, n );
        if ( format == 2 )
        {
            // ffprobe does not report animation frames on several FFmpeg
            // versions. Decode the saved WebP independently through Qt.
            QImageReader reader ( path, "webp" );
            QVERIFY2 ( reader.canRead (), qPrintable ( reader.errorString () ) );
            QVERIFY ( reader.supportsAnimation () );
            const int count = reader.imageCount ();
            QVERIFY ( count >= 14 );
            QCOMPARE ( reader.loopCount (), -1 );
            // The encoder can hold the previous image for a late capture, even
            // at startup. Check the cadence and motion across the entire clip.
            QImage previous;
            int    changes = 0;
            for ( int i = 0; i < count; ++i )
            {
                const auto current = reader.read ();
                QCOMPARE ( current.size (), QSize ( 576, 345 ) );
                QCOMPARE ( reader.nextImageDelay (), 50 );
                if ( i && current != previous )
                    ++changes;
                previous = current;
            }
            QVERIFY2 ( changes >= 8, qPrintable ( QString::number ( changes ) ) );
            return;
        }
        QProcess probe;
        probe.start (
            "ffprobe",
            { "-v",
                "error",
                "-show_entries",
                "stream=codec_name,codec_type,width,height,nb_frames,duration",
                "-of",
                "json",
                path }
        );
        QVERIFY ( probe.waitForFinished ( 8000 ) );
        QCOMPARE ( probe.exitCode (), 0 );
        auto tracks = QJsonDocument::fromJson ( probe.readAllStandardOutput () ).object ()[ "streams" ].toArray ();
        QCOMPARE ( tracks.size (), 1 );
        auto v = tracks.at ( 0 ).toObject ();
        qInfo () << v;
        QCOMPARE ( v[ "codec_type" ].toString (), QString ( "video" ) );
        QCOMPARE ( v[ "codec_name" ].toString (), format ? QString ( "gif" ) : QString ( "h264" ) );
        QCOMPARE ( v[ "width" ].toInt (), 576 );
        QCOMPARE ( v[ "height" ].toInt (), format ? 345 : 346 );
        QVERIFY ( v[ "nb_frames" ].toString ().toInt () >= 14 );
        QVERIFY ( v[ "duration" ].toString ().toDouble () > 0.6 );
    }
    void recorderNarrow ()
    {
        if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty () )
            QSKIP ( "FFmpeg unavailable" );
        auto     art = specimen ( 1920, 1080 );
        Recorder panel (
            {},
            {},
            [ & ]
            {
                return art;
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        auto start = findButton ( panel, "选择画面" );
        QVERIFY ( start );
        start->click ();
        auto length = panel.findChild<QComboBox*> ( "videoLength" );
        QVERIFY ( length && length->findData ( 1800 ) >= 0 );
        length->setCurrentIndex ( length->findData ( 1800 ) );
        auto region = panel.findChild<RegionPreview*> ();
        QVERIFY ( region && region->isVisible () );
        const auto middle = region->rect ().center ();
        QTest::mousePress ( region, Qt::LeftButton, Qt::NoModifier, middle - QPoint ( 84, 52 ) );
        QTest::mouseRelease ( region, Qt::LeftButton, Qt::NoModifier, middle + QPoint ( 84, 52 ) );
        QVERIFY ( art.rect ().contains ( region->area () ) );
        QVERIFY ( region->area ().width () < art.width () );
        panel.resize ( 392, 540 );
        view ( panel, "record-narrow" );
        QVERIFY ( panel.width () <= 392 );
        for ( auto box : panel.findChildren<QComboBox*> () )
        {
            QVERIFY ( box->isVisible () );
            QVERIFY ( box->width () >= box->fontMetrics ().horizontalAdvance ( box->currentText () ) + 28 );
            QVERIFY ( panel.rect ().contains ( QRect ( box->mapTo ( &panel, QPoint () ), box->size () ) ) );
        }
        for ( auto button : panel.findChildren<QPushButton*> () )
            if ( button->isVisible () )
                QVERIFY ( panel.rect ().contains ( QRect ( button->mapTo ( &panel, QPoint () ), button->size () ) ) );
    }
    void encoderDrain ()
    {
        if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty () )
            QSKIP ( "FFmpeg unavailable" );
        QImage       frame ( 640, 360, QImage::Format_RGB32 );
        VideoEncoder encoder ( this );
        QSignalSpy   done ( &encoder, &VideoEncoder::complete );
        QString      error;
        QVERIFY2 ( encoder.start ( frame.rect (), VideoEncoder::Format::Mp4, error, 60, 1920 ), qPrintable ( error ) );
        frame.fill ( Qt::red );
        QVERIFY ( encoder.push ( frame, error ) );
        frame.fill ( Qt::green );
        QVERIFY ( encoder.pushAt ( frame, 30, error ) );
        frame.fill ( Qt::blue );
        QVERIFY ( encoder.pushAt ( frame, 61, error ) );
        // No event processing so far. The last (blue) frame is still queued.
        qInfo () << "frames pending at stop" << encoder.backlog ();
        QVERIFY ( encoder.backlog () > 0 );
        encoder.finalize ();
        QTRY_COMPARE_WITH_TIMEOUT ( done.count (), 1, 15000 );
        QVERIFY2 ( done.at ( 0 ).first ().toString ().isEmpty (), qPrintable ( done.at ( 0 ).first ().toString () ) );
        QCOMPARE ( encoder.backlog (), 0 );
        const auto path = QDir::current ().absoluteFilePath ( "queue-tail.mp4" );
        QVERIFY2 ( encoder.save ( path, error ), qPrintable ( error ) );
        QProcess decode;
        decode.start (
            "ffmpeg",
            { "-v",
                "error",
                "-i",
                path,
                "-vf",
                "scale=1:1:flags=area",
                "-pix_fmt",
                "rgb24",
                "-f",
                "rawvideo",
                "pipe:1" }
        );
        QVERIFY ( decode.waitForFinished ( 15000 ) );
        QCOMPARE ( decode.exitCode (), 0 );
        auto pixels = decode.readAllStandardOutput ();
        QCOMPARE ( pixels.size (), 61 * 3 );
        for ( int i = 0; i < 61; ++i )
        {
            int channel = i < 29 ? 0 : i < 60 ? 1 : 2;
            QVERIFY ( uchar ( pixels[ i * 3 + channel ] ) > 210 );
        }
    }
    void resumeWhileEncoderFull ()
    {
        if ( VideoEncoder::executable ().isEmpty () )
            QSKIP ( "FFmpeg required" );
        const auto oldRate = PixProfile::values ().value ( "PixMovie.record.fps" );
        PixProfile::setValue ( "PixMovie.record.fps", 60, false );
        QImage frame ( 1280, 720, QImage::Format_RGB32 );
        frame.fill ( QColor ( "#da3124" ) );
        int      reads = 0;
        Recorder panel (
            frame.rect (),
            frame.size (),
            [ & ]
            {
                ++reads;
                return frame;
            }
        );
        PixProfile::setValue ( "PixMovie.record.fps", oldRate, false );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        QSignalSpy ready ( &panel, &Recorder::fileReady );
        panel.startSelection ();
        QVERIFY ( panel.isRecording () );
        auto* video = panel.findChild<VideoEncoder*> ();
        QVERIFY ( video && video->rate () == 60 );

        // Without processing pipe notifications, fill the real encoder and
        // hold the last few frames. No timer can run after resuming either.
        QString error;
        while ( video->writable () && video->count () < 60 )
            QVERIFY2 ( video->push ( frame, error ), qPrintable ( error ) );
        QVERIFY ( !video->writable () );
        QTest::qSleep ( ( video->count () + 2 ) * 1000 / video->rate () );
        auto* pause = findButton ( panel, "暂停" );
        QVERIFY ( pause );
        pause->click ();
        QCOMPARE ( pause->text (), QStringLiteral ( "继续" ) );
        const int boundary = video->count ();
        const int before   = reads;
        frame.fill ( QColor ( "#25b951" ) );
        pause->click ();
        QTest::qSleep ( 125 );
        panel.stop ();
        const int frames = video->count ();
        QVERIFY ( frames > boundary + 4 );
        QCOMPARE ( reads, before + 1 );
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 15000 );
        QProcess decode;
        decode.start (
            VideoEncoder::executable (),
            { "-v",
                "error",
                "-i",
                video->playbackFile (),
                "-vf",
                "scale=1:1:flags=area",
                "-pix_fmt",
                "rgb24",
                "-f",
                "rawvideo",
                "pipe:1" }
        );
        QVERIFY ( decode.waitForFinished ( 15000 ) );
        QCOMPARE ( decode.exitCode (), 0 );
        const auto pixels = decode.readAllStandardOutput ();
        QCOMPARE ( pixels.size (), frames * 3 );
        for ( int i = 0; i < frames; ++i )
        {
            const int red = uchar ( pixels[ i * 3 ] ), green = uchar ( pixels[ i * 3 + 1 ] );
            QVERIFY ( i < boundary ? red > 170 && green < 82 : red < 90 && green > 145 );
        }
    }
    void recordingRates_data ()
    {
        QTest::addColumn<int> ( "fps" );
        QTest::addColumn<int> ( "runningMs" );
        QTest::newRow ( "mp4-30" ) << 30 << 970;
        QTest::newRow ( "mp4-60" ) << 60 << 1060;
        if ( qEnvironmentVariableIsSet ( "ASTRASHOT_TEST_LONG_RECORD" ) )
            QTest::newRow ( "over-one-minute" ) << 30 << 62100;
    }
    void recordingRates ()
    {
        QFETCH ( int, fps );
        QFETCH ( int, runningMs );
        if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty ()
             || QStandardPaths::findExecutable ( "ffprobe" ).isEmpty () )
            QSKIP ( "FFmpeg and ffprobe required" );
        const bool  extended = runningMs > 60000;
        const QSize source   = extended ? QSize ( 320, 180 ) : QSize ( 1280, 720 );
        int         reads    = 0;
        QColor      fill     = "#da3124";
        // The first frame is captured synchronously inside the button click.
        // Include its generation and conversion, but exclude preview and setup.
        QElapsedTimer active;
        const auto    previousRate = PixProfile::values ().value ( "PixMovie.record.fps" );
        PixProfile::setValue ( "PixMovie.record.fps", fps, false );
        Recorder panel (
            {},
            {},
            [ & ]
            {
                if ( reads && !active.isValid () )
                    active.start ();
                QImage frame ( source, QImage::Format_RGB32 );
                frame.fill ( fill );
                ++reads;
                QPainter p ( &frame );
                p.fillRect ( ( reads * 9 ) % source.width (), 0, 8, source.height (), Qt::white );
                p.end ();
                return frame;
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        qApp->processEvents ();
        PixProfile::setValue ( "PixMovie.record.fps", previousRate, false );
        auto length = panel.findChild<QComboBox*> ( "videoLength" );
        auto delay  = panel.findChild<QComboBox*> ( "videoDelay" );
        QVERIFY ( length && delay );
        QVERIFY ( !panel.findChild<QComboBox*> ( "replayRate" ) );
        QVERIFY ( !panel.findChild<QComboBox*> ( "replayEdge" ) );
        QCOMPARE ( length->currentData ().toInt (), 60 );
        length->setCurrentIndex ( length->findData ( 180 ) );
        delay->setCurrentIndex ( delay->findData ( 0 ) );
        auto start = findButton ( panel, "选择画面" );
        QVERIFY ( start );
        start->click ();
        QSignalSpy ready ( &panel, &Recorder::fileReady );
        auto       run = [] ( int ms )
        {
            QEventLoop events;
            QTimer::singleShot ( ms, Qt::PreciseTimer, &events, &QEventLoop::quit );
            events.exec ();
        };
        start->click ();
        QVERIFY ( panel.isRecording () );
        QVERIFY ( active.isValid () );
        run ( 390 );
        if ( fps == 60 )
            view ( panel, "record-active" );
        auto pause = findButton ( panel, "暂停" );
        QVERIFY ( pause );
        const auto first = active.nsecsElapsed ();
        QTest::keyClick ( &panel, Qt::Key_Space );
        QCOMPARE ( pause->text (), QString ( "继续" ) );
        const int held = reads;
        fill           = Qt::blue;
        run ( 365 );
        QCOMPARE ( reads, held );
        fill = QColor ( "#25b951" );
        active.invalidate ();
        pause->click ();
        if ( !active.isValid () )
            active.start ();
        // A delayed first timer after resuming must not extend the pre-pause frame.
        const int stall = fps == 60 ? 125 : 0;
        if ( stall )
            QTest::qSleep ( stall );
        run ( runningMs - 390 - stall );
        // Deliberately block the GUI once. The final intervals must be
        // included even when Stop arrives before the next timer callback.
        QTest::qSleep ( 125 );
        const int  lastRead = reads;
        const auto activeNs = first + active.nsecsElapsed ();
        if ( fps == 60 )
            pause->click ();
        panel.stop ();
        QVERIFY ( !panel.isRecording () );
        panel.reject (); // an accidental Escape during finalisation
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 15000 );
        QCOMPARE ( reads, lastRead );
        auto rate = panel.findChild<QComboBox*> ( "replayRate" );
        auto edge = panel.findChild<QComboBox*> ( "replayEdge" );
        QVERIFY ( rate && edge && rate->isVisible () && edge->isVisible () );
        QCOMPARE ( rate->currentData ().toInt (), 0 );
        QCOMPARE ( edge->currentData ().toInt (), 0 );
        edge->setCurrentIndex ( edge->findData ( 960 ) );
        QCOMPARE ( edge->currentData ().toInt (), 960 );
        const auto path =
            QDir::current ().absoluteFilePath ( QString ( "timeline-%1.mp4" ).arg ( extended ? 0 : fps ) );
        QString error;
        QVERIFY2 ( panel.saveTo ( path, error ), qPrintable ( error ) );
        QProcess probe;
        probe.start (
            "ffprobe",
            { "-v",
                "error",
                "-show_entries",
                "stream=codec_name,codec_type,width,height,nb_frames,duration,avg_frame_rate,time_base,duration_ts",
                "-of",
                "json",
                path }
        );
        QVERIFY ( probe.waitForFinished ( 10000 ) );
        QCOMPARE ( probe.exitCode (), 0 );
        auto tracks = QJsonDocument::fromJson ( probe.readAllStandardOutput () ).object ()[ "streams" ].toArray ();
        QCOMPARE ( tracks.size (), 1 );
        auto v = tracks.first ().toObject ();
        QCOMPARE ( v[ "codec_type" ].toString (), QString ( "video" ) );
        QCOMPARE ( v[ "codec_name" ].toString (), QString ( "h264" ) );
        QCOMPARE ( v[ "avg_frame_rate" ].toString (), QString ( "%1/1" ).arg ( fps ) );
        QCOMPARE ( v[ "width" ].toInt (), extended ? 320 : 960 );
        QCOMPARE ( v[ "height" ].toInt (), extended ? 180 : 540 );
        const int    frames  = v[ "nb_frames" ].toString ().toInt ();
        const double seconds = v[ "duration" ].toString ().toDouble ();
        qInfo () << "source reads (excluding preview)" << reads - 1 << "active seconds" << activeNs / 1.e9 << v;
        QCOMPARE ( v[ "time_base" ].toString (), QString ( "1/24000" ) );
        QCOMPARE ( v[ "duration_ts" ].toInteger () * fps, qint64 ( frames ) * 24000 );
        QVERIFY ( qAbs ( seconds * fps - frames ) < 0.001 );
        // One partial interval, plus button dispatch.
        QVERIFY ( qAbs ( seconds - activeNs / 1.e9 ) < 1. / fps + 0.025 );
        if ( extended )
            QVERIFY ( seconds > 60. );
        QProcess decode;
        decode.start (
            "ffmpeg",
            { "-v",
                "error",
                "-i",
                path,
                "-vf",
                "scale=1:1:flags=area",
                "-pix_fmt",
                "rgb24",
                "-f",
                "rawvideo",
                "pipe:1" }
        );
        QVERIFY ( decode.waitForFinished ( 15000 ) );
        QCOMPARE ( decode.exitCode (), 0 );
        const auto pixels = decode.readAllStandardOutput ();
        QCOMPARE ( pixels.size (), frames * 3 );
        int reds = 0;
        for ( int i = 0; i < frames; ++i )
        {
            auto r = uchar ( pixels[ 3 * i ] ), g = uchar ( pixels[ 3 * i + 1 ] ), b = uchar ( pixels[ 3 * i + 2 ] );
            QVERIFY ( b < qMax ( r, g ) ); // the blue pause image must never appear
            if ( r > g )
            {
                QCOMPARE ( reds, i );
                ++reds;
            }
        }
        qInfo () << "pause seconds" << first / 1.e9 << "decoded transition" << reds / double ( fps );
        QVERIFY ( qAbs ( reds / double ( fps ) - first / 1.e9 ) < 1. / fps + 0.045 );
        QVERIFY ( reds < frames - 2 );
    }
    void countdownAndStop ()
    {
        if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty () )
            QSKIP ( "FFmpeg unavailable" );
        auto     art   = specimen ( 320, 200 );
        int      reads = 0;
        Recorder panel (
            {},
            {},
            [ & ]
            {
                ++reads;
                return art;
            }
        );
        panel.setAttribute ( Qt::WA_DeleteOnClose, false );
        panel.show ();
        auto start = findButton ( panel, "选择画面" );
        QVERIFY ( start );
        view ( panel, "record-start" );
        start->click ();
        QSignalSpy ready ( &panel, &Recorder::fileReady );
        start->click ();
        QTest::qWait ( 120 );
        QCOMPARE ( reads, 1 );
        QVERIFY ( !panel.isRecording () );
        QTRY_VERIFY_WITH_TIMEOUT ( panel.isRecording () && reads >= 3, 5000 );
        panel.stop ();
        QTRY_COMPARE_WITH_TIMEOUT ( ready.count (), 1, 8000 );
        view ( panel, "record-ready" );
        QString error;
        QVERIFY ( !panel.saveTo ( QDir::current ().filePath ( "missing-folder/video.mp4" ), error ) );
        QVERIFY ( !error.isEmpty () );
        QVERIFY (
            panel.saveTo ( QDir ( qApp->property ( "storageRoot" ).toString () ).filePath ( "retry.mp4" ), error )
        );
    }
    void cancelVideo ()
    {
        if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty () )
            QSKIP ( "FFmpeg unavailable" );
        for ( bool duringCountdown : { true, false } )
        {
            QImage             frame   = specimen ( 320, 200 );
            int                samples = 0;
            QPointer<Recorder> dialog  = new Recorder (
                {},
                {},
                [ & ]
                {
                    ++samples;
                    return frame;
                }
            );
            dialog->show ();
            auto delay = dialog->findChild<QComboBox*> ( "videoDelay" );
            delay->setCurrentIndex ( duringCountdown ? 0 : 2 );
            auto start = findButton ( *dialog, "选择画面" );
            QVERIFY ( start );
            start->click ();
            start->click ();
            if ( duringCountdown )
            {
                QVERIFY ( !dialog->isRecording () );
                QCOMPARE ( samples, 1 );
            }
            else
            {
                QTRY_VERIFY_WITH_TIMEOUT ( samples > 2, 2000 );
            }
            QSignalSpy ready ( dialog, &Recorder::fileReady );
            auto       cancel = findButton ( *dialog, "取消" );
            QVERIFY ( cancel );
            cancel->click ();
            QTRY_VERIFY_WITH_TIMEOUT ( dialog.isNull (), 2000 );
            QCOMPARE ( ready.count (), 0 );
        }
    }
    void localOcr ()
    {
        if ( QStandardPaths::findExecutable ( "tesseract" ).isEmpty () )
            QSKIP ( "Tesseract unavailable" );
        QImage sample ( 820, 200, QImage::Format_RGB32 );
        sample.fill ( Qt::white );
        QPainter p ( &sample );
        QFont    f = qApp->font ();
        f.setPixelSize ( 59 );
        p.setFont ( f );
        p.setPen ( Qt::black );
        p.drawText ( 30, 75, "本地文字识别" );
        p.drawText ( 30, 159, "SCREEN TEST 2026" );
        p.end ();
        QWidget host;
        recognize ( sample, &host );
        auto edit = host.findChild<QPlainTextEdit*> ();
        QVERIFY ( edit );
        QTRY_VERIFY_WITH_TIMEOUT ( !edit->toPlainText ().isEmpty (), 15000 );
        auto result = edit->toPlainText ().remove ( ' ' );
        qInfo () << result;
        QVERIFY ( result.contains ( "TEST2026" ) );
        QVERIFY ( result.contains ( "文字" ) );
    }
};

int main ( int argc, char** argv )
{
    QApplication app ( argc, argv );
    app.setApplicationName ( "TestShot" );
    app.setOrganizationName ( "TestSuite" );
    QTemporaryDir temp ( QDir::current ().absoluteFilePath ( "offline-XXXXXX" ) );
    if ( !temp.isValid () )
        return 2;
    app.setProperty ( "storageRoot", temp.path () );
    QSettings::setDefaultFormat ( QSettings::IniFormat );
    QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, temp.path () );
#ifdef Q_OS_WIN
    qputenv ( "QT_QPA_FONTDIR", temp.path ().toUtf8 () );
    const QString systemFonts = qEnvironmentVariable ( "WINDIR" ) + "/Fonts/";
    QFontDatabase::addApplicationFont ( systemFonts + "msyh.ttc" );
    QFontDatabase::addApplicationFont ( systemFonts + "msyhbd.ttc" );
#endif
    theme ();
    Offline tests;
    return QTest::qExec ( &tests, argc, argv );
}
#include "tests.moc"
