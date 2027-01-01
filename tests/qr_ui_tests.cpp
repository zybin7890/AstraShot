// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "canvas.h"
#include "qrui.h"
#include "theme.h"

#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QSettings>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextBrowser>
#include <QtTest>

namespace
{
QImage qrSample ()
{
    // Segno 1.6.6, ECC M. The .invalid destination is intercepted in this process.
    auto bits = QByteArray::fromBase64 (
        "/kWz/BLfUG6e2Lt0AwXboV4uwWG9B/qqr+AEDQCW4JUHAaNSQomsfZNOe2wsJOXwwn4DvrkT/"
        "zM9qlst1BAmsjpt+KumYhb3Or8J+gBFbF/5Y6pQXmUfuiHPndfAt66LijsEcfQv7r69AA=="
    );
    QImage image ( 640, 400, QImage::Format_RGB32 );
    image.fill ( Qt::white );
    QPainter p ( &image );
    for ( int k = 0; k < 29 * 29; ++k )
        if ( uchar ( bits.at ( k / 8 ) ) & ( 0x80 >> ( k % 8 ) ) )
            p.fillRect ( 180 + ( k % 29 ) * 8, 60 + ( k / 29 ) * 8, 8, 8, Qt::black );
    return image;
}
void preview ( QWidget* w, const QString& name )
{
    const auto dir = qEnvironmentVariable ( "ASTRASHOT_TEST_PREVIEWS" );
    if ( !dir.isEmpty () )
        QVERIFY ( w->grab ().save ( dir + "/" + name + ".png" ) );
}
} // namespace

