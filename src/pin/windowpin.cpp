// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "windowpin.h"

#include "desktopcapture.h"
#include "profile.h"

#ifdef Q_OS_WIN
#include <atomic>
#include <cstring>
#include <d3d11.h>
#include <dwmapi.h>
#include <iterator>
#include <memory>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMutex>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
#include <QtCore/qt_windows.h>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>

#if __has_include( <windows.graphics.capture.interop.h>)
#define SHOT_CAPTURE_INTEROP
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#ifdef __MINGW32__
// This SDK emits the same IReference<unsigned char> twice (BYTE and boolean).
// Neither specialization is required for the capture interfaces.
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.graphics.capture.interop.h>
#if __has_include( <windows.graphics.directx.direct3d11.interop.h>)
#include <windows.graphics.directx.direct3d11.interop.h>
#else
extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice ( IDXGIDevice*, IInspectable** );
#endif
#endif

namespace
{
using State = WindowPin::State;

QRect rectangle ( RECT r )
{
    return { int ( r.left ), int ( r.top ), int ( r.right - r.left ), int ( r.bottom - r.top ) };
}
bool protectedWindow ( HWND window )
{
    DWORD affinity = 0;
    return GetWindowDisplayAffinity ( window, &affinity ) && affinity != WDA_NONE;
}
bool cloaked ( HWND window )
{
    DWORD value = 0;
    return SUCCEEDED ( DwmGetWindowAttribute ( window, DWMWA_CLOAKED, &value, sizeof value ) ) && value;
}
struct Geometry
{
    QRect outer, visible;
    bool  read ( HWND window )
    {
        RECT r{};
        if ( !GetWindowRect ( window, &r ) || ( outer = rectangle ( r ) ).isEmpty () )
            return false;
        // The GDI surface includes invisible resizing margins. The compositor
        // normally returns only the visible frame.
        visible = outer;
        if ( SUCCEEDED ( DwmGetWindowAttribute ( window, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r ) ) )
        {
            const auto bounds = outer.intersected ( rectangle ( r ) );
            if ( !bounds.isEmpty () )
                visible = bounds;
        }
        return true;
    }
};
struct Target
{
    HWND      window  = nullptr;
    DWORD     process = 0, thread = 0;
    ULONG_PTR atom = 0;
    QRect     crop;

