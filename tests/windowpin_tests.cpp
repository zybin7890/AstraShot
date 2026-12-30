// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "pin_window.h"
#include "windowpin.h"

#include <memory>
#include <QApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QProcess>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
#include <QtCore/qt_windows.h>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWheelEvent>
#include <QWidget>

namespace
{
// This test manipulates only its own windows, on a non-interactive desktop.
QString desktopName ()
{
    wchar_t name[ 128 ]{};
    DWORD   n = 0;
    if ( GetUserObjectInformationW ( GetThreadDesktop ( GetCurrentThreadId () ), UOI_NAME, name, sizeof name, &n ) )
        return QString::fromWCharArray ( name );
    return {};
}
constexpr UINT change  = WM_APP + 21;
constexpr UINT stall   = WM_APP + 22;
constexpr UINT protect = WM_APP + 23;
const QColor   colors[]{ QColor ( "#ce2151" ), QColor ( "#079771" ), QColor ( "#2751ca" ), QColor ( "#e88432" ) };
const QColor   marker ( "#102139" );
const QColor   stripe ( "#ffe698" );
int            current = 0;
QString        title ( qint64 id )
{
    return "AstraShot Window Pin Test " + QString::number ( id );
}
void position ( HWND window )
{
    ShowWindow ( window, SW_SHOWNOACTIVATE );
    SetWindowPos ( window, HWND_TOP, 150, 110, 300, 220, SWP_NOACTIVATE | SWP_SHOWWINDOW );
    UpdateWindow ( window );
}
void paint ( HWND window, HDC dc )
{
    RECT r{};
    GetClientRect ( window, &r );
    const auto brush = HBRUSH ( GetStockObject ( DC_BRUSH ) );
    auto       color = colors[ current ];
    SetDCBrushColor ( dc, RGB ( color.red (), color.green (), color.blue () ) );
    FillRect ( dc, &r, brush );
    auto bottom = r;
    bottom.top  = 96;
    SetDCBrushColor ( dc, RGB ( stripe.red (), stripe.green (), stripe.blue () ) );
    FillRect ( dc, &bottom, brush );
    SetDCBrushColor ( dc, RGB ( marker.red (), marker.green (), marker.blue () ) );
    r.right = 34;
    FillRect ( dc, &r, brush );
}
LRESULT CALLBACK procedure ( HWND window, UINT message, WPARAM value, LPARAM data )
{
    switch ( message )
    {
    case WM_PAINT:
    {
        PAINTSTRUCT state{};
        paint ( window, BeginPaint ( window, &state ) );
        EndPaint ( window, &state );
        return 0;
    }
    case WM_PRINTCLIENT:
        paint ( window, reinterpret_cast<HDC> ( value ) );
        return 0;
    case change:
        current = int ( value % 4 );
        InvalidateRect ( window, nullptr, FALSE );
        UpdateWindow ( window );
        return 0;
    case stall:
        Sleep ( 500 );
        return 0;
    case protect:
        return SetWindowDisplayAffinity ( window, DWORD ( value ) );
    case WM_DESTROY:
        qApp->quit ();
        return 0;
    default:
        return DefWindowProcW ( window, message, value, data );
    }
}
class Sample final : public QWidget
{
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.fillRect ( rect (), colors[ current ] );
        p.fillRect ( QRectF ( 0, 96.0 / devicePixelRatioF (), width (), height () ), stripe );
        p.fillRect ( QRectF ( 0, 0, 34.0 / devicePixelRatioF (), height () ), marker );
    }
    bool nativeEvent ( const QByteArray& name, void* data, qintptr* result ) override
    {
        const auto m = static_cast<MSG*> ( data );
        if ( m->message != change )
            return QWidget::nativeEvent ( name, data, result );
        current = int ( m->wParam % 4 );
        repaint ();
        *result = 0;
        return true;
    }
};
int runChild ( bool native )
{
    const auto caption = title ( QCoreApplication::applicationPid () );
    if ( native )
    {
        WNDCLASSW cls{};
        cls.hInstance     = GetModuleHandleW ( nullptr );
        cls.lpfnWndProc   = procedure;
        cls.lpszClassName = L"AstraShotWindowPinGdiTest";
        if ( !RegisterClassW ( &cls ) )
            return 2;
        const auto w = CreateWindowExW (
            0,
            cls.lpszClassName,
            caption.toStdWString ().c_str (),
            WS_POPUP,
            150,
            110,
            300,
            220,
            nullptr,
            nullptr,
            cls.hInstance,
            nullptr
        );
        if ( !w )
            return 3;
        position ( w );
        return QApplication::exec ();
    }
    Sample sample;
    sample.setWindowFlags ( Qt::Window | Qt::FramelessWindowHint );
    sample.setWindowTitle ( caption );
    sample.show ();
    position ( reinterpret_cast<HWND> ( sample.winId () ) );
    return QApplication::exec ();
}
} // namespace

