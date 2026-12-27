#include "studio.h"
#include "profile.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QDir>
#include <QFontDatabase>
#include <QImage>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

class Pins final : public QObject
{
    Q_OBJECT
    static QPushButton* buttonNamed ( QWidget* w, const QString& name )
    {
        for ( auto b : w->findChildren<QPushButton*> () )
            if ( b->text ().startsWith ( name ) || b->toolTip () == name )
                return b;
        return nullptr;
    }
    static void capture ( QWidget& pin, const QString& name )
    {
        const QString path = qEnvironmentVariable ( "ASTRASHOT_TEST_PINS" );
        if ( !path.isEmpty () )
            QVERIFY ( pin.grab ().save ( QDir ( path ).filePath ( name + ".png" ) ) );
    }
    static PinWindow* visiblePin ()
    {
        for ( auto window : qApp->topLevelWidgets () )
        {
            auto pin = qobject_cast<PinWindow*> ( window );
            if ( pin && pin->isVisible () )
                return pin;
        }
        return nullptr;
    }
private slots:
    void parse ()
    {
        auto words = readPinWords (
            "level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n"
            "4\t1\t1\t1\t1\t0\t0\t0\t230\t24\t-1\t\n"
            "5\t1\t1\t1\t1\t1\t5\t2\t28\t16\t94\t冰\n"
            "5\t1\t1\t1\t1\t2\t38\t2\t28\t16\t93\t川\n"
            "5\t1\t1\t1\t2\t1\t3\t19\t60\t16\t96\tNorth\n"
            "5\t1\t1\t1\t2\t2\t70\t19\t50\t16\t94\tBay\n"
            "5\t1\t1\t1\t2\t3\t129\t19\t50\t16\t94\toutside\n",
            { 125, 36 }
        );
        QCOMPARE ( words.size (), 4 );
        QCOMPARE ( textRange ( words, 3, 0 ), QStringLiteral ( "冰川\nNorth Bay" ) );
        QCOMPARE ( textRange ( words, 1, 2 ), QStringLiteral ( "川\nNorth" ) );
        QCOMPARE ( textRange ( words, -1, 0 ), QString () );
        QCOMPARE ( wordAt ( words, { 48, 9 } ), 1 );
        QCOMPARE ( wordAt ( words, { 67, 20 } ), -1 );
        QCOMPARE ( wordAt ( words, { 67, 20 }, 4 ), 1 );
        QCOMPARE ( wordAt ( words, { 67, 26 }, 4 ), 3 );
    }
    void renameActions ()
    {
        QImage image ( 260, 130, QImage::Format_RGB32 );
        image.fill ( Qt::white );
        PinWindow pin ( image );
        pin.setCaption ( "初始名称" );
        pin.show ();
        for ( int step = 0; step < 3; ++step )
        {
            bool seen = false;
            QTimer::singleShot (
                0,
                &pin,
                [ & ]
                {
                    auto* dialog = qobject_cast<QDialog*> ( QApplication::activeModalWidget () );
                    QVERIFY ( dialog );
                    auto cleanup = qScopeGuard (
                        [ dialog ]
                        {
                            if ( dialog->isVisible () )
                                dialog->reject ();
                        }
                    );
                    QVERIFY ( qobject_cast<QInputDialog*> ( dialog ) );
                    seen        = true;
                    auto* field = dialog->findChild<QLineEdit*> ();
                    auto* row   = dialog->findChild<QDialogButtonBox*> ();
                    QVERIFY ( field && row );
                    auto* ok     = row->button ( QDialogButtonBox::Ok );
                    auto* cancel = row->button ( QDialogButtonBox::Cancel );
                    QVERIFY ( ok && cancel );
                    QVERIFY ( field->width () >= 336 );
                    QCOMPARE ( field->text (), pin.caption () );
                    QCOMPARE ( ok->text (), QStringLiteral ( "重命名" ) );
                    QCOMPARE ( cancel->text (), QStringLiteral ( "取消" ) );
                    QCOMPARE ( ok->height (), 32 );
                    QCOMPARE ( ok->size (), cancel->size () );
                    QCOMPARE ( ok->palette ().buttonText ().color (), QColor ( "#ffffff" ) );
                    QCOMPARE ( cancel->palette ().buttonText ().color (), QColor ( "#193647" ) );
                    QCOMPARE (
                        ok->icon ().pixmap ( 17 ).toImage (),
                        glyph ( Check, "#ffffff" ).pixmap ( 17 ).toImage ()
                    );
                    QCOMPARE (
                        cancel->icon ().pixmap ( 17 ).toImage (),
                        glyph ( Close, "#193647" ).pixmap ( 17 ).toImage ()
                    );
                    if ( !step )
                        capture ( *dialog, "pin-name" );
                    field->setText ( step == 2 ? "" : "  临时贴图  " );
                    if ( step == 2 )
                        QTest::keyClick ( field, Qt::Key_Return );
                    else
                        QTest::mouseClick ( step ? ok : cancel, Qt::LeftButton );
                }
            );
            QTest::keyClick ( &pin, Qt::Key_F2 );
            QVERIFY ( seen );
            QCOMPARE ( pin.caption (), QString ( step == 0 ? "初始名称" : step == 1 ? "临时贴图" : "" ) );
        }
    }
    void importedShortcuts ()
    {
        QTemporaryDir temp;
        QVERIFY ( temp.isValid () );
        const auto old = qApp->property ( "storageRoot" );
        const auto restore = qScopeGuard (
            [ old ]
            {
                qApp->setProperty ( "storageRoot", old );
                PixProfile::load ();
            }
        );
        qApp->setProperty ( "storageRoot", temp.path () );
        QFile source ( temp.filePath ( "keys.json" ) );
        QVERIFY ( source.open ( QIODevice::WriteOnly ) );
        source.write ( "{\"BIShortcut.pixpin.67#s.win\":{\"v\":\"f\"}}" );
        source.close ();
        QString error;
        QVERIFY2 ( PixProfile::importFile ( source.fileName (), error ), qPrintable ( error ) );
        PixProfile::load ();
        QCOMPARE ( PixProfile::translationKey (), QStringLiteral ( "F" ) );
        QImage image ( 640, 360, QImage::Format_RGB32 );
        image.fill ( Qt::white );
        Canvas canvas ( image, true );
        PinWindow pin ( image );
        QList<Output> actions;
        auto collect = [ &actions ] ( Output op )
        {
            actions.append ( op );
        };
        connect ( &canvas, &Canvas::requested, &canvas, collect );
        connect ( &pin, &PinWindow::action, &pin, collect );
        for ( QWidget* target : QList<QWidget*>{ &canvas, &pin } )
        {
            actions.clear ();
            QTest::keyClick ( target, Qt::Key_F, Qt::ControlModifier );
            QVERIFY ( actions.isEmpty () );
            QTest::keyClick ( target, Qt::Key_F );
            QTest::keyClick ( target, Qt::Key_F, Qt::ShiftModifier );
            QTest::keyClick ( target, Qt::Key_C, Qt::ShiftModifier );
            QTest::keyClick ( target, Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier );
            QTest::keyClick ( target, Qt::Key_E );
            const QList<Output> wanted{
                Output::Translate, Output::Formula, Output::CopyText, Output::QuickSave, Output::OCR
            };
            QCOMPARE ( actions, wanted );
        }
        QVERIFY ( source.open ( QIODevice::WriteOnly | QIODevice::Truncate ) );
        source.write ( "{\"BIShortcut.pixpin.67#s.win\":\"\"}" );
        source.close ();
        QVERIFY ( PixProfile::importFile ( source.fileName (), error ) );
        actions.clear ();
        QTest::keyClick ( &canvas, Qt::Key_F );
        QTest::keyClick ( &pin, Qt::Key_F );
        QVERIFY ( actions.isEmpty () );
    }
    void standardActions ()
    {
        QMessageBox box ( QMessageBox::Question, "确认", "是否继续？", QMessageBox::Yes | QMessageBox::No );
        box.show ();
        auto* yes = box.button ( QMessageBox::Yes );
        auto* no  = box.button ( QMessageBox::No );
        QVERIFY ( yes && no );
        QCOMPARE ( yes->text (), QStringLiteral ( "是(&Y)" ) );
        QCOMPARE ( no->text (), QStringLiteral ( "否(&N)" ) );
        QVERIFY ( !yes->icon ().isNull () && !no->icon ().isNull () );
        QTest::mouseClick ( no, Qt::LeftButton );
        QCOMPARE ( box.clickedButton (), no );
    }
    void cardAndRotation ()
    {
        PinWords words;
        QVERIFY ( pinColorCard ( "rgb(280,23,56)", QFont (), &words ).isNull () );
        auto image = pinColorCard ( "rgb(10, 131, 120)", QFont (), &words );
        QCOMPARE ( image.pixelColor ( 5, 10 ), QColor ( "#0a8378" ) );
        QCOMPARE ( words.size (), 2 );
        QCOMPARE ( words.front ().text, QStringLiteral ( "#0A8378" ) );
        PinWindow pin ( image, words );
        pin.setCaption ( "  渡口  /  湖水色 " );
        pin.show ();
        QTest::qWait ( 30 );
        QCOMPARE ( pin.caption (), QStringLiteral ( "渡口 / 湖水色" ) );
        QTest::mouseClick ( &pin, Qt::LeftButton, {}, words[ 0 ].bounds.center ().toPoint () + QPoint ( 3, 3 ) );
        QCOMPARE ( pin.selectedText (), QStringLiteral ( "#0A8378" ) );
        QTest::keyClick ( &pin, Qt::Key_C, Qt::ControlModifier );
        QCOMPARE ( qApp->clipboard ()->text (), QStringLiteral ( "#0A8378" ) );
        capture ( pin, "color" );
        QTest::keyClick ( &pin, Qt::Key_1 );
        auto point = pin.textPositions ().at ( 1 ).bounds.center ().toPoint () + QPoint ( 3, 3 );
        QTest::mouseClick ( &pin, Qt::LeftButton, {}, point );
        QCOMPARE ( pin.selectedText (), QStringLiteral ( "rgb(10, 131, 120)" ) );
        QTest::keyClick ( &pin, Qt::Key_I );
        QVERIFY ( pin.selectedText ().isEmpty () );
        QTest::keyClick ( &pin, Qt::Key_L );
        QTest::keyClick ( &pin, Qt::Key_Escape );
        QVERIFY ( pin.isVisible () );
        const auto top = pin.windowFlags ().testFlag ( Qt::WindowStaysOnTopHint );
        QTest::keyClick ( &pin, Qt::Key_T );
        QVERIFY ( pin.windowFlags ().testFlag ( Qt::WindowStaysOnTopHint ) != top );
    }
    void note ()
    {
        PinWords   raw;
        const auto input = QStringLiteral ( "周三  10:00\n\n读书会   North  Bay" );
        QVERIFY ( !pinNote ( input, QFont (), &raw ).isNull () );
        QCOMPARE ( textRange ( raw, 0, int ( raw.size () ) - 1 ), input );
        PinWords words;
        auto     image = pinNote ( "山谷有风\nNorth Bay 2026", QFont (), &words );
        QCOMPARE ( words.size (), 7 );
        QCOMPARE ( textRange ( words, 0, 6 ), QStringLiteral ( "山谷有风\nNorth Bay 2026" ) );
        PinWindow pin ( image, words );
        pin.show ();
        QTest::qWait ( 20 );
        auto first  = words[ 4 ].bounds.center ().toPoint () + QPoint ( 3, 3 );
        auto second = words[ 5 ].bounds.center ().toPoint () + QPoint ( 3, 3 );
        QTest::mousePress ( &pin, Qt::LeftButton, {}, first );
        QTest::mouseMove ( &pin, second );
        QTest::mouseRelease ( &pin, Qt::LeftButton, {}, second );
        QCOMPARE ( pin.selectedText (), QStringLiteral ( "North Bay" ) );
        QTest::mouseDClick ( &pin, Qt::LeftButton, {}, first );
        QCOMPARE ( pin.selectedText (), QStringLiteral ( "North Bay 2026" ) );
        capture ( pin, "note" );
    }
    void pinFromEditor ()
    {
        Studio app ( false );
        app.show ();
        QImage image ( 360, 180, QImage::Format_RGB32 );
        image.fill ( Qt::white );
        auto open = [ & ]
        {
            app.editor ( image, true );
            for ( auto window : qApp->topLevelWidgets () )
                if ( auto canvas = qobject_cast<Canvas*> ( window ); canvas && canvas->isVisible () )
                    return QPointer<Canvas> ( canvas );
            return QPointer<Canvas> ();
        };
        auto canvas = open ();
        QVERIFY ( canvas && !app.isVisible () );
        QTest::keyClick ( canvas, Qt::Key_T, Qt::ControlModifier );
        QTRY_VERIFY ( canvas.isNull () );
        QPointer<PinWindow> pin = visiblePin ();
        QVERIFY ( pin && !app.isVisible () );
        QTest::keyClick ( pin, Qt::Key_Escape );
        QTRY_VERIFY ( pin.isNull () && app.isVisible () );

        canvas = open ();
        QVERIFY ( canvas && !app.isVisible () );
        QTest::keyClick ( canvas, Qt::Key_Escape );
        QTRY_VERIFY ( canvas.isNull () && app.isVisible () );
    }
    void switchAndRestore ()
    {
        Studio app ( false );
        app.show ();
        qApp->clipboard ()->setText ( "#116D68" );
        app.invoke ( "pin" );
        QPointer<PinWindow> one = visiblePin ();
        QVERIFY ( one );
        one->setCaption ( "湖水色" );
        qApp->clipboard ()->setText ( "North Bay" );
        app.invoke ( "pin" );
        QPointer<PinWindow> two;
        for ( auto window : qApp->topLevelWidgets () )
            if ( auto w = qobject_cast<PinWindow*> ( window ); w && w != one && w->isVisible () )
                two = w;
        QVERIFY ( two );
        QTest::keyClick ( one, Qt::Key_V );
        QVERIFY ( !two->isVisible () && one->isVisible () );
        QTest::keyClick ( one, Qt::Key_V );
        QVERIFY ( two->isVisible () );
        QTest::keyClick ( two, Qt::Key_L );
        one->close ();
        QTRY_VERIFY ( one.isNull () );
        app.activateWindow ();
        QTRY_VERIFY ( app.isActiveWindow () );
        QTest::keyClick ( &app, Qt::Key_3, Qt::ControlModifier );
        QPointer<PinWindow> restored;
        for ( auto window : qApp->topLevelWidgets () )
            if ( auto w = qobject_cast<PinWindow*> ( window ); w && w != two && w->isVisible () )
                restored = w;
        QVERIFY ( restored );
        QCOMPARE ( restored->caption (), QStringLiteral ( "湖水色" ) );
        QCOMPARE ( restored->textPositions ().size (), 2 );
        app.activateWindow ();
        QTRY_VERIFY ( app.isActiveWindow () );
        QTest::keyClick ( &app, Qt::Key_2, Qt::AltModifier );
        QVERIFY ( two->isVisible () );
        QTRY_VERIFY ( restored.isNull () );
        two->close ();
        QTRY_VERIFY ( two.isNull () );
    }
    void focusedThumbnail ()
    {
        QImage source ( 548, 364, QImage::Format_RGB32 );
        source.fill ( QColor ( "#1b4d58" ) );
        QPainter p ( &source );
        p.setPen ( Qt::white );
        auto f = qApp->font ();
        f.setBold ( true );
        f.setPixelSize ( 27 );
        p.setFont ( f );
        p.drawText ( 34, 53, "北湾  /  里程记录" );
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( "#d6f5de" ) );
        p.drawRoundedRect ( 36, 95, 212, 100, 12, 12 );
        p.setPen ( QColor ( "#14534e" ) );
        p.drawText ( 63, 154, "12.76 km" );
        p.setPen ( Qt::white );
        f.setPixelSize ( 17 );
        p.setFont ( f );
        p.drawText ( 36, 252, "湖畔步道    08:30  —  11:50" );
        p.end ();
        PinWindow pin ( source );
        pin.show ();
        qApp->processEvents ();
        auto drag = [ & ] ( Qt::MouseButton button, QPoint from, QPoint to, Qt::KeyboardModifiers mods = {} )
        {
            QTest::mousePress ( &pin, button, mods, from );
            QTest::mouseMove ( &pin, to );
            QTest::mouseRelease ( &pin, button, mods, to );
        };
        auto       full  = pin.size ();
        const auto scale = pin.zoomLevel ();
        capture ( pin, "detail-full" );
        drag ( Qt::RightButton, { 39, 98 }, { 251, 198 } );
        QVERIFY ( pin.isThumbnail () );
        QCOMPARE ( pin.view ().focus, QPointF ( 142, 145 ) );
        QCOMPARE ( pin.size (), QSize ( 324, 155 ) );
        capture ( pin, "detail-crop" );
        auto clipped = pin.grab ().toImage ();
        QCOMPARE ( clipped.pixelColor ( 42, 38 ), QColor ( "#d6f5de" ) );
        auto        original = pin.view ();
        QWheelEvent wheel ( { 90, 57 }, { 90, 57 }, {}, { 0, 120 }, Qt::NoButton, {}, Qt::NoScrollPhase, false );
        qApp->sendEvent ( &pin, &wheel );
        QVERIFY ( pin.zoomLevel () > original.detail );
        const auto zoomed = pin.view ();
        drag ( Qt::LeftButton, { 130, 85 }, { 80, 65 }, Qt::ShiftModifier );
        const auto focus = pin.view ().focus;
        QVERIFY ( focus.x () > zoomed.focus.x () && focus.y () > zoomed.focus.y () );
        QTest::keyClick ( &pin, Qt::Key_R );
        QCOMPARE ( pin.size (), full );
        QCOMPARE ( pin.zoomLevel (), scale );
        QTest::keyClick ( &pin, Qt::Key_R );
        QCOMPARE ( pin.zoomLevel (), zoomed.detail );
        QCOMPARE ( pin.view ().focus, focus );
        QSignalSpy copy ( &pin, &PinWindow::action );
        QTest::keyClick ( &pin, Qt::Key_C, Qt::ControlModifier );
        QCOMPARE ( copy.count (), 1 );
        QCOMPARE ( copy.first ().at ( 1 ).value<QImage> (), source );
        QTest::mouseDClick ( &pin, Qt::LeftButton, Qt::ShiftModifier, { 132, 67 } );
        QVERIFY ( !pin.isThumbnail () );
        QCOMPARE ( pin.size (), full );
        QTest::mouseDClick ( &pin, Qt::LeftButton, Qt::ShiftModifier, { 312, 162 } );
        QVERIFY ( pin.isThumbnail () );
        QCOMPARE ( pin.view ().focus, QPointF ( 309, 159 ) );
        QTest::keyClick ( &pin, Qt::Key_L );
        QTest::keyClick ( &pin, Qt::Key_R );
        QVERIFY ( pin.isThumbnail () );
        QTest::keyClick ( &pin, Qt::Key_L );
        QTest::keyClick ( &pin, Qt::Key_1 );
        QTest::keyClick ( &pin, Qt::Key_2 );
        QCOMPARE ( pin.view ().focus, QPointF ( 309, 159 ) );
        QTest::keyClick ( &pin, Qt::Key_R );
        QCOMPARE ( pin.size (), full );
    }
    void recoveryControl ()
    {
        QImage frame ( 440, 245, QImage::Format_RGB32 );
        frame.fill ( QColor ( "#1b4d58" ) );
        QPainter painter ( &frame );
        painter.setPen ( Qt::white );
        painter.drawText ( frame.rect (), Qt::AlignCenter, "鼠标穿透    ·    预览" );
        painter.end ();
        PinWindow pin ( frame );
        pin.show ();
        qApp->processEvents ();
        QVERIFY ( !pin.passesInput () );
        auto enable = [ & ]
        {
            bool found = false;
            QTimer::singleShot (
                0,
                &pin,
                [ & ]
                {
                    auto popup = qobject_cast<QMenu*> ( qApp->activePopupWidget () );
                    if ( !popup )
                        return;
                    for ( auto a : popup->actions () )
                        if ( a->text ().startsWith ( "开启鼠标穿透" ) )
                        {
                            found = true;
                            a->trigger ();
                            break;
                        }
                    popup->close ();
                }
            );
            QContextMenuEvent ev ( QContextMenuEvent::Keyboard, { 50, 50 }, pin.mapToGlobal ( QPoint ( 50, 50 ) ) );
            qApp->sendEvent ( &pin, &ev );
            QVERIFY ( found );
            QVERIFY ( pin.passesInput () );
        };
        auto control = [] () -> QDialog*
        {
            for ( auto w : qApp->topLevelWidgets () )
                if ( w->objectName () == "passRecovery" && w->isVisible () )
                    return qobject_cast<QDialog*> ( w );
            return nullptr;
        };
        enable ();
        QTest::qWait ( 425 );
        auto panel = control ();
        QVERIFY ( panel );
        QVERIFY ( pin.passesInput () );
        QVERIFY ( !panel->parentWidget () );
        QVERIFY ( !panel->windowFlags ().testFlag ( Qt::WindowTransparentForInput ) );
        QVERIFY ( pin.windowFlags ().testFlag ( Qt::WindowTransparentForInput ) );
        auto slider = panel->findChild<QSlider*> ();
        QVERIFY ( slider );
        QCOMPARE ( slider->value (), 50 );
        slider->setValue ( 36 );
        auto sample = pin.grab ().toImage ().pixelColor ( 20, 30 );
        QVERIFY ( sample.alpha () < 110 && sample.alpha () > 80 );
        capture ( *panel, "pass-control" );
        capture ( pin, "pass-preview" );
        auto end = buttonNamed ( panel, "退出穿透" );
        QVERIFY ( end );
        end->click ();
        QVERIFY ( !pin.passesInput () );
        QVERIFY ( !control () );
        QVERIFY ( !pin.windowFlags ().testFlag ( Qt::WindowTransparentForInput ) );
        QCOMPARE ( pin.grab ().toImage ().pixelColor ( 20, 30 ).alpha (), 255 );
        enable ();
        panel = control ();
        QVERIFY ( panel );
        panel->close ();
        QVERIFY ( !pin.passesInput () );
        enable ();
        panel = control ();
        QVERIFY ( panel );
        panel->showMinimized ();
        QTRY_VERIFY_WITH_TIMEOUT ( !pin.passesInput (), 1200 );
        enable ();
        panel = control ();
        QVERIFY ( panel );
        panel->deleteLater ();
        QTRY_VERIFY_WITH_TIMEOUT ( !pin.passesInput (), 1200 );
    }
    void pinGroups ()
    {
        Studio app ( false );
        app.show ();
        auto add = [ &app ] ( QString text, QString caption ) -> PinWindow*
        {
            auto before = qApp->topLevelWidgets ();
            qApp->clipboard ()->setText ( text );
            app.invoke ( "pin" );
            for ( auto w : qApp->topLevelWidgets () )
                if ( auto pin = qobject_cast<PinWindow*> ( w ); pin && !before.contains ( pin ) )
                {
                    pin->setCaption ( caption );
                    return pin;
                }
            return nullptr;
        };
        QPointer<PinWindow> a = add ( "#007870", "湖水色" );
        QPointer<PinWindow> b = add ( "周五  09:30\n北湾步道集合", "路线安排" );
        QPointer<PinWindow> c = add ( "#cd8032", "路标色" );
        QVERIFY ( a && b && c );
        QCOMPARE ( a->groupId (), 0 );
        QTest::keyClick ( c, Qt::Key_L );
        QTest::keyClick ( a, Qt::Key_G );
        auto panel = app.findChild<QDialog*> ( "pinGroups" );
        QVERIFY ( panel && panel->isVisible () );
        auto list = panel->findChild<QListWidget*> ();
        QVERIFY ( list );
        QCOMPARE ( list->count (), 3 );
        QCOMPARE ( list->item ( 0 )->checkState (), Qt::Checked );
        QVERIFY ( !( list->item ( 2 )->flags () & Qt::ItemIsEnabled ) );
        list->item ( 1 )->setCheckState ( Qt::Checked );
        qApp->processEvents ();
        capture ( *panel, "group-select" );
        auto move = buttonNamed ( panel, "移动所选" );
        QVERIFY ( move && move->isEnabled () );
        move->click ();
        auto form = panel->findChild<QDialog*> ( "groupEdit" );
        QVERIFY ( form && form->isVisible () );
        auto name = form->findChild<QLineEdit*> ();
        QVERIFY ( name );
        name->setText ( "北湾徒步" );
        auto color = buttonNamed ( form, "#8059cd" );
        QVERIFY ( color );
        color->click ();
        capture ( *form, "group-create" );
        auto confirm = buttonNamed ( form, "创建并移入" );
        QVERIFY ( confirm );
        confirm->click ();
        qApp->processEvents ();
        QCOMPARE ( a->groupId (), 1 );
        QCOMPARE ( b->groupId (), 1 );
        QCOMPARE ( a->groupColor (), QColor ( "#8059cd" ) );
        QVERIFY ( a->isVisible () && b->isVisible () && !c->isVisible () );
        capture ( *a, "group-card" );
        capture ( *panel, "group-active" );
        auto source = panel->findChild<QComboBox*> ( "groupSource" );
        QVERIFY ( source );
        QCOMPARE ( source->count (), 2 );
        auto choose = [ source ] ( int i )
        {
            source->setCurrentIndex ( i );
            source->activated ( i );
            qApp->processEvents ();
        };
        QTest::keyClick ( b, Qt::Key_L );
        auto freeze = buttonNamed ( panel, "锁定本组" );
        QVERIFY ( freeze );
        freeze->click ();
        QVERIFY ( a->isLocked () && b->isLocked () );
        capture ( *panel, "group-locked" );
        QTest::keyClick ( a, Qt::Key_R );
        QVERIFY ( !a->isThumbnail () );
        choose ( 0 );
        QVERIFY ( c->isVisible () && !a->isVisible () && !b->isVisible () );
        QTest::keyClick ( c, Qt::Key_V );
        QVERIFY ( !a->isVisible () && !b->isVisible () );
        choose ( 1 );
        QVERIFY ( a->isLocked () );
        freeze->click ();
        QVERIFY ( !a->isLocked () && b->isLocked () );
        QTest::keyClick ( a, Qt::Key_R );
        QVERIFY ( a->isThumbnail () );
        a->close ();
        QTRY_VERIFY ( a.isNull () );
        choose ( 0 );
        QTest::keyClick ( c, Qt::Key_L );
        c->close ();
        QTRY_VERIFY ( c.isNull () );
        choose ( 1 );
        panel->activateWindow ();
        QTRY_VERIFY ( panel->isActiveWindow () );
        QTest::keyClick ( panel, Qt::Key_3, Qt::ControlModifier );
        for ( auto w : qApp->topLevelWidgets () )
            if ( auto pin = qobject_cast<PinWindow*> ( w ); pin && pin != b && pin->isVisible () )
                a = pin;
        QVERIFY ( a );
        QCOMPARE ( a->caption (), QStringLiteral ( "湖水色" ) );
        QVERIFY ( a->isThumbnail () );
        QCOMPARE ( a->textPositions ().size (), 2 );
        QCOMPARE ( a->groupId (), 1 );
        QVERIFY ( !a->passesInput () );
        choose ( 0 );
        QVERIFY ( !b->isVisible () );
        auto restore = buttonNamed ( panel, "恢复上一张" );
        QVERIFY ( restore && restore->isEnabled () );
        restore->click ();
        c = visiblePin ();
        QVERIFY ( c );
        QCOMPARE ( c->caption (), QStringLiteral ( "路标色" ) );
        QVERIFY ( !restore->isEnabled () );
        choose ( 1 );
        list->item ( 0 )->setCheckState ( Qt::Unchecked );
        for ( int i = 0; i < list->count (); ++i )
            if ( list->item ( i )->flags () & Qt::ItemIsEnabled )
                list->item ( i )->setCheckState ( Qt::Checked );
        auto dest = panel->findChild<QComboBox*> ( "groupTarget" );
        QVERIFY ( dest );
        dest->setCurrentIndex ( dest->findData ( 0 ) );
        move->click ();
        QCOMPARE ( a->groupId (), 0 );
        QVERIFY ( !b->isVisible () && a->isVisible () && c->isVisible () );
        app.hide ();
        panel->activateWindow ();
        QTRY_VERIFY ( panel->isActiveWindow () );
        qApp->clipboard ()->setText ( "#006599" );
        QTest::keyClick ( panel, Qt::Key_2, Qt::ControlModifier );
        QTRY_COMPARE ( list->count (), 3 );
        QPointer<PinWindow> added = list->item ( 2 )->data ( Qt::UserRole ).value<PinWindow*> ();
        QVERIFY ( added && added->groupId () == 0 );
        added->close ();
        QTRY_VERIFY ( added.isNull () );
        panel->close ();
        a->close ();
        b->close ();
        c->close ();
        QTRY_VERIFY ( a.isNull () && b.isNull () && c.isNull () );
    }
    void tesseract ()
    {
        if ( QStandardPaths::findExecutable ( "tesseract" ).isEmpty () )
            QSKIP ( "requires local tesseract" );
        QSettings ().setValue ( "language", "eng" );
        QImage source ( 630, 175, QImage::Format_RGB32 );
        source.fill ( Qt::white );
        QPainter p ( &source );
        QFont    font ( "DejaVu Sans" );
        font.setPixelSize ( 53 );
        p.setFont ( font );
        p.drawText ( 40, 116, "NORTH BAY 2026" );
        p.end ();
        PinWindow pin ( source );
        pin.show ();
        QTest::keyClick ( &pin, Qt::Key_I );
        QTRY_VERIFY_WITH_TIMEOUT ( pin.textPositions ().size () >= 3, 45000 );
        const auto words = pin.textPositions ();
        QTest::keyClick ( &pin, Qt::Key_A, Qt::ControlModifier );
        QCOMPARE ( pin.selectedText (), QStringLiteral ( "NORTH BAY 2026" ) );
        QTest::mouseClick ( &pin, Qt::LeftButton, {}, words[ 1 ].bounds.center ().toPoint () + QPoint ( 3, 3 ) );
        QCOMPARE ( pin.selectedText (), QStringLiteral ( "BAY" ) );
        QTest::keyClick ( &pin, Qt::Key_C, Qt::ControlModifier );
        QCOMPARE ( qApp->clipboard ()->text (), QStringLiteral ( "BAY" ) );
        capture ( pin, "ocr" );
    }
};

int main ( int argc, char** argv )
{
    QApplication app ( argc, argv );
    if ( app.platformName () != "offscreen" )
        return 2;
    app.setOrganizationName ( "AstraShotTests" );
    app.setApplicationName ( "Pins" );
    QTemporaryDir temp ( QDir::current ().absoluteFilePath ( "pins-XXXXXX" ) );
    if ( !temp.isValid () )
        return 2;
    app.setProperty ( "storageRoot", temp.path () );
    QSettings::setDefaultFormat ( QSettings::IniFormat );
    QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, temp.path () );
#ifdef Q_OS_WIN
    QFontDatabase::addApplicationFont ( qEnvironmentVariable ( "WINDIR" ) + "/Fonts/msyh.ttc" );
#endif
    theme ();
    Pins cases;
    return QTest::qExec ( &cases, argc, argv );
}
#include "pin_tests.moc"
