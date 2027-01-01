// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "avifsave.h"
#include "imaging.h"
#include "profile.h"
#include "quickfile.h"
#include "saveoptions.h"
#include "ui.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QImageReader>
#include <QImageWriter>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace SaveOptions;
class Saving : public QObject
{
    Q_OBJECT
    QTemporaryDir root;
    QImage        frame{ 221, 87, QImage::Format_ARGB32 };
private slots:
    void initTestCase ()
    {
        QVERIFY ( root.isValid () );
        QCoreApplication::setOrganizationName ( "Test" );
        QCoreApplication::setApplicationName ( "Saving" );
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        for ( auto scope : { QSettings::UserScope, QSettings::SystemScope } )
            QSettings::setPath ( QSettings::IniFormat, scope, root.path () );
        qApp->setProperty ( "storageRoot", root.path () );
        QFile profile ( PixProfile::filePath () );
        QVERIFY ( profile.open ( QIODevice::WriteOnly ) );
        profile.write ( R"({"Save.SaveQuality":100,"Save.AfterSaveActions":1})" );
        profile.close ();
        PixProfile::load ();
        QCOMPARE ( PixProfile::values ().value ( "Save.SaveQuality" ).toInt (), 100 );
        QVERIFY ( PixProfile::copyAfterSave () );
        theme ();
        frame.fill ( QColor ( "#3b87ce" ) );
        frame.setPixelColor ( 0, 0, Qt::transparent );
    }
    void init ()
    {
        QSettings ().clear ();
        QSettings ().setValue ( "folder", root.path () );
    }
    void cleanup ()
    {
        for ( auto window : qApp->topLevelWidgets () )
            if ( window->objectName () == "quickSaveNotice" )
                window->close ();
        QCoreApplication::sendPostedEvents ( nullptr, QEvent::DeferredDelete );
    }

    void templates ()
    {
        const Context
            ctx{ QDateTime ( QDate ( 2026, 12, 5 ), QTime ( 8, 9, 13, 41 ) ), frame.size (), "图/纸:样张", "Demo.exe" };
        QString error;
        QCOMPARE ( expand ( Rules::read ().manual, ctx, false, error ), "AstraShot_2026-12-05_08-09-13.png" );
        QCOMPARE (
            expand ( "$yyyy$/$MM$/%title#5%_%process!#3%_%width%x%height%_$$%%.png", ctx, true, error ),
            "2026/12/图-纸-样_Dem_221x87_$%.png"
        );
        QCOMPARE (
            expand ( "%timestampS%_%timestampMS%.png", ctx, false, error ),
            QString::number ( ctx.now.toSecsSinceEpoch () ) + "_" + QString::number ( ctx.now.toMSecsSinceEpoch () )
                + ".png"
        );
        QVERIFY ( !error.size () );
        for (
            auto invalid :
            { "a?.png",
                "%unknown%.png",
                "untitled.$yyyy.png",
                "broken%width.png",
                ".png",
                "a.bad",
                "AUX.png",
                "../bad.png",
                "/abs.png",
                "C:/file.jpg",
                "d//img.png",
                "$HH:mm$.png",
                "$wrong$.png" }
        )
        {
            QVERIFY2 ( expand ( invalid, ctx, true, error ).isEmpty (), invalid );
            QVERIFY ( !error.isEmpty () );
        }
        QVERIFY ( expand ( "sub/file.png", ctx, false, error ).isEmpty () );
        auto unique = expand ( "%uuidv7%.png", ctx, false, error );
        QVERIFY ( unique.size () == 40 && unique.at ( 14 ) == '7' );
        QCOMPARE ( resolveFolder ( "%MYDESKTOP%/Shots" ), defaultFolder () + "/Shots" );
        QCOMPARE ( resolveFolder ( "%USERPROFILE%/Shots" ), QDir::homePath () + "/Shots" );
        QVERIFY ( resolveFolder ( "%invalid%/a" ).isEmpty () );
    }