    bool valid () const
    {
        DWORD id = 0;
        return GetWindowThreadProcessId ( window, &id ) == thread && id == process
            && GetClassLongPtrW ( window, GCW_ATOM ) == atom;
    }
    State availability () const
    {
        if ( !valid () )
            return State::Closed;
        if ( IsIconic ( window ) || !IsWindowVisible ( window ) || cloaked ( window ) )
            return State::Minimized;
        return protectedWindow ( window ) ? State::Unavailable : State::Live;
    }
};
struct Search
{
    QRect  area, overlap;
    Target target;
};
BOOL CALLBACK pick ( HWND window, LPARAM param )
{
    auto&       search = *reinterpret_cast<Search*> ( param );
    const auto  middle = search.area.center ();
    DWORD       pid    = 0;
    const DWORD tid    = GetWindowThreadProcessId ( window, &pid );
    Geometry    geom;
    if ( !tid || pid == GetCurrentProcessId () || !IsWindowVisible ( window ) || IsIconic ( window )
         || !geom.read ( window ) || !geom.visible.contains ( middle ) || cloaked ( window ) )
        return TRUE;
    const auto style = GetWindowLongPtrW ( window, GWL_EXSTYLE );
    if ( ( style & WS_EX_LAYERED ) && ( style & WS_EX_TRANSPARENT ) )
        return TRUE;
    const auto shape = CreateRectRgn ( 0, 0, 0, 0 );
    if ( shape )
    {
        const auto point   = middle - geom.outer.topLeft ();
        const bool outside = GetWindowRgn ( window, shape ) != ERROR && !PtInRegion ( shape, point.x (), point.y () );
        DeleteObject ( shape );
        if ( outside )
            return TRUE;
    }
    wchar_t name[ 128 ]{};
    GetClassNameW ( window, name, 128 );
    if ( window == GetShellWindow () || !wcscmp ( name, L"WorkerW" ) || !wcscmp ( name, L"Progman" )
         || protectedWindow ( window ) )
        return FALSE;
    search.overlap = search.area.intersected ( geom.visible );
    search.target  = {
        window,
        pid,
        tid,
        GetClassLongPtrW ( window, GCW_ATOM ),
        search.overlap.translated ( -geom.visible.topLeft () )
    };
    return FALSE;
}

// PrintWindow renders into a private bitmap. No screen DC or desktop image
// is used, even when an application cannot supply its own content.
class Surface
{
    HDC     dc       = CreateCompatibleDC ( nullptr );
    HBITMAP bitmap   = nullptr;
    HGDIOBJ previous = nullptr;
    void*   pixels   = nullptr;
    QSize   size;
    void    clear ()
    {
        if ( bitmap )
        {
            SelectObject ( dc, previous );
            DeleteObject ( bitmap );
            bitmap = nullptr;
        }
    }

public:
    ~Surface ()
    {
        clear ();
        if ( dc )
            DeleteDC ( dc );
    }
    bool refresh ( HWND window, QSize extent )
    {
        if ( !dc || IsHungAppWindow ( window ) )
            return false;
        DWORD_PTR result = 0;
        if ( !SendMessageTimeoutW ( window, WM_NULL, 0, 0, SMTO_BLOCK | SMTO_ABORTIFHUNG, 100, &result ) )
            return false;
        if ( !bitmap || size != extent )
        {
            clear ();
            BITMAPINFO info{};
            auto&      header = info.bmiHeader;
            header.biSize     = sizeof header;
            header.biWidth    = extent.width ();
            header.biHeight   = -extent.height ();
            header.biPlanes   = 1;
            header.biBitCount = 32;
            bitmap            = CreateDIBSection ( dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0 );
            if ( !bitmap )
                return false;
            previous = SelectObject ( dc, bitmap );
            size     = extent;
        }
        constexpr UINT fullContent = 2; // PW_RENDERFULLCONTENT is missing from MinGW winuser.h.
        return PrintWindow ( window, dc, fullContent ) != FALSE;
    }
    QImage render ( HWND window, QSize extent, QRect area )
    {
        if ( !QRect ( {}, extent ).contains ( area ) || !refresh ( window, extent ) )
            return {};
        GdiFlush ();
        QImage image ( area.size (), QImage::Format_RGB32 );
        if ( image.isNull () )
            return {};
        for ( int y = 0; y < area.height (); ++y )
        {
            auto       out = reinterpret_cast<QRgb*> ( image.scanLine ( y ) );
            const auto row = static_cast<const QRgb*> ( pixels ) + ( y + area.y () ) * size.width () + area.x ();
            for ( int x = 0; x < area.width (); ++x )
                out[ x ] = row[ x ] | 0xff000000u;
        }
        return image;
    }
};

#ifdef SHOT_CAPTURE_INTEROP
namespace Graphics = ABI::Windows::Graphics;
namespace Capture  = Graphics::Capture;
namespace D3D      = Graphics::DirectX::Direct3D11;
using Microsoft::WRL::ComPtr;

// The WinRT surface-to-DXGI bridge is absent in some MinGW SDKs.
struct SurfaceAccess : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetInterface ( REFIID iid, void** result ) = 0;
};
constexpr GUID accessId = { 0xa9b3d012, 0x3df2, 0x4ee3, { 0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1 } };
constexpr auto format   = Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized;

