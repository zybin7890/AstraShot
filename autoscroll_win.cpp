#include "autoscroll_win.h"

#include <QOperatingSystemVersion>
#include <QScreen>
#include <QtCore/qt_windows.h>

void AutoScroll::reset ()
{
    *this = {};
}

int AutoScroll::advance ( Target hit, int extent, ScrollJoin::Result match, int lastDelta, qint64 now )
{
    if ( extent < 48 || now < 0 || ( locked.window && hit.foreground != locked.foreground ) )
        return -1;
    switch ( match )
    {
    case ScrollJoin::Waiting:
    case ScrollJoin::First:
    case ScrollJoin::Duplicate:
        break;
    case ScrollJoin::Appended:
        if ( lastDelta <= 0 || lastDelta >= extent )
            return -1;
        // Smooth scrolling can produce several confirmed strips for a single wheel event.
        if ( steps )
            distance = qMin ( extent, distance + lastDelta );
        break;
    default:
        return -1;
    }
    if ( !hit.foreground || !hit.window || !hit.process || ( locked.window && hit.window != locked.window ) )
    {
        // Pause outside the crop or over another child. Do not forget an in-flight request.
        started = -1;
        return 0;
    }
    if ( !locked.window )
        locked = hit;
    if ( locked.process != hit.process )
        return -1;
    if ( started < 0 )
        started = changed = now;
    // A stationary page, an unresponsive window or an animation that never settles
    // must not generate a queue of unacknowledged wheel events.
    if ( now < started || now - started >= 1300 )
        return -1;
    if ( match != ScrollJoin::Duplicate )
    {
        changed = now;
        return 0;
    }
    if ( steps && !distance )
        return 0;
    if ( now - changed < ( steps ? 60 + 100 * distance / extent : 160 ) )
        return 0;
    if ( steps )
    {
        // Aim for about 40% of the selected length, raising speed gradually.
        // A short final strip is not sufficient evidence to accelerate abruptly.
        pixelsPerStep = qMax ( ( distance + steps - 1 ) / steps, pixelsPerStep * 3 / 4 );
        steps         = qBound ( 1, ( extent * 2 / 5 ) / pixelsPerStep, qMin ( 3, steps + 1 ) );
    }
    else
        steps = 1;
    distance = 0;
    started  = now;
    return steps;
}

bool AutoScroll::tick (
    QScreen*           screen,
    QSize              capturedSize,
    QRect              crop,
    bool               horizontal,
    ScrollJoin::Result match,
    int                lastDelta,
    qint64             elapsedMs
)
{
    if ( !screen || QOperatingSystemVersion::current () < QOperatingSystemVersion::Windows11
         || crop.isEmpty () || !QRect ( QPoint (), capturedSize ).contains ( crop ) )
        return false;
    // Windows preserves the screen origin in native pixels. Use the monitor's
    // actual extent for the captured frame, including fractional DPI scaling.
    const auto  origin  = screen->geometry ().topLeft ();
    const auto  monitor = MonitorFromPoint ( POINT{ origin.x (), origin.y () }, MONITOR_DEFAULTTONULL );
    MONITORINFO info{};
    info.cbSize = sizeof ( info );
    POINT cursor;
    if ( !monitor || !GetMonitorInfoW ( monitor, &info ) || !GetCursorPos ( &cursor ) )
        return false;
    const auto& r = info.rcMonitor;
    if ( origin != QPoint ( r.left, r.top ) || capturedSize != QSize ( r.right - r.left, r.bottom - r.top ) )
        return false;

    const auto foreground = GetForegroundWindow ();
    Target     hit{ quintptr ( foreground ) };
    if ( locked.window )
    {
        DWORD      owner  = 0;
        const auto target = reinterpret_cast<HWND> ( locked.window );
        if ( !GetWindowThreadProcessId ( target, &owner ) || owner != locked.process
             || GetAncestor ( target, GA_ROOT ) != foreground || !IsWindowVisible ( target ) )
            return false;
    }
    if ( foreground && crop.contains ( QPoint ( cursor.x, cursor.y ) - origin ) )
    {
        const auto window = WindowFromPoint ( cursor );
        DWORD      app = 0, owner = 0;
        if ( window && GetAncestor ( window, GA_ROOT ) == foreground && IsWindowEnabled ( window )
             && GetWindowThreadProcessId ( foreground, &app ) && GetWindowThreadProcessId ( window, &owner )
             && app != GetCurrentProcessId () && owner != GetCurrentProcessId () )
        {
            hit.window  = quintptr ( window );
            hit.process = owner;
        }
    }
    const auto previous = *this;
    const int  count    = advance ( hit, horizontal ? crop.width () : crop.height (), match, lastDelta, elapsedMs );
    if ( count <= 0 )
        return count == 0;
    // Wheel messages carry signed 16-bit screen coordinates, not client coordinates.
    const auto window = reinterpret_cast<HWND> ( locked.window );
    DWORD      owner  = 0;
    if ( !GetCursorPos ( &cursor ) || GetForegroundWindow () != foreground
         || !GetWindowThreadProcessId ( window, &owner ) || owner != locked.process )
        return false;
    if ( !crop.contains ( QPoint ( cursor.x, cursor.y ) - origin ) || WindowFromPoint ( cursor ) != window )
    {
        // The pointer left between sampling and dispatch. No wheel event was sent.
        *this   = previous;
        started = -1;
        return true;
    }
    if ( cursor.x != SHORT ( cursor.x ) || cursor.y != SHORT ( cursor.y ) )
        return false;
    return PostMessageW (
        window,
        horizontal ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL,
        MAKEWPARAM ( 0, ( horizontal ? count : -count ) * WHEEL_DELTA ),
        MAKELPARAM ( cursor.x, cursor.y )
    );
}