    void failedWrite ()
    {
        QFile obstacle ( root.filePath ( "exists.txt" ) );
        QVERIFY ( obstacle.open ( QIODevice::WriteOnly ) && obstacle.write ( "keep" ) == 4 );
        obstacle.close ();
        QSettings ().setValue ( "folder", obstacle.fileName () + "/save" );
        qApp->clipboard ()->setText ( "unchanged" );
        QString warning, located;
        QTimer::singleShot (
            50,
            this,
            [ & ]
            {
                auto box = qobject_cast<QMessageBox*> ( QApplication::activeModalWidget () );
                QVERIFY ( box );
                warning = box->windowTitle ();
                box->accept ();
            }
        );
        QVERIFY ( !save (
            nullptr,
            frame,
            true,
            [ & ] ( const QString& file )
            {
                located = file;
            }
        ) );
        QCOMPARE ( warning, "无法保存图片" );
        QVERIFY ( located.isEmpty () );
        QCOMPARE ( qApp->clipboard ()->text (), "unchanged" );
        QVERIFY ( obstacle.open ( QIODevice::ReadOnly ) );
        QCOMPARE ( obstacle.readAll (), "keep" );
        QVERIFY ( !QSettings ().contains ( "save/manualName" ) );
        const auto path = root.filePath ( "failed.png" );
        QString    error;
        QVERIFY ( quickWrite (
            path,
            false,
            [] ( const QString& )
            {
                return false;
            },
            error
        )
                .isEmpty () );
        QVERIFY ( !QFile::exists ( path ) );
        for ( auto window : qApp->topLevelWidgets () )
            QVERIFY ( window->objectName () != "quickSaveNotice" || !window->isVisible () );
    }

    void motionKeepsOriginal ()
    {
        const auto gif = QByteArray::fromBase64 (
            "R0lGODlhBAACAIEAAAAAAP8AAAD/AAAA/yH/C05FVFNDQVBFMi4wAwEAAAAh+QQEDgAAACwAAAAABAACAAACBwzDMAzDMAUA"
            "IfkEBB0AAAAsAAAAAAQAAgAAAgcURVEURVEFACH5BAQIAAAALAAAAAAEAAIAAAIHHMdxHMdxBQA7"
        );
        auto rules   = Rules::read ();
        rules.manual = "手动.jpg";
        rules.quick  = "动画/%title%.jpg";
        rules.notify = false;
        rules.store ();
        QWidget pin;
        pin.setWindowTitle ( "蓝色/标注 · AstraShot" );
        QVERIFY ( save ( &pin, frame, true, {}, { "gif", gif } ) );
        auto target = root.filePath ( "动画/蓝色-标注.gif" );
        QCOMPARE ( qApp->clipboard ()->mimeData ()->urls ().first ().toLocalFile (), target );
        QFile data ( target );
        QVERIFY ( data.open ( QIODevice::ReadOnly ) );
        QCOMPARE ( data.readAll (), gif );
        if ( QImageReader::supportedImageFormats ().contains ( "gif" ) )
            QCOMPARE ( QImageReader ( target ).imageCount (), 3 );
        QCOMPARE ( Rules::read ().manual, "手动.jpg" );
    }

    void quickNamesAndNotification ()
    {
        auto rules  = Rules::read ();
        rules.quick = "保存样本/%width%x%height%.png";
        rules.store ();
        const auto base = root.filePath ( "保存样本/221x87" );
        QString    shown;
        auto       locate = [ & ] ( const QString& path )
        {
            shown = path;
        };
        for ( auto suffix : { ".png", "_1.png", "_2.png" } )
        {
            QVERIFY ( save ( nullptr, frame, true, locate ) );
            auto payload = qApp->clipboard ()->mimeData ();
            QVERIFY ( payload->hasImage () && payload->hasUrls () );
            QCOMPARE ( payload->urls ().first ().toLocalFile (), base + suffix );
            QCOMPARE ( QImage ( base + suffix ).convertToFormat ( frame.format () ), frame );
            QCOMPARE ( qApp->clipboard ()->image (), frame );
            QCoreApplication::sendPostedEvents ( nullptr, QEvent::DeferredDelete );
        }
        QVERIFY ( shown.isEmpty () );
        QWidget* notice = nullptr;
        for ( auto top : qApp->topLevelWidgets () )
            if ( top->objectName () == "quickSaveNotice" && top->isVisible () )
            {
                QVERIFY ( !notice );
                notice = top;
            }
        QVERIFY ( notice );
        QVERIFY ( notice->testAttribute ( Qt::WA_ShowWithoutActivating ) );
        QVERIFY ( notice->windowFlags ().testFlag ( Qt::WindowDoesNotAcceptFocus ) );
        auto find = notice->findChild<QPushButton*> ( "showSavedFile" );
        QVERIFY ( find );
        QTest::mouseClick ( find, Qt::LeftButton );
        QCOMPARE ( shown, base + "_2.png" );
        QVERIFY ( !notice->isVisible () );
        rules.notify    = false;
        rules.overwrite = true;
        rules.store ();
        auto changed = frame;
        changed.fill ( Qt::yellow );
        QVERIFY ( save ( nullptr, changed, true, locate ) );
        QCOMPARE ( QImage ( base + ".png" ).convertToFormat ( frame.format () ), changed );
        QCOMPARE ( QImage ( base + "_1.png" ).convertToFormat ( frame.format () ), frame );
        QCOMPARE ( QImage ( base + "_2.png" ).convertToFormat ( frame.format () ), frame );
        for ( auto top : qApp->topLevelWidgets () )
            QVERIFY ( top->objectName () != "quickSaveNotice" || !top->isVisible () );
        QCOMPARE ( shown, base + "_2.png" );
    }