template <class T>
bool factory ( const wchar_t* name, ComPtr<T>& out )
{
    HSTRING value = nullptr;
    if ( FAILED ( WindowsCreateString ( name, UINT32 ( wcslen ( name ) ), &value ) ) )
        return false;
    const auto hr = RoGetActivationFactory ( value, IID_PPV_ARGS ( &out ) );
    WindowsDeleteString ( value );
    return SUCCEEDED ( hr );
}
template <class T>
void closeRuntime ( ComPtr<T>& value )
{
    ComPtr<ABI::Windows::Foundation::IClosable> closer;
    if ( value && SUCCEEDED ( value.As ( &closer ) ) )
        closer->Close ();
    value.Reset ();
}

class Compositor
{
    ComPtr<ID3D11Device>                         device;
    ComPtr<ID3D11DeviceContext>                  context;
    ComPtr<ID3D11Texture2D>                      staging;
    ComPtr<D3D::IDirect3DDevice>                 bridge;
    ComPtr<Capture::IDirect3D11CaptureFramePool> pool;
    ComPtr<Capture::IGraphicsCaptureSession>     session;
    Graphics::SizeInt32                          extent{};
    QElapsedTimer                                started;
    bool                                         received = false;
    QImage                                       previous;
    int                                          idle = 0, refreshes = 0;

public:
    ~Compositor ()
    {
        closeRuntime ( session );
        closeRuntime ( pool );
    }
    bool open ( HWND window, QSize crop )
    {
        ComPtr<IGraphicsCaptureItemInterop>                  picker;
        ComPtr<Capture::IGraphicsCaptureItem>                item;
        ComPtr<Capture::IDirect3D11CaptureFramePoolStatics2> create;
        if ( !factory ( L"Windows.Graphics.Capture.GraphicsCaptureItem", picker )
             || !factory ( L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", create )
             || FAILED ( picker->CreateForWindow ( window, IID_PPV_ARGS ( &item ) ) )
             || FAILED ( item->get_Size ( &extent ) ) || extent.Width <= 0 || extent.Height <= 0 )
            return false;
        ComPtr<IDXGIDevice>  dxgi;
        ComPtr<IInspectable> wrapped;
        if ( FAILED ( D3D11CreateDevice (
                 nullptr,
                 D3D_DRIVER_TYPE_HARDWARE,
                 nullptr,
                 D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                 nullptr,
                 0,
                 D3D11_SDK_VERSION,
                 &device,
                 nullptr,
                 &context
             ) )
             || FAILED ( device.As ( &dxgi ) )
             || FAILED ( CreateDirect3D11DeviceFromDXGIDevice ( dxgi.Get (), &wrapped ) )
             || FAILED ( wrapped.As ( &bridge ) )
             || FAILED ( create->CreateFreeThreaded ( bridge.Get (), format, 2, extent, &pool ) )
             || FAILED ( pool->CreateCaptureSession ( item.Get (), &session ) ) )
            return false;
        ComPtr<Capture::IGraphicsCaptureSession2> cursor;
        if ( SUCCEEDED ( session.As ( &cursor ) ) )
            cursor->put_IsCursorCaptureEnabled ( false );
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width     = UINT ( crop.width () );
        desc.Height    = UINT ( crop.height () );
        desc.ArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Format                                             = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.Usage                                              = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags                                     = D3D11_CPU_ACCESS_READ;
        started.start ();
        return SUCCEEDED ( device->CreateTexture2D ( &desc, nullptr, &staging ) )
            && SUCCEEDED ( session->StartCapture () );
    }

    // Some legacy DXGI windows stop producing compositor updates outside all
    // monitors. A full-content repaint wakes them. Keep the actual pixels from
    // the compositor, and stop requesting repaints when the picture is still.
    void refreshOffscreen ( HWND window, QSize extent, const QImage& image, Surface& surface )
    {
        if ( !received || MonitorFromWindow ( window, MONITOR_DEFAULTTONULL ) )
        {
            previous = {};
            idle = refreshes = 0;
            return;
        }
        if ( !image.isNull () )
        {
            if ( refreshes )
                refreshes = image == previous ? 0 : 2;
            previous = image;
            idle     = 0;
        }
        else if ( ++idle >= 4 )
        {
            idle      = 0;
            refreshes = 2;
        }
        if ( refreshes )
        {
            --refreshes;
            if ( !surface.refresh ( window, extent ) )
                refreshes = 0;
        }
    }

    // A static or obscured window may have no new frame between two ticks.
    // A successful read with no image keeps the previous presentation.
    bool read ( const Geometry& geom, QRect crop, QImage& image )
    {
        ComPtr<Capture::IDirect3D11CaptureFrame> frame;
        if ( FAILED ( pool->TryGetNextFrame ( &frame ) ) )
            return false;
        if ( !frame )
            return received || started.elapsed () < 550;
        const auto release = qScopeGuard (
            [ & ]
            {
                closeRuntime ( frame );
            }
        );
        Graphics::SizeInt32 actual{};
        if ( FAILED ( frame->get_ContentSize ( &actual ) ) || actual.Width <= 0 || actual.Height <= 0 )
            return false;
        if ( actual.Width != extent.Width || actual.Height != extent.Height )
        {
            closeRuntime ( frame );
            extent = actual;
            started.restart ();
            received = false;
            return SUCCEEDED ( pool->Recreate ( bridge.Get (), format, 2, extent ) );
        }
        const QSize size ( actual.Width, actual.Height );
        if ( size == geom.outer.size () )
            crop.translate ( geom.visible.topLeft () - geom.outer.topLeft () );
        if ( !QRect ( {}, size ).contains ( crop ) )
            return false;
        ComPtr<D3D::IDirect3DSurface> surface;
        ComPtr<SurfaceAccess>         access;
        ComPtr<ID3D11Texture2D>       src;
        if ( FAILED ( frame->get_Surface ( &surface ) )
             || FAILED ( surface->QueryInterface ( accessId, reinterpret_cast<void**> ( access.GetAddressOf () ) ) )
             || FAILED ( access->GetInterface ( IID_PPV_ARGS ( &src ) ) ) )
            return false;
        // Copy only the selected texels back from the GPU.
        const D3D11_BOX box{
            UINT ( crop.x () ),
            UINT ( crop.y () ),
            0,
            UINT ( crop.right () + 1 ),
            UINT ( crop.bottom () + 1 ),
            1
        };
        context->CopySubresourceRegion ( staging.Get (), 0, 0, 0, 0, src.Get (), 0, &box );
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if ( FAILED ( context->Map ( staging.Get (), 0, D3D11_MAP_READ, 0, &mapped ) ) )
            return false;
        image = QImage (
            static_cast<const uchar*> ( mapped.pData ),
            crop.width (),
            crop.height (),
            mapped.RowPitch,
            QImage::Format_ARGB32_Premultiplied
        )
                    .copy ();
        context->Unmap ( staging.Get (), 0 );
        received = true;
        return !image.isNull ();
    }
};
#endif
} // namespace