class WebActions final : public QObject
{
    Q_OBJECT
    QTemporaryDir     temp;
    QPointer<QWidget> owner;
    QList<QUrl>       opened;
    bool              layerVisible = false;
    bool              modalVisible = false;

public slots:
    void dispatch ( QUrl url )
    {
        opened << url;
        layerVisible = owner && owner->isVisible () && !owner->isMinimized ();
        modalVisible = qApp->activeModalWidget ();
    }

private slots:
    void initTestCase ()
    {
        QVERIFY ( temp.isValid () );
        QCoreApplication::setOrganizationName ( "AstraShotTest" );
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, temp.path () );
        Theme::apply ();
    }
    void init ()
    {
        opened.clear ();
        QDesktopServices::setUrlHandler ( "https", this, "dispatch" );
        QDesktopServices::setUrlHandler ( "http", this, "dispatch" );
    }
    void cleanup ()
    {
        if ( owner )
            delete owner.data ();
        QDesktopServices::unsetUrlHandler ( "https" );
        QDesktopServices::unsetUrlHandler ( "http" );
    }
    void directFromPixels ()
    {
        auto canvas = new Canvas ( qrSample (), true );
        owner       = canvas;
        canvas->resize ( 1040, 660 );
        canvas->show ();
        auto jump    = canvas->findChild<QPushButton*> ( "qrJump" );
        auto inspect = canvas->findChild<QPushButton*> ( "qrResult" );
        QVERIFY ( jump && inspect );
        QTRY_VERIFY ( jump->isVisible () && inspect->isVisible () );
        QVERIFY ( !jump->geometry ().intersects ( inspect->geometry () ) );
        QVERIFY ( opened.isEmpty () );
        preview ( canvas, "qr-selection" );
        const bool wayland = qApp->platformName ().startsWith ( "wayland" );
        if ( wayland )
            QTRY_VERIFY ( canvas->windowHandle ()->isExposed () );
        QSignalSpy stateChanges ( canvas->windowHandle (), &QWindow::windowStateChanged );
        QTest::mouseClick ( jump, Qt::LeftButton );
        QCOMPARE ( opened, QList<QUrl>{ QUrl ( "https://example.invalid/quick?id=1&v=2" ) } );
        QVERIFY ( !modalVisible );
        QCOMPARE ( layerVisible, wayland );
        if ( wayland )
        {
            // A later configure can clear Qt's minimized flag. Verify both
            // the transition and the actual loss of exposure on Wayland.
            QTRY_VERIFY ( stateChanges.contains ( { QVariant::fromValue ( Qt::WindowMinimized ) } ) );
            QTRY_VERIFY ( !canvas->windowHandle ()->isExposed () );
        }
        else
            QVERIFY ( canvas->isMinimized () );
    }
    void staleSelection ()
    {
        QWidget overlay;
        overlay.resize ( 960, 640 );
        overlay.show ();
        auto        pixels = qrSample ();
        SelectionQr scanner (
            &overlay,
            [ & ]
            {
                return pixels;
            }
        );
        scanner.position ( pixels.rect (), overlay.rect (), {} );
        auto jump = overlay.findChild<QPushButton*> ( "qrJump" );
        QVERIFY ( jump );
        QTRY_VERIFY ( jump->isVisible () );
        pixels.fill ( Qt::white );
        scanner.position ( pixels.rect ().translated ( 1, 0 ), overlay.rect (), {} );
        QVERIFY ( !jump->isVisible () );
        jump->click ();
        QVERIFY ( opened.isEmpty () );
    }
    void action_data ()
    {
        QTest::addColumn<QString> ( "via" );
        for ( QString path : { "url", "button", "return", "pin" } )
            QTest::newRow ( qPrintable ( path ) ) << path;
    }
    void action ()
    {
        QFETCH ( QString, via );
        const bool pin = via == "pin";
        owner          = pin ? new QWidget : static_cast<QWidget*> ( new Canvas ( qrSample () ) );
        owner->resize ( 1050, 640 );
        owner->show ();
        const QString raw = " \n\ufeffhttps://example.invalid/p?x=1&y=a%2Fb+c#go\r\n";
        inspectQr ( owner, qrSample (), { { raw, {} } } );
        QTRY_VERIFY ( qApp->activeModalWidget () );
        QPointer<QWidget> panel  = qApp->activeModalWidget ();
        auto              body   = panel->findChild<QTextBrowser*> ( "qrBody" );
        auto              button = panel->findChild<QPushButton*> ( "qrVisit" );
        QVERIFY ( button && button->isVisible () && body && body->isReadOnly () );
        QVERIFY ( opened.isEmpty () );
        if ( via == "url" )
        {
            QTextCursor cursor ( body->document () );
            cursor.setPosition ( 9 );
            const auto point = body->cursorRect ( cursor ).center ();
            QVERIFY ( !body->anchorAt ( point ).isEmpty () );
            QTest::mouseClick ( body->viewport (), Qt::LeftButton, {}, point );
        }
        else if ( via == "return" )
            QTest::keyClick ( body, Qt::Key_Return );
        else
            QTest::mouseClick ( button, Qt::LeftButton );
        QCOMPARE ( opened.size (), 1 );
        QCOMPARE ( opened.first ().toEncoded (), QByteArray ( "https://example.invalid/p?x=1&y=a%2Fb+c#go" ) );
        const bool wayland = qApp->platformName ().startsWith ( "wayland" );
        QCOMPARE ( layerVisible, pin || wayland );
        QCOMPARE ( modalVisible, wayland );
        QTRY_VERIFY ( !panel || !panel->isVisible () );
        if ( pin )
            QVERIFY ( owner && owner->isVisible () );
        else
            QTRY_VERIFY ( !owner );
    }
    void changeChoice ()
    {
        owner = new QWidget;
        owner->show ();
        const QList<QrCode> codes{
            { "www.example.invalid/a?b=2", {} },
            { "<a href='file:///bad'>text</a>", {} },
            { "https://user:pass@example.invalid", {} },
            { "file:///tmp/report", {} },
            { "javascript:alert(1)", {} },
            { "hello\nhttps://example.invalid/", {} },
            { "HTTP://127.0.0.1:5000/path", {} },
            { "example.invalid/路径", {} }
        };
        inspectQr ( owner, qrSample (), codes );
        QTRY_VERIFY ( qApp->activeModalWidget () );
        auto panel  = qApp->activeModalWidget ();
        auto choice = panel->findChild<QComboBox*> ();
        auto body   = panel->findChild<QTextBrowser*> ( "qrBody" );
        auto visit  = panel->findChild<QPushButton*> ( "qrVisit" );
        auto copy = panel->findChild<QPushButton*> ( "qrCopy" );
        QVERIFY ( choice && body && visit && copy );
        for ( int index : { 0, 1, 2, 3, 4, 5, 6, 7, 0 } )
        {
            choice->setCurrentIndex ( index );
            QCOMPARE ( body->toPlainText (), codes.at ( index ).text );
            QCOMPARE ( visit->isVisible (), index == 0 || index >= 6 );
            QCOMPARE ( copy->objectName (), visit->isVisible () ? "qrCopy" : "primary" );
            QVERIFY ( copy->isVisible () && copy->isEnabled () );
            QCOMPARE (
                body->document ()->begin ().begin ().fragment ().charFormat ().isAnchor (),
                visit->isVisible ()
            );
        }
        QVERIFY ( opened.isEmpty () );
        preview ( panel, "qr-results" );
        QTest::mouseClick ( visit, Qt::LeftButton );
        QCOMPARE ( opened, QList<QUrl>{ QUrl ( "https://www.example.invalid/a?b=2" ) } );
    }
    void retry ()
    {
        owner = new Canvas ( qrSample () );
        owner->resize ( 1000, 700 );
        owner->show ();
        QDesktopServices::setUrlHandler ( "https", this, "unavailableHandler" );
        inspectQr ( owner, qrSample (), { { "https://example.invalid", {} } } );
        QTRY_VERIFY ( qApp->activeModalWidget () );
        auto panel = qApp->activeModalWidget ();
        auto visit = panel->findChild<QPushButton*> ( "qrVisit" );
        QVERIFY ( visit );
        QTest::mouseClick ( visit, Qt::LeftButton );
        QVERIFY ( opened.isEmpty () && owner->isVisible () && panel->isVisible () );
        bool explained = false;
        for ( const auto* label : panel->findChildren<QLabel*> () )
            explained |= label->isVisible () && label->text ().contains ( "重试" );
        QVERIFY ( explained );
        preview ( panel, "qr-retry" );
        QDesktopServices::setUrlHandler ( "https", this, "dispatch" );
        QTest::mouseClick ( visit, Qt::LeftButton );
        QCOMPARE ( opened.size (), 1 );
        const bool wayland = qApp->platformName ().startsWith ( "wayland" );
        QCOMPARE ( layerVisible, wayland );
        QCOMPARE ( modalVisible, wayland );
        QTRY_VERIFY ( !qApp->activeModalWidget () && !owner );
    }
};

QTEST_MAIN ( WebActions )
#include "qr_ui_tests.moc"