    void formats ()
    {
        auto rules           = Rules::read ();
        rules.notify         = false;
        const auto available = QImageWriter::supportedImageFormats ();
        for ( QByteArray ext : { "png", "jpg", "jpeg", "tiff", "tif", "webp", "bmp" } )
        {
            if ( !available.contains ( ext ) )
                continue;
            rules.quick = QString ( "格式.%1" ).arg ( QString::fromLatin1 ( ext ) );
            rules.store ();
            QVERIFY ( save ( nullptr, frame, true ) );
            auto         path = root.filePath ( rules.quick );
            QImageReader reader ( path );
            reader.setDecideFormatFromContent ( true );
            const auto loaded = reader.read ();
            QVERIFY2 ( !loaded.isNull (), qPrintable ( reader.errorString () ) );
            QCOMPARE ( loaded.size (), frame.size () );
            if ( ext == "jpg" || ext == "jpeg" )
            {
                QCOMPARE ( QImageReader::imageFormat ( path ), "jpeg" );
                QVERIFY ( qGray ( loaded.pixel ( 0, 0 ) ) > 230 );
            }
            else if ( ext == "bmp" )
                QCOMPARE ( loaded.pixelColor ( 0, 0 ), QColor ( Qt::white ) );
            else
                QCOMPARE ( loaded.pixelColor ( 0, 0 ).alpha (), 0 );
            if ( ext == "tif" || ext == "tiff" )
            {
                QVERIFY ( qAbs ( loaded.dotsPerMeterX () - 11811 ) < 3 );
                QVERIFY ( qAbs ( loaded.dotsPerMeterY () - 11811 ) < 3 );
            }
            qInfo () << "read back" << ext << loaded.size () << loaded.dotsPerMeterX ();
        }
    }

