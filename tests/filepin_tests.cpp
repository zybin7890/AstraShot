// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "profile.h"
#include "studio.h"
#include "ui.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QFile>
#include <QMenu>
#include <QMimeData>
#include <QScreen>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#ifdef Q_OS_WIN
// Supply this test executable's selection instead of touching a foreground Explorer window.
static QStringList selected;
QStringList        selectedExplorerFiles ()
{
    return selected;
}
#endif

class FilePins final : public QObject
{
    Q_OBJECT
    QTemporaryDir           root;
    QString                 photo, folder, document, motion;
    QList<QUrl>             opened;
    std::unique_ptr<Studio> app;

    static QList<PinWindow*> visiblePins ()
    {
        QList<PinWindow*> list;
        for ( auto w : QApplication::topLevelWidgets () )
            if ( auto p = qobject_cast<PinWindow*> ( w ); p && p->isVisible () )
                list << p;
        return list;
    }
    static void capture ( QWidget* w, const QString& name )
    {
        auto path = qEnvironmentVariable ( "ASTRASHOT_FILEPIN_SHOTS" );
        if ( !path.isEmpty () )
            QVERIFY ( w->grab ().save ( QDir ( path ).filePath ( name + ".png" ) ) );
    }
    static QList<QUrl> urls ( const QStringList& files )
    {
        QList<QUrl> result;
        for ( const auto& path : files )
            result << QUrl::fromLocalFile ( path );
        return result;
    }
    PinWindow* paste ( const QStringList& files, bool preview = false )
    {
        auto mime = new QMimeData;
        mime->setUrls ( urls ( files ) );
        if ( preview )
            mime->setImageData ( QImage ( photo ) );
        qApp->clipboard ()->setMimeData ( mime );
        app->invoke ( "pin" );
        const auto list = visiblePins ();
        return list.size () == 1 ? list.first () : nullptr;
    }
    static void menu ( PinWindow* pin, int row, QString caption, bool enabled = true )
    {
        bool   found = false;
        QTimer task;
        task.setSingleShot ( true );
        connect (
            &task,
            &QTimer::timeout,
            pin,
            [ & ]
            {
                auto popup = qobject_cast<QMenu*> ( QApplication::activePopupWidget () );
                if ( !popup )
                    for ( auto w : QApplication::topLevelWidgets () )
                        if ( w->isVisible () && qobject_cast<QMenu*> ( w ) )
                            popup = qobject_cast<QMenu*> ( w );
                QVERIFY ( popup );
                if ( caption == "复制此文件" )
                    capture ( popup, "menu" );
                for ( auto action : popup->actions () )
                {
                    if ( action->text ().section ( '\t', 0, 0 ) != caption )
                        continue;
                    found = action->isEnabled () == enabled;
                    if ( enabled && action->isEnabled () )
                    {
                        const auto point = popup->actionGeometry ( action ).center ();
                        QTest::mouseMove ( popup, point );
                        QTest::mouseClick ( popup, Qt::LeftButton, {}, point );
                    }
                    else
                        popup->close ();
                    return;
                }
                popup->close ();
            }
        );
        const QPoint origin ( 45, 32 + row * 46 );
        QTest::mouseMove ( pin, origin );
        task.start ( 40 );
        QTest::mouseClick ( pin, Qt::RightButton, {}, origin );
        QVERIFY2 ( found, qPrintable ( caption ) );
    }

public slots:
    void receive ( const QUrl& url )
    {
        opened << url;
    }

private slots:
    void initTestCase ()
    {
        QVERIFY ( root.isValid () );
        QCoreApplication::setOrganizationName ( "Tests" );
        QCoreApplication::setApplicationName ( "FilePins" );
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        for ( auto scope : { QSettings::UserScope, QSettings::SystemScope } )
            QSettings::setPath ( QSettings::IniFormat, scope, root.path () );
        qApp->setProperty ( "storageRoot", root.path () );
        QDesktopServices::setUrlHandler ( "file", this, "receive" );
        photo    = root.filePath ( "照片 01.png" );
        folder   = root.filePath ( "设计素材" );
        document = root.filePath ( "产品说明.txt" );
        motion   = root.filePath ( "三帧.gif" );
        QVERIFY ( QDir ().mkdir ( folder ) );
        QImage sample ( 72, 47, QImage::Format_RGB32 );
        sample.fill ( QColor ( "#549389" ) );
        QVERIFY ( sample.save ( photo ) );
        QFile small ( document ), gif ( motion );
        QVERIFY ( small.open ( QIODevice::WriteOnly ) && small.write ( QByteArray ( 1536, 'a' ) ) == 1536 );
        QVERIFY ( gif.open ( QIODevice::WriteOnly ) );
        QVERIFY (
            gif.write (
                QByteArray::fromBase64 (
                    "R0lGODlhBAACAIEAAAAAAP8AAAD/AAAA/yH/C05FVFNDQVBFMi4wAwEAAAAh+QQEDgAAACwAAAAABAACAAACBwzDMAzDMAUA"
                    "IfkEBB0AAAAsAAAAAAQAAgAAAgcURVEURVEFACH5BAQIAAAALAAAAAAEAAIAAAIHHMdxHMdxBQA7"
                )
            )
            > 0
        );
        theme ();
    }
    void init ()
    {
        opened.clear ();
        app = std::make_unique<Studio> ( false );
    }
    void cleanup ()
    {
        for ( auto pin : visiblePins () )
            pin->close ();
        QCoreApplication::sendPostedEvents ( nullptr, QEvent::DeferredDelete );
        app.reset ();
    }
    void cleanupTestCase ()
    {
        QDesktopServices::unsetUrlHandler ( "file" );
    }
    void mixedSelection ()
    {
        const QStringList files{ photo, document, folder };
        auto              pin = paste ( files, true );
        QVERIFY ( pin && pin->isFilePin () );
        QCOMPARE ( pin->view ().files, files );
        QVERIFY ( !pin->isAnimated () && !pin->isLive () && pin->view ().note.isEmpty () );
        QVERIFY ( pin->displayedImage ().textKeys ().isEmpty () );
        capture ( pin, "files" );
        QVERIFY ( QObject::disconnect ( pin, &PinWindow::locateFileRequested, nullptr, nullptr ) );
        QSignalSpy located ( pin, &PinWindow::locateFileRequested );
        menu ( pin, 1, "复制此文件" );
        QCOMPARE ( qApp->clipboard ()->mimeData ()->urls (), urls ( { document } ) );
        menu ( pin, 2, "复制此文件路径" );
        QCOMPARE ( qApp->clipboard ()->text (), QDir::toNativeSeparators ( folder ) );
        menu ( pin, 0, "复制所有文件" );
        QCOMPARE ( qApp->clipboard ()->mimeData ()->urls (), urls ( files ) );
        menu ( pin, 1, "复制所有文件路径" );
        QCOMPARE ( qApp->clipboard ()->text (), QDir::toNativeSeparators ( files.join ( '\n' ) ) );
        menu ( pin, 1, "在资源管理器中查看" );
        QCOMPARE ( located.size (), 1 );
        QCOMPARE ( located.first ().first ().toString (), document );
        menu ( pin, 0, "打开" );
        QCOMPARE ( opened, urls ( { photo } ) );
        QTest::mouseDClick ( pin, Qt::LeftButton, {}, QPoint ( 50, 78 ) );
        QCOMPARE ( opened, urls ( { photo, document } ) );
        QVERIFY ( pin->isVisible () );
        QTest::keyClick ( pin, Qt::Key_C, Qt::ControlModifier );
        QCOMPARE ( qApp->clipboard ()->mimeData ()->urls (), urls ( files ) );
        QTest::keyClick ( pin, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier );
        QCOMPARE ( qApp->clipboard ()->text (), QDir::toNativeSeparators ( files.join ( '\n' ) ) );
        QTest::keyClick ( pin, Qt::Key_Escape );
        app->invoke ( "restore" );
        QCOMPARE ( visiblePins ().size (), 1 );
        QCOMPARE ( visiblePins ().first ()->view ().files, files );
    }
    void oneFileAndMissing ()
    {
        const auto path = root.filePath ( "待移动.txt" );
        QVERIFY ( QFile::copy ( document, path ) );
        auto pin = paste ( { path } );
        QVERIFY ( pin && pin->isFilePin () );
        menu ( pin, 0, "复制文件路径" );
        QCOMPARE ( qApp->clipboard ()->text (), QDir::toNativeSeparators ( path ) );
        menu ( pin, 0, "复制文件" );
        QCOMPARE ( qApp->clipboard ()->mimeData ()->urls (), urls ( { path } ) );
        QVERIFY ( QFile::remove ( path ) );
        qApp->clipboard ()->setText ( "preserved" );
        QTest::mouseDClick ( pin, Qt::LeftButton, {}, QPoint ( 50, 32 ) );
        QVERIFY ( opened.isEmpty () );
        menu ( pin, 0, "打开", false );
        QTest::keyClick ( pin, Qt::Key_C, Qt::ControlModifier );
        QCOMPARE ( qApp->clipboard ()->text (), "preserved" );
        capture ( pin, "missing" );
        QVERIFY ( pin->isVisible () );
    }
    void manyItems ()
    {
        QStringList paths;
        for ( int i = 1; i <= 15; ++i )
        {
            auto path = root.filePath ( QString ( "批量文件与很长的一段名字 %1.txt" ).arg ( i ) );
            QVERIFY ( QFile::copy ( document, path ) );
            paths << path;
        }
        auto pin = paste ( paths );
        QVERIFY ( pin && pin->isFilePin () );
        const auto limit = pin->screen ()->availableGeometry ().size () / 3;
        QVERIFY ( pin->width () <= limit.width () && pin->height () <= limit.height () );
        QCOMPARE ( pin->view ().files, paths );
        capture ( pin, "summary" );
        QTest::keyClick ( pin, Qt::Key_C, Qt::ControlModifier );
        QCOMPARE ( qApp->clipboard ()->mimeData ()->urls (), urls ( paths ) );
    }
    void singleImage ()
    {
        auto pin = paste ( { photo } );
        QVERIFY ( pin && !pin->isFilePin () && !pin->isAnimated () );
        QCOMPARE ( pin->displayedImage (), QImage ( photo ) );
        QVERIFY ( pin->view ().files.isEmpty () );
    }
    void editedImageBeatsSourceFile ()
    {
        auto mime = new QMimeData;
        mime->setUrls ( urls ( { photo } ) );
        QImage safe ( 72, 47, QImage::Format_RGB32 );
        safe.fill ( Qt::black );
        mime->setImageData ( safe );
        qApp->clipboard ()->setMimeData ( mime );
        app->invoke ( "pin" );
        QCOMPARE ( visiblePins ().size (), 1 );
        QCOMPARE ( visiblePins ().first ()->displayedImage (), safe );
        QVERIFY ( visiblePins ().first ()->view ().files.isEmpty () );
    }
    void singleMotion ()
    {
        auto pin = paste ( { motion } );
        QVERIFY ( pin && !pin->isFilePin () && pin->isAnimated () );
    }
    void mixedMotion ()
    {
        auto pin = paste ( { motion, photo, folder } );
        QVERIFY ( pin && pin->isFilePin () && !pin->isAnimated () );
        QCOMPARE ( pin->view ().files, QStringList ( { motion, photo, folder } ) );
    }
    void plainText ()
    {
        qApp->clipboard ()->setText ( "普通文本" );
        app->invoke ( "pin" );
        QCOMPARE ( visiblePins ().size (), 1 );
        auto state = visiblePins ().first ()->view ();
        QCOMPARE ( state.note, "普通文本" );
        QVERIFY ( state.files.isEmpty () );
    }
    void mixedDrop ()
    {
        app->show ();
        QMimeData         mime;
        const QStringList paths{ document, folder, photo };
        mime.setUrls ( urls ( paths ) );
        QDragEnterEvent moving ( { 30, 30 }, Qt::MoveAction, &mime, Qt::LeftButton, {} );
        QApplication::sendEvent ( app.get (), &moving );
        QVERIFY ( !moving.isAccepted () );
        QDragEnterEvent enter ( { 30, 30 }, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, {} );
        QApplication::sendEvent ( app.get (), &enter );
        QVERIFY ( enter.isAccepted () );
        QDropEvent drop ( { 30, 30 }, Qt::CopyAction | Qt::MoveAction, &mime, Qt::LeftButton, {} );
        QApplication::sendEvent ( app.get (), &drop );
        QVERIFY ( drop.isAccepted () );
        QCOMPARE ( drop.dropAction (), Qt::CopyAction );
        QCOMPARE ( visiblePins ().size (), 1 );
        QCOMPARE ( visiblePins ().first ()->view ().files, paths );
    }
    void redactionDoesNotEnableLinks ()
    {
        PinWindow pin{ QImage ( photo ) };
        pin.setFiles ( { document } );
        auto view = pin.view ();
        view.zoom = .4;
        pin.restoreView ( view );
        QCOMPARE ( pin.zoomLevel (), .4 );
        PinView state;
        state.layers.base = QImage ( photo );
        state.layers.marks.append ( Mark{ Tool::Mosaic } );
        state.files = { document };
        pin.restoreView ( state );
        QVERIFY ( !pin.isFilePin () && pin.view ().files.isEmpty () );
    }
#ifdef Q_OS_WIN
    void explorerSelection ()
    {
        selected = {
            QDir::toNativeSeparators ( photo ),
            QDir::toNativeSeparators ( folder ),
            QDir::toNativeSeparators ( document )
        };
        app->invoke ( "pinSelected" );
        QCOMPARE ( visiblePins ().size (), 1 );
        QCOMPARE ( visiblePins ().first ()->view ().files, QStringList ( { photo, folder, document } ) );
    }
#endif
    void darkLayout ()
    {
        QFile style ( PixProfile::filePath () );
        QVERIFY ( style.open ( QIODevice::WriteOnly ) );
        style.write ( R"({"Appearance.ThemeMode":1})" );
        style.close ();
        PixProfile::load ();
        theme ();
        auto pin = paste ( { photo, document, folder } );
        QVERIFY ( pin && pin->isFilePin () );
        QVERIFY ( pin->displayedImage ().pixelColor ( 5, 5 ).lightness () < 110 );
        capture ( pin, "files-dark" );
    }
};

int main ( int argc, char** argv )
{
    qputenv ( "QT_QPA_PLATFORM", "offscreen" );
    QApplication app ( argc, argv );
    app.setQuitOnLastWindowClosed ( false );
    FilePins tests;
    return QTest::qExec ( &tests, argc, argv );
}
#include "filepin_tests.moc"