// Minimize and SW_HIDE both suspend the source's rendering. Move a normal
// application just beyond its own monitor instead, without activating it.
// All moves are queued on the source thread; the capture thread can block
// inside a foreign PrintWindow without blocking recovery on close or quit.
class WindowPinPosition final : public QObject
{
    static constexpr auto tag = L"AstraShot.WindowPin.TemporaryPosition";
    const Target          source;
    QRect                 original;
    QPoint                parked, normal;
    HANDLE                token = nullptr;
    QTimer                monitor;
    QElapsedTimer         pending, unavailable;
    bool                  moved = false;

    bool owns () const
    {
        return token && source.valid () && GetPropW ( source.window, tag ) == token;
    }
    bool movable () const
    {
        const auto w = source.window;
        if ( source.availability () != State::Live || IsZoomed ( w ) || IsHungAppWindow ( w )
             || GetAncestor ( w, GA_ROOT ) != w || GetWindow ( w, GW_OWNER ) || GetPropW ( w, tag )
             || ( GetWindowLongPtrW ( w, GWL_STYLE ) & WS_CHILD )
             || ( GetWindowLongPtrW ( w, GWL_EXSTYLE ) & ( WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE ) ) )
            return false;
        DWORD shell = 0;
        GetWindowThreadProcessId ( GetShellWindow (), &shell );
        if ( shell == source.process )
            return false;
        const auto process = OpenProcess ( PROCESS_QUERY_LIMITED_INFORMATION, FALSE, source.process );
        if ( !process )
            return false;
        const auto close = qScopeGuard (
            [ process ]
            {
                CloseHandle ( process );
            }
        );
        wchar_t    path[ 2048 ]{}, system[ MAX_PATH ]{};
        DWORD      length = DWORD ( std::size ( path ) );
        const auto n      = GetWindowsDirectoryW ( system, MAX_PATH );
        if ( !n || n >= MAX_PATH || !QueryFullProcessImageNameW ( process, 0, path, &length ) )
            return false;
        return !QString::fromWCharArray ( path ).startsWith (
            QString::fromWCharArray ( system ) + '\\',
            Qt::CaseInsensitive
        );
    }
    bool destination ()
    {
        const auto  display = MonitorFromWindow ( source.window, MONITOR_DEFAULTTONULL );
        MONITORINFO info{};
        info.cbSize = sizeof info;
        if ( !display || !GetMonitorInfoW ( display, &info ) )
            return false;
        const auto screen = rectangle ( info.rcMonitor );
        if ( original.contains ( screen ) )
            return false;
        // The left and top edges remain fixed when the primary monitor
        // switches resolution. Skip any edge occupied by another display.
        for (
            const auto point :
            { QPoint ( screen.left () - original.width () - 8, original.y () ),
                QPoint ( original.x (), screen.top () - original.height () - 8 ),
                QPoint ( screen.right () + 9, original.y () ),
                QPoint ( original.x (), screen.bottom () + 9 ) }
        )
        {
            RECT r{ point.x (), point.y (), point.x () + original.width (), point.y () + original.height () };
            if ( !MonitorFromRect ( &r, MONITOR_DEFAULTTONULL )
                 && MonitorFromRect ( &r, MONITOR_DEFAULTTONEAREST ) == display )
            {
                parked = point;
                return true;
            }
        }
        return false;
    }
    bool move ( QPoint point ) const
    {
        return SetWindowPos (
            source.window,
            nullptr,
            point.x (),
            point.y (),
            0,
            0,
            SWP_ASYNCWINDOWPOS | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER
        );
    }
    void check ()
    {
        RECT now{};
        if ( !owns () || !GetWindowRect ( source.window, &now ) || IsIconic ( source.window )
             || IsZoomed ( source.window ) || IsHungAppWindow ( source.window ) || protectedWindow ( source.window )
             || ( unavailable.isValid () && unavailable.elapsed () >= 450 ) )
            return restore ();
        const auto where = rectangle ( now ).topLeft ();
        if ( where == parked )
        {
            pending.invalidate ();
            if ( MonitorFromRect ( &now, MONITOR_DEFAULTTONULL ) )
                restore ();
        }
        else if ( !pending.isValid () || where != original.topLeft () || pending.elapsed () > 700 )
            restore ();
    }

public:
    WindowPinPosition ( const Target& target, QObject* parent )
        : QObject ( parent )
        , source ( target )
    {
        RECT            r{};
        WINDOWPLACEMENT placement{};
        placement.length = sizeof placement;
        if ( !movable () || !GetWindowRect ( source.window, &r ) || !GetWindowPlacement ( source.window, &placement ) )
            return;
        original = rectangle ( r );
        // rcNormalPosition uses workspace coordinates, not screen coordinates.
        normal = rectangle ( placement.rcNormalPosition ).topLeft ();
        if ( original.isEmpty () || !destination () || !source.valid () )
            return;
        // Bind before the first frame. A property disappears with the HWND,
        // even if its numeric handle is re-used in the very same GUI thread.
        static std::atomic_uintptr_t serial{ 0 };
        token = reinterpret_cast<HANDLE> ( ++serial );
        if ( !SetPropW ( source.window, tag, token ) )
            token = nullptr;
        connect ( &monitor, &QTimer::timeout, this, &WindowPinPosition::check );
    }
    void update ( State state, bool hasFrame )
    {
        if ( state == State::Unavailable )
        {
            // A brief resize or a single missed PrintWindow call is transient.
            // Allow two 200 ms capture retries before restoring the source.
            if ( moved && !unavailable.isValid () )
                unavailable.start ();
            return;
        }
        if ( state != State::Live )
            return restore ();
        unavailable.invalidate ();
        if ( !hasFrame || moved || !token )
            return;
        RECT now{};
        if ( !owns () || source.availability () != State::Live || IsZoomed ( source.window )
             || IsHungAppWindow ( source.window ) || !GetWindowRect ( source.window, &now )
             || rectangle ( now ) != original || !destination () || !move ( parked ) )
            return restore ();
        moved = true;
        pending.start ();
        monitor.start ( 120 );
    }
    bool hidden () const
    {
        RECT now{};
        return moved && owns () && GetWindowRect ( source.window, &now ) && rectangle ( now ).topLeft () == parked
            && !MonitorFromRect ( &now, MONITOR_DEFAULTTONULL );
    }
    void restore ()
    {
        monitor.stop ();
        if ( moved && owns () )
        {
            RECT now{};
            if ( IsIconic ( source.window ) || IsZoomed ( source.window ) )
            {
                WINDOWPLACEMENT placement{};
                placement.length = sizeof placement;
                if ( GetWindowPlacement ( source.window, &placement ) )
                {
                    auto&      r     = placement.rcNormalPosition;
                    const auto point = rectangle ( r ).topLeft ();
                    if ( point == normal + parked - original.topLeft () || point == parked )
                    {
                        OffsetRect ( &r, normal.x () - r.left, normal.y () - r.top );
                        placement.flags |= WPF_ASYNCWINDOWPLACEMENT;
                        if ( IsIconic ( source.window ) )
                            placement.showCmd = SW_SHOWMINNOACTIVE;
                        SetWindowPlacement ( source.window, &placement );
                    }
                }
            }
            else if ( GetWindowRect ( source.window, &now ) )
            {
                const auto where = rectangle ( now ).topLeft ();
                // A queued move and its cancellation go to the same thread in
                // order. Never undo a position subsequently chosen by the user.
                if ( where == parked || ( pending.isValid () && where == original.topLeft () ) )
                    move ( original.topLeft () );
            }
        }
        if ( owns () )
            RemovePropW ( source.window, tag );
        token = nullptr;
    }
};