    void avif ()
    {
        const bool available = canSaveAvif ();
        if ( auto expected = qEnvironmentVariable ( "ASTRASHOT_EXPECT_AVIF" ); !expected.isEmpty () )
            QCOMPARE ( available, expected == "1" );
        auto rules  = Rules::read ();
        int  fields = 0, offered = 0;
        QTimer::singleShot (
            50,
            this,
            [ & ]
            {
                auto dialog = qobject_cast<QDialog*> ( QApplication::activeModalWidget () );
                QVERIFY ( dialog );
                for ( auto box : dialog->findChildren<QComboBox*> () )
                    if ( box->findText ( "PNG" ) >= 0 )
                    {
                        ++fields;
                        offered += box->findText ( "AVIF" ) >= 0;
                    }
                dialog->reject ();
            }
        );
        edit ( nullptr, root.path (), rules );
        QCOMPARE ( fields, 2 );
        QCOMPARE ( offered, available ? 2 : 0 );
        QString    error;
        const auto name = expand ( "透明 样本.avif", {}, true, error );
        QCOMPARE ( !name.isEmpty (), available );
        if ( !available )
        {
            const auto path = root.filePath ( "旧数据.avif" );
            QFile      old ( path );
            QVERIFY ( old.open ( QIODevice::WriteOnly ) && old.write ( "keep" ) == 4 );
            old.close ();
            QVERIFY ( !writePicture ( frame, path, error ) );
            QVERIFY ( old.open ( QIODevice::ReadOnly ) );
            QCOMPARE ( old.readAll (), "keep" );
            qInfo () << "AVIF hidden in both menus, unavailable encoder did not overwrite an existing file";
            return;
        }
        QImage sample ( 151, 97, QImage::Format_ARGB32 );
        for ( int y = 0; y < sample.height (); ++y )
            for ( int x = 0; x < sample.width (); ++x )
                sample.setPixel (
                    x,
                    y,
                    qRgba (
                        x * 7 + y * 2,
                        x * 5 + y * 11,
                        x * 3 + y * 17,
                        y < 12 && x < 45 ? ( x < 20 ? 0 : 255 ) : x * 13 + y * 3
                    )
                );
        rules.notify = false;
        rules.quick  = "中文 目录/透明 样本.avif";
        rules.store ();
        const auto destination = qEnvironmentVariable ( "ASTRASHOT_AVIF_SHOTS" );
        for ( int i = 0; i < 3; ++i )
        {
            const int quality = i == 1 ? 45 : 100;
            QFile     profile ( PixProfile::filePath () );
            QVERIFY ( profile.open ( QIODevice::WriteOnly ) );
            profile.write (
                QString ( R"({"Save.SaveQuality":%1,"Save.AfterSaveActions":1})" ).arg ( quality ).toUtf8 ()
            );
            profile.close ();
            PixProfile::load ();
            auto input = i == 2 ? sample.convertToFormat ( QImage::Format_RGB32 ) : sample;
            QVERIFY ( save ( nullptr, input, true ) );
            auto path   = qApp->clipboard ()->mimeData ()->urls ().value ( 0 ).toLocalFile ();
            auto suffix = i ? "_" + QString::number ( i ) : QString ();
            QCOMPARE ( path, root.filePath ( "中文 目录/透明 样本" + suffix + ".avif" ) );
            QFile file ( path );
            QVERIFY ( file.open ( QIODevice::ReadOnly ) );
            const auto bytes = file.readAll ();
            QVERIFY ( bytes.mid ( 4, 4 ) == "ftyp" && bytes.left ( 64 ).contains ( "avif" ) );
            if ( i < 2 )
                QVERIFY ( bytes.contains ( "auxC" ) );
            qInfo () << "AVIF" << quality << input.size () << bytes.size () << "alpha source"
                     << input.hasAlphaChannel ();
            if ( !destination.isEmpty () )
            {
                QFile copy ( QDir ( destination ).filePath ( QFileInfo ( path ).fileName () ) );
                QVERIFY ( copy.open ( QIODevice::WriteOnly ) && copy.write ( bytes ) == bytes.size () );
            }
        }
    }

