// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "pin_window.h"
#include "recognition.h"
#include "translate.h"
#include "ui.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>

using namespace recognition;

class RecognitionTest final : public QObject
{
    Q_OBJECT
    PinWords table ()
    {
        PinWords words;
        auto     add = [ & ] ( int x, int y, int width, const QString& text )
        {
            words.append ( { QRectF ( x, y, width, 20 ), text, int ( words.size () ) + 1, {} } );
        };
        add ( 26, 30, 40, "编号" );
        add ( 212, 30, 48, "名称" );
        add ( 390, 30, 45, "数量" );
        add ( 27, 90, 40, "001" );
        add ( 212, 90, 40, "Blue" );
        add ( 262, 91, 32, "Sky" );
        add ( 415, 88, 18, "12" );
        add ( 27, 151, 39, "002" );
        add ( 402, 150, 18, "7" );
        return words;
    }
    const Sheet expected = { { "编号", "名称", "数量" }, { "001", "Blue Sky", "12" }, { "002", "", "7" } };
private slots:
    void spacing ()
    {
        auto input = table ();
        std::reverse ( input.begin (), input.end () );
        QCOMPARE ( assemble ( input ), expected );
        QCOMPARE ( tabbed ( expected ), QString ( "编号\t名称\t数量\n001\tBlue Sky\t12\n002\t\t7" ) );
        QCOMPARE ( tabbed ( { { "A\nB", "x\"y" } } ), QString ( "\"A\nB\"\t\"x\"\"y\"" ) );
        QCOMPARE ( assemble ( { { QRectF ( 25, 40, 30, 23 ), "标题", 1, {} } } ), Sheet ( { { "标题" } } ) );
        QCOMPARE ( assemble ( {} ).size (), 0 );
    }
    void rules ()
    {
        for ( bool dark : { false, true } )
        {
            QImage sample ( 500, 200, QImage::Format_RGB32 );
            sample.fill ( Qt::white );
            QPainter p ( &sample );
            for ( int x : { 8, 191, 360, 490 } )
                p.drawLine ( x, 10, x, 190 );
            for ( int y : { 10, 70, 130, 190 } )
                p.drawLine ( 8, y, 490, y );
            p.fillRect ( QRect ( 22, 24, 7, 19 ), Qt::black );
            p.end ();
            if ( dark )
                sample.invertPixels ();
            const auto input = prepare ( sample );
            QCOMPARE ( input.lines.rows, QList<int> ( { 10, 70, 130, 190 } ) );
            QCOMPARE ( input.lines.columns, QList<int> ( { 8, 191, 360, 490 } ) );
            auto plain = QImage::fromData ( input.png );
            QCOMPARE ( plain.pixelColor ( 191, 23 ), QColor ( Qt::white ) );
            QCOMPARE ( plain.pixelColor ( 24, 27 ), QColor ( Qt::black ) );
            QCOMPARE ( assemble ( table (), input.lines ), expected );
            auto more = input.lines;
            more.rows.append ( 250 );
            more.columns.prepend ( -50 );
            auto grid = assemble ( table (), more );
            QCOMPARE ( grid.size (), 4 );
            QCOMPARE ( grid[ 2 ].size (), 4 );
            QCOMPARE ( grid[ 3 ][ 3 ], QString () );
            QCOMPARE ( grid[ 1 ][ 1 ], QString ( "001" ) );
        }
    }
    void documents ()
    {
        QTemporaryDir temporary;
        QVERIFY ( temporary.isValid () );
        auto       path = qEnvironmentVariable ( "ASTRASHOT_TEST_DOCUMENTS", temporary.path () );
        const auto dir  = QDir ( path );
        QVERIFY ( dir.exists () );
        QString       error;
        auto          book    = dir.filePath ( "识别表格.xlsx" );
        auto          doc     = dir.filePath ( "识别文字.docx" );
        const QString example = "本地识别   A & B\n\n保留 <标签> 🏔\t结束";
        Sheet         sheet   = expected;
        sheet.append ( { "003", "  <标签> & 🏔  ", "=4+2" } );
        sheet.append ( { "004", "A\nB", "@a" } );
        QVERIFY2 ( saveWord ( doc, example, error ), qPrintable ( error ) );
        QVERIFY2 ( saveExcel ( book, sheet, error ), qPrintable ( error ) );
        auto read = [] ( const QString& file )
        {
            QFile f ( file );
            if ( !f.open ( QIODevice::ReadOnly ) )
                return QByteArray ();
            return f.readAll ();
        };
        const auto bytes = read ( book );
        QVERIFY ( bytes.startsWith ( "PK\x03\x04" ) );
        QVERIFY ( bytes.contains ( "xl/worksheets/sheet1.xml" ) );
        QVERIFY ( !bytes.contains ( "<f>" ) );
        QVERIFY ( read ( doc ).contains ( "&lt;" ) );
        QVERIFY ( !saveExcel ( book, { { "a", "b" }, { "c" } }, error ) );
        QVERIFY ( !saveExcel ( book, { { QString ( 32768, 'a' ) } }, error ) );
        QCOMPARE ( read ( book ), bytes );
        auto wide           = Sheet ( 1, QStringList ( 29, QString () ) );
        wide.first ()[ 28 ] = "末列";
        auto file           = dir.filePath ( "宽表.xlsx" );
        QVERIFY ( saveExcel ( file, wide, error ) );
        QVERIFY ( read ( file ).contains ( "AC1" ) );
    }
    void formula ()
    {
        if ( qApp->platformName () != "offscreen" && qEnvironmentVariable ( "USER" ) != "astratest" )
            QSKIP ( "clipboard test requires the isolated desktop" );
        theme ();
        QWidget    host;
        const auto path = qEnvironmentVariable ( "ASTRASHOT_FORMULA_TEST" );
        const auto img  = path.isEmpty () ? QImage{} : QImage ( path );
        QVERIFY ( path.isEmpty () || !img.isNull () );
        recognizeFormula ( img, &host );
        auto* d = host.findChild<QDialog*> ( "formulaRecognition" );
        QVERIFY ( d );
        auto* src  = d->findChild<QPlainTextEdit*> ( "formulaSource" );
        auto* copy = d->findChild<QPushButton*> ( "primary" );
        auto* msg  = d->findChild<QLabel*> ( "formulaStatus" );
        QVERIFY ( src && copy && msg );
        QTRY_VERIFY_WITH_TIMEOUT ( !src->isReadOnly (), 180000 );
        d->activateWindow ();
        src->setFocus ();
        QCoreApplication::processEvents ();
        auto shot = [ d ] ( const QString& name )
        {
            auto root = qEnvironmentVariable ( "ASTRASHOT_OCR_SHOTS" );
            if ( !root.isEmpty () )
                QVERIFY ( d->grab ().save ( QDir ( root ).filePath ( name + ".png" ) ) );
        };
        if ( !path.isEmpty () )
        {
            const auto text = src->toPlainText ();
            QVERIFY2 (
                text.contains ( "\\pm" ) && text.contains ( "\\sqrt" ) && text.contains ( "4a" )
                    && text.contains ( "2a" ) && text.startsWith ( "x=" ),
                qPrintable ( msg->text () + text )
            );
            QVERIFY ( copy->isEnabled () );
            shot ( "formula" );
            copy->click ();
            QCOMPARE ( qApp->clipboard ()->text (), text );
        }
        else
        {
            QVERIFY ( !copy->isEnabled () );
            QVERIFY ( msg->text ().contains ( "选区" ) );
        }
        src->selectAll ();
        QTest::keyClicks ( src, "a^2+b^2=c^2" );
        const auto plain = QString ( "a^2+b^2=c^2" );
        QCOMPARE ( src->toPlainText (), plain );
        QVERIFY ( copy->isEnabled () );
        QTest::keyClick ( src, Qt::Key_Return, Qt::ControlModifier );
        QCOMPARE ( qApp->clipboard ()->text (), plain );
        auto select = [ d ] ( QString name )
        {
            for ( auto* b : d->findChildren<QPushButton*> () )
                if ( b->text () == name )
                {
                    b->click ();
                    return b->isChecked ();
                }
            return false;
        };
        QVERIFY ( select ( "行内" ) );
        copy->click ();
        QCOMPARE ( qApp->clipboard ()->text (), "$" + plain + "$" );
        QVERIFY ( select ( "独立行" ) );
        copy->click ();
        QCOMPARE ( qApp->clipboard ()->text (), "\\[\n" + plain + "\n\\]" );
        d->resize ( 424, 340 );
        QCoreApplication::processEvents ();
        shot ( "formula-small" );
        src->setPlainText ( "   " );
        QVERIFY ( !copy->isEnabled () );
        d->close ();
    }
    void cancelDuringRecognition ()
    {
        const auto path = qEnvironmentVariable ( "ASTRASHOT_FORMULA_TEST" );
        QWidget    host;
        auto       closeBusy = [ & ] ( const QString& name, bool destroy )
        {
            QPointer<QDialog> dialog = host.findChild<QDialog*> ( name );
            QVERIFY ( dialog );
            QPointer<QProcess> worker;
            QTRY_VERIFY_WITH_TIMEOUT (
                ( worker = dialog->findChild<QProcess*> () ) && worker->state () == QProcess::Running,
                10000
            );
            if ( destroy )
                delete dialog.data ();
            else
                QTest::keyClick ( dialog.data (), Qt::Key_Escape );
            QTRY_VERIFY ( dialog.isNull () );
            QTRY_VERIFY_WITH_TIMEOUT ( worker.isNull (), 5000 );
        };
#ifdef Q_OS_UNIX
        // Keep OCR busy while closing the dialog, independent of CPU speed.
        QTemporaryDir bin;
        QVERIFY ( bin.isValid () );
        QFile file ( bin.filePath ( "tesseract" ) );
        QVERIFY ( file.open ( QIODevice::WriteOnly ) );
        file.write ( "#!/bin/sh\nexec /bin/sleep 25\n" );
        file.close ();
        QVERIFY ( file.setPermissions ( QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner ) );
        const auto oldPath = qgetenv ( "PATH" );
        auto       restore = qScopeGuard (
            [ oldPath ]
            {
                qputenv ( "PATH", oldPath );
            }
        );
        qputenv ( "PATH", bin.path ().toUtf8 () + ":" + oldPath );
        QImage sample ( 200, 70, QImage::Format_RGB32 );
        sample.fill ( Qt::white );
        for ( bool destroy : { false, true } )
        {
            recognize ( sample, &host );
            closeBusy ( "recognition", destroy );
        }
#else
        if ( path.isEmpty () )
            QSKIP ( "requires the optional formula helper" );
#endif
        if ( !path.isEmpty () )
        {
            recognizeFormula ( QImage ( path ), &host );
            closeBusy ( "formulaRecognition", false );
        }
    }
    void translationUnavailable ()
    {
        QWidget       host;
        const auto    path = qgetenv ( "PATH" );
        QTemporaryDir blank;
        QVERIFY ( blank.isValid () );
        qputenv ( "PATH", blank.path ().toUtf8 () );
        translateText ( "Keep the original", &host );
        // The dialog defers discovery until the first event loop turn.
        QCoreApplication::processEvents ();
        qputenv ( "PATH", path );
        auto* d = host.findChild<QDialog*> ( "translation" );
        QVERIFY ( d );
        auto* source = d->findChild<QPlainTextEdit*> ( "translateSource" );
        auto* target = d->findChild<QPlainTextEdit*> ( "translateOutput" );
        auto* copy   = d->findChild<QPushButton*> ( "copyTranslation" );
        QVERIFY ( source && target && copy );
        QCOMPARE ( source->toPlainText (), QString ( "Keep the original" ) );
        QVERIFY ( target->isReadOnly () );
        QVERIFY ( !copy->isEnabled () );
        bool warning = false;
        for ( auto* l : d->findChildren<QLabel*> () )
            warning |= l->text ().contains ( "translateLocally" );
        QVERIFY ( warning );
        d->close ();
    }
    void translation ()
    {
        if ( !qEnvironmentVariableIsSet ( "ASTRASHOT_TRANSLATION_TEST" ) )
            QSKIP ( "requires the English and Chinese model package" );
        if ( qApp->platformName () != "offscreen" && qEnvironmentVariable ( "USER" ) != "astratest" )
            QSKIP ( "clipboard test requires the isolated desktop" );
        theme ();
        QWidget host;
        translateText ( "The file has been saved.\nGood morning!", &host );
        auto* d = host.findChild<QDialog*> ( "translation" );
        QVERIFY ( d );
        auto* source = d->findChild<QPlainTextEdit*> ( "translateSource" );
        auto* target = d->findChild<QPlainTextEdit*> ( "translateOutput" );
        auto* copy   = d->findChild<QPushButton*> ( "copyTranslation" );
        auto* pair   = d->findChild<QPushButton*> ( "languagePair" );
        auto* go     = d->findChild<QPushButton*> ( "primary" );
        QVERIFY ( source && target && copy && pair && go );
        auto shot = [ d ] ( const QString& name )
        {
            auto root = qEnvironmentVariable ( "ASTRASHOT_OCR_SHOTS" );
            if ( !root.isEmpty () )
                QVERIFY ( d->grab ().save ( QDir ( root ).filePath ( name + ".png" ) ) );
        };
        QTRY_VERIFY_WITH_TIMEOUT ( !target->toPlainText ().isEmpty (), 60000 );
        QVERIFY2 ( target->toPlainText ().contains ( "文件已保存" ), qPrintable ( target->toPlainText () ) );
        QVERIFY ( target->toPlainText ().contains ( "早上好" ) );
        QVERIFY ( pair->text ().startsWith ( "英语" ) );
        shot ( "translation" );
        QTest::mouseClick ( copy, Qt::LeftButton );
        QCOMPARE ( qApp->clipboard ()->text (), target->toPlainText () );
        const auto   last = target->toPlainText ();
        QPushButton* swap = nullptr;
        for ( auto* b : d->findChildren<QPushButton*> () )
            if ( b->accessibleName () == "交换语言" )
                swap = b;
        QVERIFY ( swap && swap->isEnabled () );
        QTest::mouseClick ( swap, Qt::LeftButton );
        QVERIFY ( pair->text ().startsWith ( "简体中文" ) );
        QCOMPARE ( source->toPlainText (), last );
        QVERIFY ( target->toPlainText ().isEmpty () && !copy->isEnabled () );
        source->setPlainText ( "你好，世界！" );
        QTest::mouseClick ( go, Qt::LeftButton );
        QVERIFY ( source->isReadOnly () );
        QTest::mouseClick ( go, Qt::LeftButton );
        QVERIFY ( !source->isReadOnly () );
        QVERIFY ( target->toPlainText ().isEmpty () );
        source->setFocus ();
        QTRY_VERIFY ( source->hasFocus () );
        QTest::keyClick ( source, Qt::Key_Return, Qt::ControlModifier );
        QTRY_VERIFY_WITH_TIMEOUT ( !target->toPlainText ().isEmpty (), 60000 );
        QCOMPARE ( target->toPlainText (), QString ( "Hello, world!" ) );
        d->resize ( 510, 380 );
        QCoreApplication::processEvents ();
        shot ( "translateSmall" );
        source->appendPlainText ( "more" );
        QVERIFY ( target->toPlainText ().isEmpty () && !copy->isEnabled () );
        d->close ();
    }
    void localTable ()
    {
        if ( QStandardPaths::findExecutable ( "tesseract" ).isEmpty () )
            QSKIP ( "requires local Tesseract" );
        if ( qApp->platformName () != "offscreen" && qEnvironmentVariable ( "USER" ) != "astratest" )
            QSKIP ( "clipboard test requires the isolated desktop" );
        QTemporaryDir prefs;
        QVERIFY ( prefs.isValid () );
        qApp->setOrganizationName ( "AstraShotTests" );
        qApp->setApplicationName ( "Recognition" );
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, prefs.path () );
        theme ();
        QImage sample ( 1180, 440, QImage::Format_RGB32 );
        sample.fill ( Qt::white );
        QPainter p ( &sample );
        QFont    font = qApp->font ();
        font.setPixelSize ( 45 );
        p.setFont ( font );
        p.setPen ( QPen ( QColor ( "#637581" ), 2 ) );
        const QList<int> x = { 12, 370, 795, 1167 };
        for ( int edge : x )
            p.drawLine ( edge, 12, edge, 428 );
        for ( int y = 12; y <= 428; y += 104 )
            p.drawLine ( 12, y, 1167, y );
        p.setPen ( QColor ( "#182832" ) );
        Sheet values = {
            { "编号", "品名", "数量" },
            { "2035", "钢笔", "18" },
            { "2046", "文件盒", "23" },
            { "2069", "夹子", "75" }
        };
        for ( int r = 0; r < values.size (); ++r )
            for ( int c = 0; c < 3; ++c )
                p.drawText ( x[ c ] + 42, 80 + r * 104, values[ r ][ c ] );
        p.end ();
        auto save = [] ( const QImage& image, const QString& name )
        {
            auto root = qEnvironmentVariable ( "ASTRASHOT_OCR_SHOTS" );
            if ( !root.isEmpty () )
                QVERIFY ( image.save ( QDir ( root ).filePath ( name + ".png" ) ) );
        };
        save ( sample, "source" );
        QWidget host;
        recognize ( sample, &host );
        auto* review = host.findChild<QDialog*> ( "recognition" );
        QVERIFY ( review );
        auto* grid = review->findChild<QTableWidget*> ();
        auto* edit = review->findChild<QPlainTextEdit*> ();
        QVERIFY ( grid && edit );
        QTRY_VERIFY_WITH_TIMEOUT ( !edit->toPlainText ().isEmpty (), 30000 );
        qInfo () << edit->toPlainText ();
        auto select = [ review ] ( const QString& name )
        {
            for ( auto* b : review->findChildren<QPushButton*> () )
                if ( b->text () == name && b->isVisible () && b->isEnabled () )
                {
                    QTest::mouseClick ( b, Qt::LeftButton );
                    return true;
                }
            return false;
        };
        save ( review->grab ().toImage (), "text" );
        QVERIFY ( select ( "表格" ) );
        QCOMPARE ( grid->rowCount (), 4 );
        QCOMPARE ( grid->columnCount (), 3 );
        QCoreApplication::processEvents ();
        save ( review->grab ().toImage (), "grid" );
        QVERIFY ( select ( "对照原图" ) );
        QCoreApplication::processEvents ();
        save ( review->grab ().toImage (), "compare" );
        auto* ref = review->findChild<QWidget*> ( "referenceImage" );
        QVERIFY ( ref && ref->isVisible () );
        const auto  fit    = ref->grab ().toImage ();
        const auto  center = ref->rect ().center ();
        QWheelEvent wheel (
            center,
            ref->mapToGlobal ( center ),
            {},
            { 0, 480 },
            Qt::NoButton,
            Qt::NoModifier,
            Qt::NoScrollPhase,
            false
        );
        QCoreApplication::sendEvent ( ref, &wheel );
        const auto enlarged = ref->grab ().toImage ();
        QVERIFY ( enlarged != fit );
        QTest::mousePress ( ref, Qt::LeftButton, {}, center );
        QTest::mouseMove ( ref, center + QPoint ( 0, 34 ) );
        QTest::mouseRelease ( ref, Qt::LeftButton, {}, center + QPoint ( 0, 34 ) );
        QVERIFY ( ref->grab ().toImage () != enlarged );
        save ( review->grab ().toImage (), "magnified" );
        QTest::mouseDClick ( ref, Qt::LeftButton, {}, center );
        QCOMPARE ( ref->grab ().toImage (), fit );
        if ( grid->viewport ()->width () > 500 )
            QVERIFY ( !grid->horizontalScrollBar ()->isVisible () );
        QVERIFY ( select ( "对照原图" ) );
        QVERIFY ( grid->item ( 1, 0 ) );
        QCOMPARE ( grid->item ( 1, 0 )->text (), QString ( "2035" ) );
        QVERIFY ( grid->item ( 3, 2 ) );
        QCOMPARE ( grid->item ( 3, 2 )->text (), QString ( "75" ) );
        grid->setCurrentCell ( 2, 2 );
        QTest::keyClick ( grid, Qt::Key_F2 );
        auto* cell = QApplication::focusWidget ();
        QVERIFY ( cell && cell != grid );
        QTest::keyClick ( cell, Qt::Key_A, Qt::ControlModifier );
        QTest::keyClicks ( cell, "007" );
        QTest::keyClick ( cell, Qt::Key_Return );
        QTRY_VERIFY ( grid->item ( 2, 2 ) );
        QTRY_COMPARE ( grid->item ( 2, 2 )->text (), QString ( "007" ) );
        QVERIFY ( select ( "复制表格" ) );
        auto lines = qApp->clipboard ()->text ().split ( '\n' );
        QCOMPARE ( lines.size (), 4 );
        QCOMPARE ( lines[ 2 ].section ( '\t', 2, 2 ), QString ( "007" ) );
        QVERIFY ( select ( "文字" ) );
        edit->appendPlainText ( "校对完成" );
        QVERIFY ( select ( "表格" ) );
        QCOMPARE ( grid->item ( 2, 2 )->text (), QString ( "007" ) );
        QVERIFY ( select ( "插入列" ) );
        QCOMPARE ( grid->columnCount (), 4 );
        QVERIFY ( select ( "插入行" ) );
        QCOMPARE ( grid->rowCount (), 5 );
        review->resize ( 570, 390 );
        QCoreApplication::processEvents ();
        save ( review->grab ().toImage (), "narrow" );
        QVERIFY ( select ( "文字" ) );
        QVERIFY ( edit->toPlainText ().endsWith ( "校对完成" ) );
        auto cursor = edit->textCursor ();
        cursor.movePosition ( QTextCursor::End );
        cursor.movePosition ( QTextCursor::Left, QTextCursor::KeepAnchor, 4 );
        edit->setTextCursor ( cursor );
        QVERIFY ( select ( "翻译" ) );
        auto* dialog = review->findChild<QDialog*> ( "translation" );
        QVERIFY ( dialog );
        auto* input = dialog->findChild<QPlainTextEdit*> ( "translateSource" );
        QVERIFY ( input );
        QCOMPARE ( input->toPlainText (), QString ( "校对完成" ) );
        dialog->close ();
        QCoreApplication::processEvents ();
        review->close ();
    }
};
QTEST_MAIN ( RecognitionTest )
#include "recognition_tests.moc"