class WindowPinWorker final : public QThread
{
    Q_OBJECT
public:
    explicit WindowPinWorker ( Target target )
        : source ( target )
    {
    }
    std::atomic_bool pending = false;
    void             suspend ( bool stop )
    {
        QMutexLocker lock ( &guard );
        paused = stop;
        wake.wakeOne ();
    }

signals:
    void delivered ( WindowPin::State state, QImage image );

private:
    const Target   source;
    const bool     hardware = PixProfile::values ().value ( "EnableHardwareAcceleration" ).toBool ( true );
    QMutex         guard;
    QWaitCondition wake;
    bool           paused = true;

    void run () override
    {
#ifdef SHOT_CAPTURE_INTEROP
        const bool runtime = hardware && SUCCEEDED ( RoInitialize ( RO_INIT_MULTITHREADED ) );
        const auto cleanup = qScopeGuard (
            [ runtime ]
            {
                if ( runtime )
                    RoUninitialize ();
            }
        );
        bool                        accelerated = runtime;
        std::unique_ptr<Compositor> compositor;
#endif
        Surface surface;
        State   previous = State::Live;
        // A 33 ms condition-variable timeout can span three Windows timer ticks.
        // Pace only this capture thread. Keep paused pins asleep without a timer.
        const auto frameTimer = CreateWaitableTimerExW (
            nullptr,
            nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
            TIMER_MODIFY_STATE | SYNCHRONIZE
        );
        const auto closeTimer = qScopeGuard (
            [ frameTimer ]
            {
                if ( frameTimer )
                    CloseHandle ( frameTimer );
            }
        );
        QElapsedTimer clock;
        clock.start ();
        constexpr qint64 period   = 1'000'000'000 / 30;
        qint64           deadline = 0;
        while ( !isInterruptionRequested () )
        {
            {
                QMutexLocker lock ( &guard );
                while ( paused && !isInterruptionRequested () )
                {
                    deadline = 0;
#ifdef SHOT_CAPTURE_INTEROP
                    lock.unlock ();
                    compositor.reset ();
                    lock.relock ();
#endif
                    if ( paused && !isInterruptionRequested () )
                        wake.wait ( &guard );
                }
            }
            if ( isInterruptionRequested () )
                break;
            const auto start = clock.nsecsElapsed ();
            QImage     image;
            State      state = source.availability ();
            Geometry   geom;
            const auto window = source.window;
            if ( state == State::Live
                 && ( !geom.read ( window ) || !QRect ( {}, geom.visible.size () ).contains ( source.crop )
                      || qint64 ( geom.outer.width () ) * geom.outer.height () > 64LL * 1024 * 1024 ) )
                state = State::Unavailable;
            else if ( state == State::Live && !pending.load () )
            {
#ifdef SHOT_CAPTURE_INTEROP
                if ( accelerated && !compositor )
                {
                    compositor  = std::make_unique<Compositor> ();
                    accelerated = compositor->open ( window, source.crop.size () );
                }
                if ( accelerated )
                    accelerated = compositor->read ( geom, source.crop, image );
                if ( accelerated )
                    compositor->refreshOffscreen ( window, geom.outer.size (), image, surface );
                if ( !accelerated )
                {
                    compositor.reset ();
#endif
                    const auto crop = source.crop.translated ( geom.visible.topLeft () - geom.outer.topLeft () );
                    image           = surface.render ( window, geom.outer.size (), crop );
                    if ( image.isNull () )
                        state = State::Unavailable;
#ifdef SHOT_CAPTURE_INTEROP
                }
#endif
                // PrintWindow may report success with an empty bitmap when
                // the source is torn down during the call. Revalidate the
                // HWND rather than rejecting legitimate black video frames.
                if ( !image.isNull () && ( state = source.availability () ) != State::Live )
                    image = {};
            }
#ifdef SHOT_CAPTURE_INTEROP
            if ( state != State::Live )
                compositor.reset ();
#endif
            if ( state == State::Closed || ( ( !image.isNull () || previous != state ) && !pending.load () ) )
            {
                pending = true;
                emit delivered ( state, image );
                previous = state;
            }
            if ( state == State::Closed )
                break;
            QMutexLocker lock ( &guard );
            if ( paused || isInterruptionRequested () )
                continue;
            const auto now = clock.nsecsElapsed ();
            if ( state == State::Live && frameTimer )
            {
                // Use absolute frame boundaries so a late wake doesn't add drift.
                if ( !deadline || start >= deadline + period )
                    deadline = start;
                deadline += period;
                LARGE_INTEGER due{};
                due.QuadPart = -qMax<qint64> ( 10'000, ( deadline - now ) / 100 );
                if ( SetWaitableTimer ( frameTimer, &due, 0, nullptr, nullptr, FALSE ) )
                {
                    lock.unlock ();
                    WaitForSingleObject ( frameTimer, 50 );
                    continue;
                }
            }
            deadline         = 0;
            const auto delay = state == State::Live ? 33 : 200;
            wake.wait ( &guard, qMax<qint64> ( 1, delay - ( now - start ) / 1'000'000 ) );
        }
    }
};

WindowPin* WindowPin::create ( QScreen* screen, QSize sourceSize, QRect area, QString& error, QObject* parent )
{
    error.clear ();
    if ( !screen || !area.isValid () || !QRect ( {}, sourceSize ).contains ( area ) )
    {
        error = "请先在截图中框选原窗口的一部分。";
        return nullptr;
    }
    const auto desk = DesktopCapture::matching ( screen, sourceSize );
    if ( !desk.valid () || desk.bounds.size () != sourceSize )
    {
        error = "屏幕布局已变化，请重新截图。";
        return nullptr;
    }
    const auto origin = desk.bounds.topLeft ();
    Search     search{ area.translated ( origin ), {}, {} };
    EnumDesktopWindows ( GetThreadDesktop ( GetCurrentThreadId () ), pick, reinterpret_cast<LPARAM> ( &search ) );
    if ( !search.target.window || !search.target.valid () )
    {
        error = "无法读取选区中央的窗口。请把选区中心放在可见的应用窗口内。";
        return nullptr;
    }
    auto result    = new WindowPin ( parent );
    result->region = search.overlap.translated ( -origin );
    wchar_t title[ 512 ]{};
    GetWindowTextW ( search.target.window, title, 512 );
    result->name = QString::fromWCharArray ( title ).trimmed ();
    if ( result->name.isEmpty () )
        result->name = "窗口贴图";
    const auto worker = new WindowPinWorker ( search.target );
    result->worker    = worker;
    if ( QSettings ().value ( "pins/hideSource", false ).toBool () )
    {
        result->position = new WindowPinPosition ( search.target, result );
        connect ( QCoreApplication::instance (), &QCoreApplication::aboutToQuit, result, &WindowPin::restoreSource );
    }
    connect ( worker, &QThread::finished, worker, &QObject::deleteLater );
    connect (
        worker,
        &WindowPinWorker::delivered,
        result,
        [ result, worker, target = search.target ] ( State state, const QImage& frame )
        {
            worker->pending = false;
            // The GUI may have been busy while this frame waited in its queue.
            if ( state == State::Live
                 && ( !target.valid () || !IsWindowVisible ( target.window ) || IsIconic ( target.window ) ) )
                return;
            if ( state == State::Closed )
                result->worker = nullptr;
            if ( result->position )
                result->position->update ( state, result->active && !frame.isNull () );
            const QPointer<WindowPin> alive ( result );
            if ( result->status != state )
            {
                result->status = state;
                emit result->stateChanged ( state );
            }
            if ( alive && !frame.isNull () )
                emit result->frameReady ( frame );
        },
        Qt::QueuedConnection
    );
    worker->start ();
    return result;
}

WindowPin::~WindowPin ()
{
    restoreSource ();
    if ( worker )
    {
        worker->requestInterruption ();
        worker->suspend ( false );
    }
}
bool WindowPin::sourceHidden () const
{
    return position && position->hidden ();
}
void WindowPin::restoreSource ()
{
    if ( position )
        position->restore ();
}
void WindowPin::setActive ( bool enabled )
{
    // Changing window flags (for example, passing mouse input through)
    // briefly unmaps and remaps the pin within the same event turn.
    if ( position && active && !enabled )
        QTimer::singleShot (
            0,
            this,
            [ this ]
            {
                if ( !active )
                    restoreSource ();
            }
        );
    active = enabled;
    if ( worker )
        worker->suspend ( !enabled );
}
#include "windowpin.moc"
#else
WindowPin* WindowPin::create ( QScreen*, QSize, QRect, QString& error, QObject* )
{
    error = "当前系统不支持实时窗口贴图。";
    return nullptr;
}
WindowPin::~WindowPin () = default;
void WindowPin::setActive ( bool )
{
}
bool WindowPin::sourceHidden () const
{
    return false;
}
void WindowPin::restoreSource ()
{
}
#endif