    void manualSave ()
    {
        auto rules   = Rules::read ();
        rules.manual = "手动_%width%.png";
        rules.quick  = "快速.png";
        rules.notify = false;
        rules.store ();
        auto run = [ & ] ( const QString& initial, const QString& file, const QString& filter, bool cancel )
        {
            QTimer timeout;
            timeout.setSingleShot ( true );
            connect (
                &timeout,
                &QTimer::timeout,
                this,
                []
                {
                    if ( auto box = QApplication::activeModalWidget () )
                        box->close ();
                    QFAIL ( "Save dialog was not resolved" );
                }
            );
            timeout.start ( 3000 );
            QTimer::singleShot (
                50,
                &timeout,
                [ & ]
                {
                    auto d = qobject_cast<QFileDialog*> ( QApplication::activeModalWidget () );
                    QVERIFY ( d );
                    QCOMPARE ( QFileInfo ( d->selectedFiles ().value ( 0 ) ).fileName (), initial );
                    if ( cancel )
                    {
                        d->reject ();
                        return;
                    }
                    if ( !filter.isEmpty () )
                    {
                        auto format = d->findChild<QComboBox*> ( "fileTypeCombo" );
                        QVERIFY ( format );
                        auto i = format->findText ( filter, Qt::MatchStartsWith );
                        QVERIFY ( i >= 0 );
                        format->setCurrentIndex ( i );
                        emit format->activated ( i );
                    }
                    if ( !file.isEmpty () )
                    {
                        auto edit = d->findChild<QLineEdit*> ( "fileNameEdit" );
                        QVERIFY ( edit );
                        // An offscreen dialog can keep the existing file selected even after a text edit.
                        edit->clearFocus ();
                        d->selectFile ( d->directory ().filePath ( file ) );
                        QCOMPARE ( edit->text (), file );
                        QCOMPARE ( QFileInfo ( d->selectedFiles ().value ( 0 ) ).fileName (), file );
                    }
                    auto dialogButtons = d->findChild<QDialogButtonBox*> ();
                    QVERIFY ( dialogButtons );
                    auto ok = dialogButtons->button ( QDialogButtonBox::Save );
                    QVERIFY ( ok && ok->isEnabled () );
                    QTest::mouseClick ( ok, Qt::LeftButton );
                }
            );
            QCOMPARE ( save ( nullptr, frame, false ), !cancel );
        };
        if ( !QImageWriter::supportedImageFormats ().contains ( "jpg" ) )
            QSKIP ( "JPEG plugin is unavailable" );
        run ( "手动_221.png", {}, "JPEG", false );
        QCOMPARE ( Rules::read ().manual, "手动_%width%.jpg" );
        QCOMPARE ( QImageReader::imageFormat ( root.filePath ( "手动_221.jpg" ) ), "jpeg" );
        run ( "手动_221.jpg", {}, {}, true );
        QCOMPARE ( Rules::read ().manual, "手动_%width%.jpg" );
        run ( "手动_221.jpg", "再存", {}, false );
        QCOMPARE ( QImageReader::imageFormat ( root.filePath ( "再存.jpg" ) ), "jpeg" );
        auto updated     = Rules::read ();
        updated.remember = false;
        updated.store ();
        run ( "手动_221.jpg", "另一张.png", {}, false );
        QCOMPARE ( QImageReader::imageFormat ( root.filePath ( "另一张.png" ) ), "png" );
        QCOMPARE ( Rules::read ().manual, "手动_%width%.jpg" );
        QCOMPARE ( Rules::read ().quick, "快速.png" );
        QVERIFY ( save ( nullptr, frame, true ) );
        QCOMPARE ( QImageReader::imageFormat ( root.filePath ( "快速.png" ) ), "png" );
        auto avifSettings     = Rules::read ();
        avifSettings.remember = true;
        if ( canSaveAvif () )
        {
            avifSettings.store ();
            run ( "手动_221.jpg", "保存为 AVIF", "AVIF", false );
            QCOMPARE ( Rules::read ().manual, "手动_%width%.avif" );
            QFile written ( root.filePath ( "保存为 AVIF.avif" ) );
            QVERIFY ( written.open ( QIODevice::ReadOnly ) && written.read ( 64 ).contains ( "avif" ) );
            run ( "手动_221.avif", {}, {}, true );
        }
        else
        {
            avifSettings.manual = "手动_%width%.avif";
            avifSettings.store ();
            run ( "手动_221.png", {}, {}, true );
        }
    }

    void editAndCancel ()
    {
        auto       rules  = Rules::read ();
        const auto manual = rules.manual;
        for ( bool accept : { false, true } )
        {
            QTimer::singleShot (
                50,
                this,
                [ & ]
                {
                    auto d = qobject_cast<QDialog*> ( QApplication::activeModalWidget () );
                    QVERIFY ( d );
                    QTimer::singleShot ( 2000, d, &QDialog::reject );
                    auto name       = d->findChild<QLineEdit*> ( "quickName" );
                    auto manualName = d->findChild<QLineEdit*> ( "manualName" );
                    auto ok         = d->findChild<QPushButton*> ( "primary" );
                    QVERIFY ( name && manualName && ok );
                    name->setText ( "../a.png" );
                    QVERIFY ( !ok->isEnabled () );
                    name->setText ( "$yyyy$/a.png" );
                    QVERIFY ( ok->isEnabled () );
                    manualName->setText ( "%width%_1.png" );
                    for ( auto box : d->findChildren<QCheckBox*> () )
                        box->click ();
                    if ( accept )
                        QTest::mouseClick ( ok, Qt::LeftButton );
                    else
                        d->reject ();
                }
            );
            edit ( nullptr, root.path (), rules );
            QCOMPARE ( rules.manual, accept ? "%width%_1.png" : manual );
            QCOMPARE ( rules.remember, !accept );
            QCOMPARE ( rules.notify, !accept );
            QCOMPARE ( Rules::read ().manual, manual );
        }
        rules.store ();
        QCOMPARE ( Rules::read ().manual, "%width%_1.png" );
        QCOMPARE ( Rules::read ().quick, "$yyyy$/a.png" );
    }
};

int main ( int argc, char** argv )
{
    qputenv ( "QT_QPA_PLATFORM", "offscreen" );
    QApplication::setAttribute ( Qt::AA_DontUseNativeDialogs );
    QApplication app ( argc, argv );
    app.setQuitOnLastWindowClosed ( false );
    Saving tests;
    return QTest::qExec ( &tests, argc, argv );
}
#include "saveoptions_tests.moc"