class WindowPinTests final : public QObject
{
    Q_OBJECT
private slots:
    void followsWindow_data ()
    {
        QTest::addColumn<bool> ( "native" );
        QTest::newRow ( "Win32" ) << true;
        QTest::newRow ( "Qt" ) << false;
    }
    void followsWindow ()
    {
        QFETCH ( bool, native );
        QProcess child;
        auto     name = desktopName ().toStdWString ();
        child.setCreateProcessArgumentsModifier (
            [ & ] ( QProcess::CreateProcessArguments* args )
            {
                args->startupInfo->lpDesktop = name.data ();
            }
        );
        child.start ( QCoreApplication::applicationFilePath (), { native ? "--gdi" : "--qt" } );
        QVERIFY ( child.waitForStarted () );
        HWND       w       = nullptr;
        const auto release = qScopeGuard (
            [ & ]
            {
                if ( child.state () == QProcess::NotRunning )
                    return;
                if ( w )
                    PostMessageW ( w, WM_CLOSE, 0, 0 );
                if ( !child.waitForFinished ( 2000 ) )
                {
                    child.kill ();
                    child.waitForFinished ();
                }
            }
        );
        auto screen = QGuiApplication::primaryScreen ();
        QVERIFY ( screen );
        MONITORINFO mon{};
        mon.cbSize = sizeof mon;
        QVERIFY ( GetMonitorInfoW ( MonitorFromPoint ( { 0, 0 }, MONITOR_DEFAULTTOPRIMARY ), &mon ) );
        const QSize extent ( mon.rcMonitor.right - mon.rcMonitor.left, mon.rcMonitor.bottom - mon.rcMonitor.top );
        const auto  caption = title ( child.processId () );
        QTRY_VERIFY_WITH_TIMEOUT (
            ( w = FindWindowW ( nullptr, caption.toStdWString ().c_str () ) ) && IsWindowVisible ( w ),
            3000
        );
        DWORD pid = 0;
        QVERIFY ( GetWindowThreadProcessId ( w, &pid ) && pid == child.processId () );
        QWidget cover;
        cover.setWindowFlags ( Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint );
        cover.setStyleSheet ( "background:#7744cc;" );
        cover.show ();
        auto overlay = reinterpret_cast<HWND> ( cover.winId () );
        QVERIFY ( SetWindowPos ( overlay, HWND_TOPMOST, 90, 90, 570, 340, SWP_NOACTIVATE | SWP_SHOWWINDOW ) );
        QTest::qWait ( 80 );
        QCOMPARE ( WindowFromPoint ( { 210, 160 } ), overlay );
        QString     error;
        const QRect area ( 120, 130, 180, 105 );
        QVERIFY ( !WindowPin::create ( screen, extent, { -1, 20, 20, 20 }, error ) );
        QVERIFY ( !WindowPin::create ( screen, extent + QSize ( 1, 0 ), area, error ) );
        std::unique_ptr<WindowPin> stream ( WindowPin::create ( screen, extent, area, error ) );
        QVERIFY2 ( stream, qPrintable ( error ) );
        QCOMPARE ( stream->title (), caption );
        QCOMPARE ( stream->selection (), QRect ( 150, 130, 150, 105 ) );
        QImage last;
        int    count = 0;
        connect (
            stream.get (),
            &WindowPin::frameReady,
            &cover,
            [ & ] ( QImage frame )
            {
                last = frame;
                ++count;
            }
        );
        auto matches = [ & ] ( int i )
        {
            return !last.isNull () && last.pixelColor ( 100, 50 ) == colors[ i ]
                && last.pixelColor ( 10, 50 ) == marker;
        };
        auto showColor = [ & ] ( int i )
        {
            return PostMessageW ( w, change, i, 0 );
        };
        stream->setActive ( true );
        QTRY_VERIFY_WITH_TIMEOUT ( !last.isNull (), 4000 );
        QCOMPARE ( last.size (), stream->selection ().size () );
        QVERIFY ( !stream->sourceHidden () );
        QCOMPARE ( last.pixelColor ( 100, 50 ), colors[ 0 ] );
        QCOMPARE ( last.pixelColor ( 10, 50 ), marker );
        QVERIFY ( showColor ( 1 ) );
        QTRY_VERIFY_WITH_TIMEOUT ( matches ( 1 ), 2000 );
        QVERIFY ( SetWindowPos ( w, nullptr, 270, 160, 300, 220, SWP_NOACTIVATE | SWP_NOZORDER ) );
        QCOMPARE ( WindowFromPoint ( { 345, 220 } ), overlay );
        QVERIFY ( showColor ( 2 ) );
        QTRY_VERIFY_WITH_TIMEOUT ( matches ( 2 ), 2000 );
        ShowWindowAsync ( w, SW_MINIMIZE );
        QTRY_COMPARE_WITH_TIMEOUT ( stream->state (), WindowPin::State::Minimized, 2000 );
        int paused = count;
        QVERIFY ( showColor ( 3 ) );
        QTest::qWait ( 325 );
        QCOMPARE ( count, paused );
        ShowWindowAsync ( w, SW_RESTORE );
        QTRY_COMPARE_WITH_TIMEOUT ( stream->state (), WindowPin::State::Live, 2000 );
        QTRY_VERIFY_WITH_TIMEOUT ( matches ( 3 ), 2000 );
        stream->setActive ( false );
        QTest::qWait ( 100 );
        paused = count;
        QVERIFY ( showColor ( 0 ) );
        QTest::qWait ( 130 );
        QCOMPARE ( count, paused );
        stream->setActive ( true );
        QTRY_VERIFY_WITH_TIMEOUT ( matches ( 0 ), 2000 );
        qInfo () << "Center selection clipped to" << last.size ()
                 << "under an opaque cover. Move, minimize, restore and hide passed.";

        // A second capture of the same test window drives a real PinWindow.
        // Keep the first subscription running as an independent reference.
        PinWindow pin ( last );
        pin.setAttribute ( Qt::WA_DeleteOnClose, false );
        QPointer<WindowPin> feed = WindowPin::create ( screen, extent, area.translated ( 120, 50 ), error, &pin );
        QVERIFY2 ( feed, qPrintable ( error ) );
        pin.setWindowSource ( feed );
        pin.show ();
        QVERIFY ( pin.isLive () );
        QVERIFY ( showColor ( 1 ) );
        QTRY_VERIFY_WITH_TIMEOUT ( matches ( 1 ) && pin.displayedImage () == last, 3000 );
        QCOMPARE ( last.pixelColor ( 112, 89 ), stripe );
        const auto original = last;
        QTest::keyClick ( &pin, Qt::Key_1 );
        QCOMPARE ( pin.displayedImage ().size (), QSize ( 105, 150 ) );
        QCOMPARE ( pin.displayedImage ().pixelColor ( 15, 112 ), stripe );
        QCOMPARE ( pin.displayedImage ().pixelColor ( 54, 10 ), marker );
        QTest::keyClick ( &pin, Qt::Key_2 );
        QCOMPARE ( pin.displayedImage (), original );
        QTest::keyClick ( &pin, Qt::Key_3 );
        QCOMPARE ( pin.displayedImage ().pixelColor ( 139, 50 ), marker );
        QTest::keyClick ( &pin, Qt::Key_4 );
        QCOMPARE ( pin.displayedImage ().pixelColor ( 37, 15 ), stripe );
        QTest::keyClick ( &pin, Qt::Key_0 );
        QCOMPARE ( pin.displayedImage (), original );
        QTest::keyClick ( &pin, Qt::Key_2 );
        QVERIFY ( showColor ( 2 ) );
        QTRY_VERIFY_WITH_TIMEOUT ( matches ( 2 ) && pin.displayedImage ().pixelColor ( 50, 49 ) == colors[ 2 ], 2000 );
        QCOMPARE ( pin.displayedImage ().pixelColor ( 89, 37 ), stripe );

        const auto  center = pin.rect ().center ();
        QWheelEvent zoom (
            center,
            pin.mapToGlobal ( center ),
            {},
            { 0, 120 },
            Qt::NoButton,
            Qt::NoModifier,
            Qt::NoScrollPhase,
            false
        );
        QApplication::sendEvent ( &pin, &zoom );
        QTest::keyClick ( &pin, Qt::Key_BracketLeft );
        pin.move ( 140, 190 );
        const auto before = pin.view ();
        QCOMPARE ( before.zoom, 1.1 );
        QCOMPARE ( before.alpha, .9 );
        const auto frozen = pin.displayedImage ();
        QTest::keyClick ( &pin, Qt::Key_P );
        QVERIFY ( !pin.isLive () );
        QTRY_VERIFY ( feed.isNull () );
        QVERIFY ( showColor ( 3 ) );
        QTRY_VERIFY_WITH_TIMEOUT ( matches ( 3 ), 2000 );
        QTest::qWait ( 125 );
        QCOMPARE ( pin.displayedImage (), frozen );
        QCOMPARE ( pin.view ().position, before.position );
        QCOMPARE ( pin.view ().zoom, before.zoom );
        QCOMPARE ( pin.view ().alpha, before.alpha );
        qInfo () << "Pin keys 1/2/3/4/0, live rotation and P retained" << before.position << before.zoom
                 << before.alpha;

        QVERIFY ( PostMessageW ( w, WM_CLOSE, 0, 0 ) );
        QTRY_COMPARE_WITH_TIMEOUT ( stream->state (), WindowPin::State::Closed, 2000 );
        QTest::qWait ( 100 );
        QVERIFY ( matches ( 3 ) );
        QCOMPARE ( pin.displayedImage (), frozen );
    }
    void hiddenSource_data ()
    {
        followsWindow_data ();
    }
    void hiddenSource ()
    {
        QFETCH ( bool, native );
        QSettings ().setValue ( "pins/hideSource", true );
        const auto reset = qScopeGuard (
            []
            {
                QSettings ().remove ( "pins/hideSource" );
            }
        );
        QProcess child;
        auto     name = desktopName ().toStdWString ();
        child.setCreateProcessArgumentsModifier (
            [ & ] ( QProcess::CreateProcessArguments* args )
            {
                args->startupInfo->lpDesktop = name.data ();
            }
        );
        child.start ( QCoreApplication::applicationFilePath (), { native ? "--gdi" : "--qt" } );
        QVERIFY ( child.waitForStarted () );
        HWND       w       = nullptr;
        const auto release = qScopeGuard (
            [ & ]
            {
                if ( child.state () == QProcess::NotRunning )
                    return;
                DWORD id = 0;
                if ( w && GetWindowThreadProcessId ( w, &id ) && id == child.processId () )
                    PostMessageW ( w, WM_CLOSE, 0, 0 );
                if ( !child.waitForFinished ( 1500 ) )
                {
                    child.kill ();
                    child.waitForFinished ();
                }
            }
        );
        auto screen = QGuiApplication::primaryScreen ();
        QVERIFY ( screen );
        const QSize extent ( GetSystemMetrics ( SM_CXSCREEN ), GetSystemMetrics ( SM_CYSCREEN ) );
        const auto  caption = title ( child.processId () ).toStdWString ();
        QTRY_VERIFY_WITH_TIMEOUT ( ( w = FindWindowW ( nullptr, caption.c_str () ) ) && IsWindowVisible ( w ), 3000 );
        DWORD pid = 0;
        QVERIFY ( GetWindowThreadProcessId ( w, &pid ) && pid == child.processId () );
        const auto bounds = [ w ]
        {
            RECT r{};
            GetWindowRect ( w, &r );
            return QRect ( r.left, r.top, r.right - r.left, r.bottom - r.top );
        };
        const QRect original ( 150, 110, 300, 220 );
        QTRY_COMPARE ( bounds (), original );
        QString     error;
        const QRect area ( 190, 130, 148, 98 );
        auto        create = [ & ]
        {
            return WindowPin::create ( screen, extent, area, error );
        };
        QVERIFY ( !WindowPin::create ( screen, extent, { -1, 0, 7, 7 }, error ) );
        {
            std::unique_ptr<WindowPin> aborted ( create () );
            QVERIFY ( aborted );
        }
        QCOMPARE ( bounds (), original );

        std::unique_ptr<WindowPin> capture ( create () );
        QVERIFY2 ( capture, qPrintable ( error ) );
        QImage frame;
        connect (
            capture.get (),
            &WindowPin::frameReady,
            this,
            [ & ] ( QImage image )
            {
                frame = image;
            }
        );
        capture->setActive ( true );
        QTRY_VERIFY_WITH_TIMEOUT ( capture->sourceHidden (), 3500 );
        QVERIFY ( !MonitorFromWindow ( w, MONITOR_DEFAULTTONULL ) && IsWindowVisible ( w ) && !IsIconic ( w ) );
        QCOMPARE ( frame.size (), area.size () );
        QCOMPARE ( frame.pixelColor ( 20, 20 ), colors[ 0 ] );
        QVERIFY ( PostMessageW ( w, change, 2, 0 ) );
        QTRY_COMPARE_WITH_TIMEOUT ( frame.pixelColor ( 20, 20 ), colors[ 2 ], 2200 );
        qInfo () << "Source outside all monitors" << bounds () << "live color" << frame.pixelColor ( 20, 20 );
        capture->restoreSource ();
        QTRY_COMPARE_WITH_TIMEOUT ( bounds (), original, 1500 );
        capture->restoreSource ();
        QVERIFY ( !capture->sourceHidden () );
        QVERIFY ( PostMessageW ( w, change, 1, 0 ) );
        QTRY_COMPARE_WITH_TIMEOUT ( frame.pixelColor ( 20, 20 ), colors[ 1 ], 2200 );
        QCOMPARE ( bounds (), original );
        capture.reset ();

        for ( const bool freeze : { true, false } )
        {
            PinWindow pin ( frame );
            pin.setAttribute ( Qt::WA_DeleteOnClose, false );
            auto feed = create ();
            QVERIFY2 ( feed, qPrintable ( error ) );
            pin.setWindowSource ( feed );
            pin.show ();
            QTRY_VERIFY_WITH_TIMEOUT ( feed->sourceHidden (), 3500 );
            if ( freeze )
            {
                pin.togglePassing ();
                QTest::qWait ( 180 );
                QVERIFY ( pin.passesInput () && feed->sourceHidden () );
                pin.stopPassing ();
                QTest::qWait ( 120 );
                QVERIFY ( !pin.passesInput () && feed->sourceHidden () );
                QTest::keyClick ( &pin, Qt::Key_P );
                QVERIFY ( !pin.isLive () );
            }
            else
                pin.close ();
            QTRY_COMPARE_WITH_TIMEOUT ( bounds (), original, 1500 );
        }
        qInfo () << "Manual restore, P and close preserve source geometry" << bounds ();

        auto start = [ & ]
        {
            capture.reset ( create () );
            if ( capture )
                capture->setActive ( true );
            return bool ( capture );
        };
        QVERIFY2 ( start (), qPrintable ( error ) );
        QTRY_VERIFY_WITH_TIMEOUT ( capture->sourceHidden (), 3500 );
        QVERIFY ( SetWindowPos ( w, nullptr, 258, 155, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER ) );
        QTRY_COMPARE ( bounds ().topLeft (), QPoint ( 258, 155 ) );
        QVERIFY ( !capture->sourceHidden () );
        capture.reset ();
        QTest::qWait ( 140 );
        QCOMPARE ( bounds ().topLeft (), QPoint ( 258, 155 ) );
        position ( w );
        QTRY_COMPARE ( bounds (), original );
        capture.reset ( create () );
        QVERIFY2 ( capture, qPrintable ( error ) );
        QVERIFY ( SetWindowPos ( w, nullptr, 210, 120, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER ) );
        QTRY_COMPARE ( bounds ().topLeft (), QPoint ( 210, 120 ) );
        bool received = false;
        connect (
            capture.get (),
            &WindowPin::frameReady,
            this,
            [ & ]
            {
                received = true;
            }
        );
        capture->setActive ( true );
        QTRY_VERIFY_WITH_TIMEOUT ( received, 3500 );
        QVERIFY ( !capture->sourceHidden () );
        capture.reset ();
        QCOMPARE ( bounds ().topLeft (), QPoint ( 210, 120 ) );
        position ( w );
        QTRY_COMPARE ( bounds (), original );

        QVERIFY2 ( start (), qPrintable ( error ) );
        QTRY_VERIFY_WITH_TIMEOUT ( capture->sourceHidden (), 3500 );
        ShowWindowAsync ( w, SW_MINIMIZE );
        QTRY_COMPARE_WITH_TIMEOUT ( capture->state (), WindowPin::State::Minimized, 1500 );
        QVERIFY ( !capture->sourceHidden () );
        ShowWindowAsync ( w, SW_RESTORE );
        QTRY_COMPARE_WITH_TIMEOUT ( capture->state (), WindowPin::State::Live, 1800 );
        QTRY_COMPARE_WITH_TIMEOUT ( bounds (), original, 1200 );
        capture.reset ();

        QVERIFY2 ( start (), qPrintable ( error ) );
        QTRY_VERIFY_WITH_TIMEOUT ( capture->sourceHidden (), 3500 );
        // A brief layout transition can invalidate the crop for one frame.
        // A healthy source must not pop back on screen on that first miss.
        QVERIFY ( SetWindowPos ( w, nullptr, 0, 0, 88, 64, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER ) );
        QTRY_COMPARE_WITH_TIMEOUT ( capture->state (), WindowPin::State::Unavailable, 1500 );
        QVERIFY ( SetWindowPos ( w, nullptr, 0, 0, 300, 220, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER ) );
        QTRY_COMPARE_WITH_TIMEOUT ( capture->state (), WindowPin::State::Live, 1500 );
        QVERIFY ( capture->sourceHidden () );
        QVERIFY ( SetWindowPos ( w, nullptr, 0, 0, 88, 64, SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER ) );
        QTRY_COMPARE_WITH_TIMEOUT ( capture->state (), WindowPin::State::Unavailable, 1500 );
        QTRY_COMPARE_WITH_TIMEOUT ( bounds ().topLeft (), original.topLeft (), 1500 );
        QCOMPARE ( bounds ().size (), QSize ( 88, 64 ) );
        capture.reset ();
        position ( w );
        QTRY_COMPARE ( bounds (), original );
        qInfo () << "User reposition retained, minimize and unavailable crop recovered";

        if ( native )
        {
            QVERIFY2 ( start (), qPrintable ( error ) );
            QTRY_VERIFY_WITH_TIMEOUT ( capture->sourceHidden (), 3500 );
            QVERIFY ( PostMessageW ( w, stall, 0, 0 ) );
            QTest::qWait ( 40 );
            QElapsedTimer elapsed;
            elapsed.start ();
            capture->restoreSource ();
            QVERIFY ( elapsed.elapsed () < 150 );
            qInfo () << "Asynchronous restore while target stalls took" << elapsed.elapsed () << "ms";
            QTRY_COMPARE_WITH_TIMEOUT ( bounds (), original, 1600 );
            capture.reset ();
            if ( SendMessageW ( w, protect, WDA_EXCLUDEFROMCAPTURE, 0 ) )
            {
                QVERIFY ( !create () );
                QCOMPARE ( bounds (), original );
                QVERIFY ( SendMessageW ( w, protect, WDA_NONE, 0 ) );
                QVERIFY2 ( start (), qPrintable ( error ) );
                QTRY_VERIFY_WITH_TIMEOUT ( capture->sourceHidden (), 3500 );
                QVERIFY ( SendMessageW ( w, protect, WDA_EXCLUDEFROMCAPTURE, 0 ) );
                QTRY_COMPARE_WITH_TIMEOUT ( bounds (), original, 1500 );
                QTRY_COMPARE_WITH_TIMEOUT ( capture->state (), WindowPin::State::Unavailable, 1600 );
                capture.reset ();
                QVERIFY ( SendMessageW ( w, protect, WDA_NONE, 0 ) );
                qInfo () << "Protected window rejected before moving; newly protected source restored";
            }
            else
                qInfo () << "Display affinity unavailable on this desktop";
            QVERIFY (
                SetWindowPos ( w, nullptr, 0, 0, extent.width (), extent.height (), SWP_NOACTIVATE | SWP_NOZORDER )
            );
            capture.reset ( create () );
            QVERIFY2 ( capture, qPrintable ( error ) );
            bool live = false;
            connect (
                capture.get (),
                &WindowPin::frameReady,
                this,
                [ & ]
                {
                    live = true;
                }
            );
            capture->setActive ( true );
            QTRY_VERIFY_WITH_TIMEOUT ( live, 3500 );
            QVERIFY ( !capture->sourceHidden () );
            QCOMPARE ( bounds (), QRect ( {}, extent ) );
            capture.reset ();
            position ( w );
            QTRY_COMPARE ( bounds (), original );
        }
        QVERIFY2 ( start (), qPrintable ( error ) );
        QTRY_VERIFY_WITH_TIMEOUT ( capture->sourceHidden (), 3500 );
        QTimer::singleShot ( 15, qApp, &QApplication::quit );
        qApp->exec ();
        QTRY_COMPARE_WITH_TIMEOUT ( bounds (), original, 1500 );
        QVERIFY ( !capture->sourceHidden () );
        capture.reset ();
        QVERIFY2 ( start (), qPrintable ( error ) );
        QTRY_VERIFY_WITH_TIMEOUT ( capture->sourceHidden (), 3500 );
        QVERIFY ( PostMessageW ( w, WM_CLOSE, 0, 0 ) );
        QTRY_COMPARE_WITH_TIMEOUT ( capture->state (), WindowPin::State::Closed, 2000 );
        QVERIFY ( !capture->sourceHidden () );
        qInfo () << "Application quit restored source, subsequent source close is safe";
    }
};

int main ( int argc, char** argv )
{
    if ( !desktopName ().startsWith ( "AstraValidation" ) )
        return 77;
    QApplication  app ( argc, argv );
    QTemporaryDir temporary;
    if ( !temporary.isValid () )
        return 4;
    QSettings::setDefaultFormat ( QSettings::IniFormat );
    QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, temporary.path () );
    QSettings::setPath ( QSettings::IniFormat, QSettings::SystemScope, temporary.path () );
    app.setOrganizationName ( "AstraShotTests" );
    app.setApplicationName ( "WindowPin" );
    app.setProperty ( "storageRoot", temporary.path () );
    if ( argc == 2 && ( !qstrcmp ( argv[ 1 ], "--gdi" ) || !qstrcmp ( argv[ 1 ], "--qt" ) ) )
        return runChild ( !qstrcmp ( argv[ 1 ], "--gdi" ) );
    WindowPinTests tests;
    return QTest::qExec ( &tests, argc, argv );
}
#include "windowpin_tests.moc"
