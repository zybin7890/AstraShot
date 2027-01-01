// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QHash>
#include <QList>
#include <QPoint>
#include <QRect>
#include <QString>
#include <utility>

enum class SnapDetectionMode
{
    Elements = 0, // Win32 DWM + UIAutomation controls + pixel fallback
    Windows  = 1, // Top-level & child Win32 windows only
    Pixels   = 2  // Image edge contours only
};

struct WindowSnapEntry
{
    quintptr              handle = 0;
    QRect                 frameRect;  // Physical virtual-desktop pixels (DWM extended frame bounds)
    QRect                 clientRect; // Physical virtual-desktop pixels
    QString               title;
    QString               className;
    bool                  isTopLevel = false;
    QList<QRect>          children;
    QHash<QRect, QString> childRoles;
};

struct ElementSnapResult
{
    enum Kind : quint8
    {
        Other,
        Control,
        Image,
        Window,
        Screen
    };
    QRect   rect;      // Image-local physical pixel rect
    QString roleLabel; // e.g. "按钮", "窗口", "区域"
    Kind    kind = Other;
};

class PlatformSnapSnapshot
{
public:
    PlatformSnapSnapshot () = default;
    PlatformSnapSnapshot ( QRect bounds, QList<WindowSnapEntry> entries, QList<QRect> screens )
        : originBounds ( bounds )
        , windows ( std::move ( entries ) )
        , monitors ( std::move ( screens ) )
    {
    }
    // Capture visible Z-ordered desktop windows BEFORE the screenshot overlay appears.
    // excludePid filters AstraShot's own overlay/control windows.
    static PlatformSnapSnapshot captureDesktop ( const QRect& virtualDesktopBounds, quint32 excludePid = 0 );

    bool isValid () const
    {
        return !windows.isEmpty ();
    }
    const QList<WindowSnapEntry>& entries () const
    {
        return windows;
    }

    // Fast lookup of frozen Win32 bounds. No cross-process calls on the input path.
    // Returns rects in image-local physical pixels (shifted by virtualDesktopBounds.topLeft()).
    QList<ElementSnapResult> hierarchyAt ( QPoint imagePixel, SnapDetectionMode mode, int padding = 0 ) const;
    quintptr                 handleAt ( QPoint imagePixel ) const;

    // Test/diagnostic helper to query raw Z-order window bounds without UIA COM dependency.
    QList<QRect> windowChainAt ( QPoint imagePixel ) const;

    // Initialize/warm up COM UIAutomation lazily on a background thread.
    static void warmUp ();

    // Worker only. The current branch comes first, followed by visible
    // siblings already fetched by UIA. All candidates need a precise hit test.
    QList<ElementSnapResult> controlsAt ( QPoint imagePixel, int padding ) const;

private:
    const WindowSnapEntry* windowAt ( QPoint imagePixel ) const;
    QRect                  originBounds;
    quint32                ignoredPid = 0;
    QList<WindowSnapEntry> windows;
    QList<QRect>           monitors;
};
