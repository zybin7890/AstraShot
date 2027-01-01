// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "collage.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>

namespace
{
QImage solid ( int width, int height, QColor color )
{
    QImage image ( width, height, QImage::Format_ARGB32_Premultiplied );
    image.fill ( color );
    return image;
}
struct Session
{
    Collage dialog;
    QImage  result;
    Output  request  = Output::Copy;
    int     captures = 0;
    Session ()
    {
        dialog.setAttribute ( Qt::WA_DeleteOnClose, false );
        QObject::connect (
            &dialog,
            &Collage::action,
            &dialog,
            [ this ] ( Output op, QImage image )
            {
                request = op;
                result  = image;
            }
        );
        QObject::connect (
            &dialog,
            &Collage::captureRequested,
            &dialog,
            [ this ]
            {
                ++captures;
            }
        );
        // Use a known preview viewport for the coordinate-based drag tests.
        dialog.resize ( 1120, 720 );
        dialog.show ();
        dialog.activateWindow ();
        QTest::qWait ( 30 );
    }
    QPushButton* button ( const QString& name )
    {
        for ( auto b : dialog.findChildren<QPushButton*> () )
            if ( b->text () == name || b->accessibleName () == name )
                return b;
        qFatal ( "Cannot find button %s", qPrintable ( name ) );
    }
    QCheckBox* check ( const QString& title )
    {
        for ( auto b : dialog.findChildren<QCheckBox*> () )
            if ( b->text () == title )
                return b;
        qFatal ( "Cannot find checkbox %s", qPrintable ( title ) );
    }
    QSpinBox* spin ( const QString& name )
    {
        return dialog.findChild<QSpinBox*> ( name );
    }
    QWidget* preview ()
    {
        return dialog.findChild<QWidget*> ( "collagePreview" );
    }
    void drag ( QPoint from, QPoint to, Qt::KeyboardModifiers modifiers = {} )
    {
        auto area = preview ();
        QTest::mousePress ( area, Qt::LeftButton, modifiers, from );
        QMouseEvent move ( QEvent::MouseMove, to, area->mapToGlobal ( to ), Qt::NoButton, Qt::LeftButton, modifiers );
        QApplication::sendEvent ( area, &move );
        QTest::mouseRelease ( area, Qt::LeftButton, modifiers, to );
        QTest::qWait ( 20 );
    }
    QListWidget* list ()
    {
        return dialog.findChild<QListWidget*> ( "layers" );
    }
    QImage output ( const QString& buttonName = "复制拼图" )
    {
        result = {};
        button ( buttonName )->click ();
        return result;
    }
};
} // namespace
class CollageTests final : public QObject
{
    Q_OBJECT
private slots:
    void layoutAndBackground ()
    {
        Session s;
        QVERIFY ( !s.button ( "复制拼图" )->isEnabled () );
        s.dialog.addImage ( solid ( 4, 2, Qt::red ), "红" );
        s.dialog.addImage ( solid ( 2, 4, Qt::blue ), "蓝" );
        s.spin ( "spacing" )->setValue ( 3 );
        s.spin ( "margin" )->setValue ( 2 );
        QImage expected = solid ( 8, 13, Qt::transparent );
        {
            QPainter p ( &expected );
            p.fillRect ( 2, 2, 4, 2, Qt::red );
            p.fillRect ( 3, 7, 2, 4, Qt::blue );
        }
        QCOMPARE ( s.output (), expected );
        QCOMPARE ( s.request, Output::Copy );
        s.button ( "放大" )->click ();
        s.button ( "图片列表" )->click ();
        s.button ( "拼接设置" )->click ();
        QCOMPARE ( s.output ( "贴图" ), expected );
        QCOMPARE ( s.request, Output::Pin );
        s.button ( "横向" )->click ();
        QVERIFY ( !s.button ( "撤销" )->isEnabled () );
        s.dialog.findChild<QComboBox*> ( "alignment" )->setCurrentIndex ( 2 );
        s.dialog.findChild<QComboBox*> ( "background" )->setCurrentIndex ( 2 );
        auto row = s.output ( "保存…" );
        QCOMPARE ( s.request, Output::Save );
        QCOMPARE ( row.size (), QSize ( 13, 8 ) );
        QCOMPARE ( row.pixelColor ( 2, 2 ), QColor ( Qt::white ) );
        QCOMPARE ( row.pixelColor ( 2, 4 ), QColor ( Qt::red ) );
        QCOMPARE ( row.pixelColor ( 9, 2 ), QColor ( Qt::blue ) );
        s.dialog.findChild<QComboBox*> ( "background" )->setCurrentIndex ( 1 );
        QCOMPARE ( s.output ().pixelColor ( 0, 0 ), QColor ( 127, 0, 127 ) );
        s.check ( "分别设置四边" )->click ();
        for ( int i = 0; i < 4; ++i )
            s.spin ( "side" + QString::number ( i ) )->setValue ( i + 1 );
        QCOMPARE ( s.output ().size (), QSize ( 13, 10 ) );
    }
    void aspectAndReorder ()
    {
        Session s;
        s.dialog.addImage ( solid ( 100, 50, Qt::red ) );
        s.dialog.addImage ( solid ( 100, 50, Qt::blue ) );
        s.check ( "固定宽度" )->click ();
        s.spin ( "canvasWidth" )->setValue ( 150 );
        QCOMPARE ( s.output ().size (), QSize ( 150, 150 ) );
        s.check ( "固定高度" )->click ();
        s.button ( "锁定画布宽高比" )->click ();
        s.spin ( "canvasHeight" )->setValue ( 222 );
        QCOMPARE ( s.output ().size (), QSize ( 222, 222 ) );
        s.button ( "上移" )->click ();
        QCOMPARE ( s.output ().pixelColor ( 1, 1 ), QColor ( Qt::blue ) );
        s.button ( "撤销" )->click ();
        QCOMPARE ( s.output ().pixelColor ( 1, 1 ), QColor ( Qt::red ) );
        s.button ( "重做" )->click ();
        QCOMPARE ( s.output ().pixelColor ( 1, 1 ), QColor ( Qt::blue ) );
        s.list ()->setCurrentRow ( 0 );
        QTest::keyClick ( s.list (), Qt::Key_Delete );
        QCOMPARE ( s.list ()->count (), 1 );
        QCOMPARE ( s.output ().pixelColor ( 111, 111 ), QColor ( Qt::red ) );
        QTest::keyClick ( &s.dialog, Qt::Key_D, Qt::AltModifier );
        QCOMPARE ( s.captures, 1 );
    }
    void dynamicGaps ()
    {
        Session s;
        for ( auto color : { Qt::red, Qt::green, Qt::blue } )
            s.dialog.addImage ( solid ( 100, 40, color ) );
        s.check ( "逐个调整" )->click ();
        QTest::qWait ( 25 );
        auto       area  = s.preview ();
        const auto first = area->rect ().center () - QPoint ( 0, 40 );
        s.drag ( first, first + QPoint ( 0, 32 ) );
        auto image = s.output ();
        QCOMPARE ( image.size (), QSize ( 100, 136 ) );
        QCOMPARE ( image.pixelColor ( 7, 55 ).alpha (), 0 );
        QCOMPARE ( image.pixelColor ( 7, 56 ), QColor ( Qt::green ) );
        QCOMPARE ( image.pixelColor ( 7, 96 ), QColor ( Qt::blue ) );
        s.button ( "撤销" )->click ();
        QCOMPARE ( s.output ().size (), QSize ( 100, 120 ) );
    }
    void freeLayers ()
    {
        Session s;
        s.dialog.addImage ( solid ( 80, 60, Qt::red ) );
        s.dialog.addImage ( solid ( 80, 60, Qt::blue ) );
        s.button ( "自由" )->click ();
        QTest::qWait ( 25 );
        auto       area   = s.preview ();
        const auto center = area->rect ().center ();
        s.drag ( center + QPoint ( 80, 0 ), center );
        auto image = s.output ();
        QCOMPARE ( image.size (), QSize ( 160, 60 ) );
        QCOMPARE ( image.pixelColor ( 60, 20 ), QColor ( Qt::red ) );
        QCOMPARE ( image.pixelColor ( 103, 20 ), QColor ( Qt::blue ) );
        QCOMPARE ( image.pixelColor ( 130, 20 ).alpha (), 0 );
        s.button ( "上移" )->click ();
        QCOMPARE ( s.output ().pixelColor ( 60, 20 ), QColor ( Qt::blue ) );
        s.button ( "自动排列" )->click ();
        QTest::qWait ( 20 );
        s.drag ( center + QPoint ( 0, 60 ), center - QPoint ( 80, 0 ) );
        image = s.output ();
        QCOMPARE ( image.pixelColor ( 10, 15 ), QColor ( Qt::blue ) );
        QCOMPARE ( image.pixelColor ( 41, 15 ).alpha (), 0 );
        QCOMPARE ( image.pixelColor ( 10, 31 ).alpha (), 0 );
        QCOMPARE ( image.pixelColor ( 90, 40 ), QColor ( Qt::red ) );
    }
    void snapAndMultiSelect ()
    {
        Session s;
        s.dialog.addImage ( solid ( 80, 60, Qt::red ) );
        s.dialog.addImage ( solid ( 80, 60, Qt::blue ) );
        s.button ( "自由" )->click ();
        QTest::qWait ( 25 );
        const auto center = s.preview ()->rect ().center ();
        const auto from   = center + QPoint ( 80, 0 );
        s.drag ( from, from - QPoint ( 4, 0 ) );
        QCOMPARE ( s.output ().pixelColor ( 159, 30 ), QColor ( Qt::blue ) );
        s.drag ( from, from - QPoint ( 4, 0 ), Qt::ControlModifier );
        QCOMPARE ( s.output ().pixelColor ( 157, 30 ), QColor ( Qt::blue ) );
        QCOMPARE ( s.output ().pixelColor ( 158, 30 ).alpha (), 0 );
        s.drag ( center - QPoint ( 180, 78 ), center + QPoint ( 174, 68 ) );
        QCOMPARE ( s.list ()->selectedItems ().count (), 2 );
        s.drag ( center - QPoint ( 80, 0 ), center - QPoint ( 80, -30 ) );
        const auto moved = s.output ();
        QCOMPARE ( moved.size (), QSize ( 160, 75 ) );
        QCOMPARE ( moved.pixelColor ( 7, 0 ).alpha (), 0 );
        QCOMPARE ( moved.pixelColor ( 7, 15 ), QColor ( Qt::red ) );
        QCOMPARE ( moved.pixelColor ( 91, 15 ), QColor ( Qt::blue ) );
    }
    void dropAndExit ()
    {
        QTemporaryDir temporary;
        QVERIFY ( temporary.isValid () );
        const auto path   = temporary.filePath ( "图片 1.png" );
        auto       sample = solid ( 72, 44, Qt::cyan );
        QVERIFY ( sample.save ( path ) );
        Session   s;
        QMimeData mime;
        mime.setUrls ( { QUrl::fromLocalFile ( path ) } );
        QDragEnterEvent enter ( QPoint ( 5, 5 ), Qt::CopyAction, &mime, Qt::LeftButton, {} );
        QApplication::sendEvent ( &s.dialog, &enter );
        QVERIFY ( enter.isAccepted () );
        QDropEvent drop ( QPointF ( 5, 5 ), Qt::CopyAction, &mime, Qt::LeftButton, {} );
        QApplication::sendEvent ( &s.dialog, &drop );
        QVERIFY ( drop.isAccepted () );
        QCOMPARE ( s.output (), sample );
        s.dialog.outputFinished ( Output::Copy, true );
        QVERIFY ( s.dialog.isVisible () );
        auto menu = s.dialog.findChild<QMenu*> ();
        QVERIFY ( menu );
        menu->actions ().first ()->setChecked ( true );
        s.dialog.outputFinished ( Output::Save, false );
        QVERIFY ( s.dialog.isVisible () );
        s.dialog.outputFinished ( Output::Save, true );
        QVERIFY ( !s.dialog.isVisible () );
        s.dialog.show ();
        QCOMPARE ( s.output ( "进入编辑" ), sample );
        QCOMPARE ( s.request, Output::Edit );
        QVERIFY ( !s.dialog.isVisible () );
    }
    void tallImages ()
    {
        Session s;
        s.dialog.addImage ( solid ( 5, 23000, Qt::red ) );
        s.dialog.addImage ( solid ( 5, 17000, Qt::blue ) );
        QVERIFY ( !s.button ( "复制拼图" )->isEnabled () );
        QVERIFY ( !s.button ( "进入编辑" )->isEnabled () );
        const auto image = s.output ( "保存…" );
        QCOMPARE ( image.size (), QSize ( 5, 40000 ) );
        QTemporaryDir directory;
        QVERIFY ( directory.isValid () );
        const auto path = directory.filePath ( "tall.png" );
        QString    error;
        QVERIFY2 ( writePicture ( image, path, error ), qPrintable ( error ) );
        const auto saved = loadPicture ( path );
        QCOMPARE ( saved.size (), image.size () );
        for ( int y : { 0, 16383, 16384, 22999, 23000, 32767, 32768, 39999 } )
            QCOMPARE ( saved.pixelColor ( 2, y ), QColor ( y < 23000 ? Qt::red : Qt::blue ) );
    }
    void paste ()
    {
        if ( QApplication::platformName () != "offscreen" )
            QSKIP ( "The clipboard test requires Qt's process-local offscreen platform." );
        Session s;
        auto    image = solid ( 35, 27, Qt::magenta );
        QApplication::clipboard ()->setImage ( image );
        QTest::keyClick ( &s.dialog, Qt::Key_V, Qt::ControlModifier );
        QCOMPARE ( s.output (), image );
        s.list ()->selectAll ();
        QTest::keyClick ( &s.dialog, Qt::Key_Backspace );
        QCOMPARE ( s.list ()->count (), 0 );
    }
};
QTEST_MAIN ( CollageTests )
#include "collage_tests.moc"
