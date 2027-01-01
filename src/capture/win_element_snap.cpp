// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "platform_snap.h"

#include <algorithm>

#ifdef Q_OS_WIN
#include "browser_snap.h"
// clang-format off
#include <QtCore/qt_windows.h>
#include <dwmapi.h>
#include <objbase.h>
#include <uiautomation.h>
// clang-format on

#include <atomic>
#include <QThreadPool>

namespace
{
QRect toQRect ( const RECT& r )
{
    if ( r.right <= r.left || r.bottom <= r.top )
        return {};
    return { int ( r.left ), int ( r.top ), int ( r.right - r.left ), int ( r.bottom - r.top ) };
}

bool isCloakedWindow ( HWND hwnd )
{
    DWORD cloaked = 0;
    if ( SUCCEEDED ( DwmGetWindowAttribute ( hwnd, DWMWA_CLOAKED, &cloaked, sizeof ( cloaked ) ) ) )
        return cloaked != 0;
    return false;
}

QRect windowFrameBounds ( HWND hwnd )
{
    RECT rect{};
    if ( SUCCEEDED ( DwmGetWindowAttribute ( hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof ( rect ) ) ) )
    {
        const QRect r = toQRect ( rect );
        if ( !r.isEmpty () )
            return r;
    }
    if ( GetWindowRect ( hwnd, &rect ) )
        return toQRect ( rect );
    return {};
}

QRect windowClientBounds ( HWND hwnd )
{
    RECT cr{};
    if ( !GetClientRect ( hwnd, &cr ) || cr.right <= cr.left || cr.bottom <= cr.top )
        return {};
    POINT tl{ cr.left, cr.top };
    POINT br{ cr.right, cr.bottom };
    if ( !ClientToScreen ( hwnd, &tl ) || !ClientToScreen ( hwnd, &br ) )
        return {};
    return toQRect ( RECT{ tl.x, tl.y, br.x, br.y } );
}

QString windowText ( HWND hwnd )
{
    const int len = GetWindowTextLengthW ( hwnd );
    if ( len <= 0 )
        return {};
    std::wstring buf ( size_t ( len + 1 ), L'\0' );
    const int    got = GetWindowTextW ( hwnd, buf.data (), len + 1 );
    if ( got <= 0 )
        return {};
    return QString::fromWCharArray ( buf.data (), got );
}

QString windowClass ( HWND hwnd )
{
    wchar_t   buf[ 256 ]{};
    const int got = GetClassNameW ( hwnd, buf, 255 );
    if ( got <= 0 )
        return {};
    return QString::fromWCharArray ( buf, got );
}

ElementSnapResult::Kind uiaKind ( CONTROLTYPEID type )
{
    switch ( type )
    {
    case UIA_ButtonControlTypeId:
    case UIA_CheckBoxControlTypeId:
    case UIA_RadioButtonControlTypeId:
    case UIA_ComboBoxControlTypeId:
    case UIA_EditControlTypeId:
    case UIA_HyperlinkControlTypeId:
    case UIA_MenuItemControlTypeId:
    case UIA_TabItemControlTypeId:
        return ElementSnapResult::Control;
    case UIA_ImageControlTypeId:
        return ElementSnapResult::Image;
    default:
        return ElementSnapResult::Other;
    }
}

QString uiaRoleName ( CONTROLTYPEID typeId )
{
    switch ( typeId )
    {
    case UIA_ButtonControlTypeId:
        return "按钮";
    case UIA_CheckBoxControlTypeId:
        return "复选框";
    case UIA_RadioButtonControlTypeId:
        return "单选按钮";
    case UIA_ComboBoxControlTypeId:
        return "下拉框";
    case UIA_EditControlTypeId:
        return "输入框";
    case UIA_HyperlinkControlTypeId:
        return "链接";
    case UIA_ImageControlTypeId:
        return "图片";
    case UIA_ListItemControlTypeId:
        return "列表项";
    case UIA_ListControlTypeId:
        return "列表";
    case UIA_MenuControlTypeId:
    case UIA_MenuBarControlTypeId:
        return "菜单";
    case UIA_MenuItemControlTypeId:
        return "菜单项";
    case UIA_TabItemControlTypeId:
        return "标签页";
    case UIA_TabControlTypeId:
        return "标签栏";
    case UIA_ToolBarControlTypeId:
        return "工具栏";
    case UIA_TreeItemControlTypeId:
        return "树节点";
    case UIA_TextControlTypeId:
        return "文本";
    case UIA_DocumentControlTypeId:
        return "文档";
    case UIA_PaneControlTypeId:
    case UIA_GroupControlTypeId:
        return "面板";
    case UIA_WindowControlTypeId:
        return "窗口";
    case UIA_TableControlTypeId:
    case UIA_DataGridControlTypeId:
        return "表格";
    default:
        return "元素";
    }
}

bool shouldSkipTopLevel ( HWND hwnd, quint32 excludePid )
{
    if ( !hwnd || !IsWindowVisible ( hwnd ) || IsIconic ( hwnd ) )
        return true;
    DWORD pid = 0;
    GetWindowThreadProcessId ( hwnd, &pid );
    if ( excludePid && pid == excludePid )
        return true;
    const LONG_PTR exStyle = GetWindowLongPtrW ( hwnd, GWL_EXSTYLE );
    if ( exStyle & WS_EX_TRANSPARENT )
    {
        // Ignore pure click-through overlays (except toolbars that still hold real UI)
        if ( exStyle & WS_EX_LAYERED )
            return true;
    }
    const QString cls = windowClass ( hwnd );
    if ( cls == "Progman" || cls == "WorkerW" || cls == "Windows.UI.Core.CoreWindow" )
    {
        // Skip cloaked or desktop wallpaper hosts (keep real UWP CoreWindows when uncloaked)
        if ( cls == "Progman" || cls == "WorkerW" )
            return true;
    }
    if ( isCloakedWindow ( hwnd ) )
        return true;
    return false;
}

struct EnumChildContext
{
    QRect            clipBounds;
    WindowSnapEntry* window;
};

QString nativeControlRole ( HWND child )
{
    const auto name = windowClass ( child );
    if ( name.compare ( "Button", Qt::CaseInsensitive ) == 0 )
    {
        switch ( GetWindowLongPtrW ( child, GWL_STYLE ) & BS_TYPEMASK )
        {
        case BS_GROUPBOX:
            return {};
        case BS_CHECKBOX:
        case BS_AUTOCHECKBOX:
        case BS_3STATE:
        case BS_AUTO3STATE:
            return "复选框";
        case BS_RADIOBUTTON:
        case BS_AUTORADIOBUTTON:
            return "单选框";
        default:
            return "按钮";
        }
    }
    if ( name.compare ( "Edit", Qt::CaseInsensitive ) == 0 )
        return "输入框";
    if ( name.compare ( "ComboBox", Qt::CaseInsensitive ) == 0 )
        return "下拉框";
    if ( name.compare ( "SysLink", Qt::CaseInsensitive ) == 0 )
        return "链接";
    return {};
}

BOOL CALLBACK enumChildProc ( HWND child, LPARAM lp )
{
    if ( !child || !IsWindowVisible ( child ) || IsIconic ( child ) )
        return TRUE;
    auto* ctx = reinterpret_cast<EnumChildContext*> ( lp );
    if ( ctx->window->children.size () >= 180 )
        return FALSE;
    const QRect r = windowFrameBounds ( child ).intersected ( ctx->clipBounds );
    if ( r.width () >= 12 && r.height () >= 12 && r != ctx->clipBounds )
    {
        ctx->window->children.append ( r );
        if ( const auto role = nativeControlRole ( child ); !role.isEmpty () )
            ctx->window->childRoles.insert ( r, role );
    }
    return TRUE;
}

struct EnumTopContext
{
    QRect                   desktop;
    quint32                 excludePid = 0;
    QList<WindowSnapEntry>* entries    = nullptr;
};

BOOL CALLBACK enumTopProc ( HWND hwnd, LPARAM lp )
{
    auto* ctx = reinterpret_cast<EnumTopContext*> ( lp );
    if ( shouldSkipTopLevel ( hwnd, ctx->excludePid ) )
        return TRUE;
    const QRect frame = windowFrameBounds ( hwnd ).intersected ( ctx->desktop );
    if ( frame.width () < 16 || frame.height () < 16 )
        return TRUE;

    WindowSnapEntry entry;
    entry.handle     = quintptr ( hwnd );
    entry.frameRect  = frame;
    entry.clientRect = windowClientBounds ( hwnd ).intersected ( frame );
    entry.title      = windowText ( hwnd );
    entry.className  = windowClass ( hwnd );
    entry.isTopLevel = true;

    EnumChildContext childCtx{ frame, &entry };
    EnumChildWindows ( hwnd, enumChildProc, reinterpret_cast<LPARAM> ( &childCtx ) );
    ctx->entries->append ( std::move ( entry ) );
    return ctx->entries->size () < 256 ? TRUE : FALSE;
}

BOOL CALLBACK enumMonitorProc ( HMONITOR, HDC, LPRECT rect, LPARAM lp )
{
    if ( !rect )
        return TRUE;
    auto*       list = reinterpret_cast<QList<QRect>*> ( lp );
    const QRect r    = toQRect ( *rect );
    if ( !r.isEmpty () )
        list->append ( r );
    return TRUE;
}

// All COM objects remain on the worker that created them.
struct UiaSession
{
    IUIAutomation*             client   = nullptr;
    IUIAutomationCacheRequest* cache    = nullptr;
    IUIAutomationCondition*    children = nullptr;
    HRESULT                    init     = CoInitializeEx ( nullptr, COINIT_MULTITHREADED );

    UiaSession ()
    {
        if ( FAILED ( init ) && init != RPC_E_CHANGED_MODE )
            return;
        if ( FAILED ( CoCreateInstance (
                 CLSID_CUIAutomation,
                 nullptr,
                 CLSCTX_INPROC_SERVER,
                 IID_IUIAutomation,
                 reinterpret_cast<void**> ( &client )
             ) ) )
            return;
        if ( FAILED ( client->CreateCacheRequest ( &cache ) ) || !cache )
            return;
        cache->AddProperty ( UIA_BoundingRectanglePropertyId );
        cache->AddProperty ( UIA_ControlTypePropertyId );
        cache->AddProperty ( UIA_IsOffscreenPropertyId );
        cache->AddProperty ( UIA_ProcessIdPropertyId );
        client->CreateTrueCondition ( &children );
    }
    ~UiaSession ()
    {
        if ( children )
            children->Release ();
        if ( cache )
            cache->Release ();
        if ( client )
            client->Release ();
        if ( SUCCEEDED ( init ) )
            CoUninitialize ();
    }
};

UiaSession& threadUia ()
{
    thread_local UiaSession session;
    return session;
}
std::atomic<bool> g_warmedUp{ false };
} // namespace

void PlatformSnapSnapshot::warmUp ()
{
    if ( g_warmedUp.exchange ( true ) )
        return;
    // Use the same pool as the hover worker. Warming a short-lived thread
    // only to destroy its thread-local UIA client loses the startup benefit.
    QThreadPool::globalInstance ()->start (
        []
        {
            (void) threadUia ();
        }
    );
}

PlatformSnapSnapshot PlatformSnapSnapshot::captureDesktop ( const QRect& virtualDesktopBounds, quint32 excludePid )
{
    PlatformSnapSnapshot snap;
    snap.originBounds = virtualDesktopBounds;
    snap.ignoredPid   = excludePid ? excludePid : quint32 ( GetCurrentProcessId () );
    if ( snap.originBounds.isEmpty () )
    {
        snap.originBounds = {
            GetSystemMetrics ( SM_XVIRTUALSCREEN ),
            GetSystemMetrics ( SM_YVIRTUALSCREEN ),
            GetSystemMetrics ( SM_CXVIRTUALSCREEN ),
            GetSystemMetrics ( SM_CYVIRTUALSCREEN ),
        };
    }

    EnumDisplayMonitors ( nullptr, nullptr, enumMonitorProc, reinterpret_cast<LPARAM> ( &snap.monitors ) );
    EnumTopContext ctx{ snap.originBounds, snap.ignoredPid, &snap.windows };
    EnumWindows ( enumTopProc, reinterpret_cast<LPARAM> ( &ctx ) );
    return snap;
}

QList<ElementSnapResult> PlatformSnapSnapshot::controlsAt ( QPoint imagePixel, int padding ) const
{
    QList<ElementSnapResult> results;
    const auto*              entry = windowAt ( imagePixel );
    if ( !entry || !entry->handle )
        return results;
    const auto hwnd     = reinterpret_cast<HWND> ( entry->handle );
    const auto screenPt = imagePixel + originBounds.topLeft ();
    if ( shouldSkipTopLevel ( hwnd, ignoredPid )
         || windowFrameBounds ( hwnd ).intersected ( originBounds ) != entry->frameRect )
        return results;

    // ElementFromPoint would return the screenshot overlay, even if we later
    // discarded our own PID. Start at the pre-capture HWND and walk only the
    // branch under the pointer. Each level fetches its properties in one call.
    auto& uia = threadUia ();
    if ( SUCCEEDED ( uia.init ) || uia.init == RPC_E_CHANGED_MODE )
    {
        results = browserElementsAt (
            entry->handle,
            entry->className,
            screenPt,
            entry->frameRect,
            originBounds.topLeft (),
            padding
        );
        if ( !results.isEmpty () )
            return results;
    }
    if ( !uia.children )
        return results;
    IUIAutomationElement* node = nullptr;
    if ( FAILED ( uia.client->ElementFromHandle ( hwnd, &node ) ) || !node )
        return results;
    QRect                    clip          = entry->frameRect;
    bool                     insideControl = false;
    QList<ElementSnapResult> nearby;
    for ( int depth = 0; depth < 24; ++depth )
    {
        IUIAutomationElementArray* children = nullptr;
        const auto hr = node->FindAllBuildCache ( TreeScope_Children, uia.children, uia.cache, &children );
        node->Release ();
        node = nullptr;
        if ( FAILED ( hr ) || !children )
            break;
        int count = 0;
        children->get_Length ( &count );
        QRect                    best;
        CONTROLTYPEID            role = 0;
        QList<ElementSnapResult> siblings;
        for ( int i = 0; i < count; ++i )
        {
            IUIAutomationElement* child = nullptr;
            if ( FAILED ( children->GetElement ( i, &child ) ) || !child )
                continue;
            RECT rc{};
            int  pid       = 0;
            BOOL offscreen = FALSE;
            child->get_CachedProcessId ( &pid );
            child->get_CachedIsOffscreen ( &offscreen );
            child->get_CachedBoundingRectangle ( &rc );
            const QRect r = toQRect ( rc ).intersected ( clip );
            if ( offscreen || ( ignoredPid && quint32 ( pid ) == ignoredPid ) || r.isEmpty () )
            {
                child->Release ();
                continue;
            }
            if ( !r.contains ( screenPt ) )
            {
                // The cache request already fetched these properties. Reuse
                // visible sibling controls without any extra provider calls.
                if ( siblings.size () < 48 && r.width () >= 6 && r.height () >= 6 && !padding )
                {
                    CONTROLTYPEID kind = 0;
                    child->get_CachedControlType ( &kind );
                    if ( uiaKind ( kind ) != ElementSnapResult::Other )
                        siblings.append ( { r, uiaRoleName ( kind ), uiaKind ( kind ) } );
                }
                child->Release ();
                continue;
            }
            if ( ( node && !best.contains ( r ) ) || r == best )
            {
                child->Release ();
                continue;
            }
            if ( node )
                node->Release ();
            node = child;
            best = r;
            role = 0;
            child->get_CachedControlType ( &role );
        }
        children->Release ();
        for ( const auto& sibling : std::as_const ( siblings ) )
            if ( nearby.size () < 64 && !sibling.rect.intersects ( best ) )
                nearby.append (
                    { sibling.rect.translated ( -originBounds.topLeft () ), sibling.roleLabel, sibling.kind }
                );
        if ( !node )
            break;

        // Expose the link/button itself when the provider also reports its
        // decorative text as a separate descendant. Keep nested images.
        if ( insideControl && role == UIA_TextControlTypeId )
            break;
        insideControl |= uiaKind ( role ) == ElementSnapResult::Control;
        clip = best;
        if ( best == entry->frameRect )
            continue;
        const QRect padded = best.adjusted ( -padding, -padding, padding, padding ).intersected ( entry->frameRect );
        if ( padded.width () >= 6 && padded.height () >= 6 && padded.contains ( screenPt ) )
        {
            const QRect             local = padded.translated ( -originBounds.topLeft () );
            const ElementSnapResult hit{ local, uiaRoleName ( role ), uiaKind ( role ) };
            if ( !results.isEmpty () && results.first ().rect == local )
            {
                if ( results.first ().kind != ElementSnapResult::Control )
                    results.first () = hit;
            }
            else
                results.prepend ( hit );
        }
    }
    if ( node )
        node->Release ();
    results.append ( nearby );
    return results;
}
#else
void PlatformSnapSnapshot::warmUp ()
{
}

PlatformSnapSnapshot PlatformSnapSnapshot::captureDesktop ( const QRect& virtualDesktopBounds, quint32 excludePid )
{
    PlatformSnapSnapshot snap;
    snap.originBounds = virtualDesktopBounds;
    snap.ignoredPid   = excludePid;
    return snap;
}

QList<ElementSnapResult> PlatformSnapSnapshot::controlsAt ( QPoint, int ) const
{
    return {};
}
#endif

namespace
{
void appendUnique (
    QList<ElementSnapResult>& list,
    const QRect&              rect,
    const QString&            label,
    ElementSnapResult::Kind   kind = ElementSnapResult::Other
)
{
    if ( rect.width () < 6 || rect.height () < 6 )
        return;
    for ( const auto& item : list )
    {
        if ( item.rect == rect )
            return;
    }
    list.append ( { rect, label, kind } );
}

} // namespace

const WindowSnapEntry* PlatformSnapSnapshot::windowAt ( QPoint imagePixel ) const
{
    const QPoint screenPt = originBounds.topLeft () + imagePixel;
    for ( const auto& entry : windows )
        if ( entry.frameRect.contains ( screenPt ) )
            return &entry;
    return nullptr;
}

quintptr PlatformSnapSnapshot::handleAt ( QPoint imagePixel ) const
{
    const auto* entry = windowAt ( imagePixel );
    return entry ? entry->handle : 0;
}

QList<QRect> PlatformSnapSnapshot::windowChainAt ( QPoint imagePixel ) const
{
    QList<QRect> chain;
    for ( const auto& item : hierarchyAt ( imagePixel, SnapDetectionMode::Windows ) )
        if ( item.kind != ElementSnapResult::Screen )
            chain.append ( item.rect );
    return chain;
}

QList<ElementSnapResult> PlatformSnapSnapshot::hierarchyAt (
    QPoint            imagePixel,
    SnapDetectionMode mode,
    int               padding
) const
{
    QList<ElementSnapResult> out;
    if ( mode == SnapDetectionMode::Pixels )
        return out;
    const auto   origin   = originBounds.topLeft ();
    const QPoint screenPt = origin + imagePixel;
    if ( const auto* window = windowAt ( imagePixel ) )
    {
        if ( mode == SnapDetectionMode::Windows )
            padding = 0;
        // EnumChildWindows is Z ordered. A smaller overlapping sibling behind
        // the first visible branch is not another level of that branch.
        QRect branch = window->frameRect;
        for ( const auto& child : window->children )
        {
            if ( !child.contains ( screenPt ) || !branch.contains ( child ) )
                continue;
            branch       = child;
            const auto r = child.adjusted ( -padding, -padding, padding, padding ).intersected ( window->frameRect );
            if ( r == window->frameRect || !r.contains ( screenPt ) )
                continue;
            const auto role = window->childRoles.value ( child );
            if ( role.isEmpty () )
                appendUnique ( out, r.translated ( -origin ), "控件" );
            else
                appendUnique ( out, r.translated ( -origin ), role, ElementSnapResult::Control );
        }
        std::reverse ( out.begin (), out.end () );
        if ( window->clientRect.contains ( screenPt ) && window->clientRect != window->frameRect
             && ( out.isEmpty () || window->clientRect.contains ( out.last ().rect.translated ( origin ) ) ) )
            appendUnique ( out, window->clientRect.translated ( -origin ), "客户区" );
        appendUnique ( out, window->frameRect.translated ( -origin ), "窗口", ElementSnapResult::Window );
    }
    for ( const auto& mon : monitors )
        if ( mon.contains ( screenPt )
             && ( out.isEmpty () || mon.contains ( out.last ().rect.translated ( origin ) ) ) )
            appendUnique ( out, mon.translated ( -origin ), "屏幕", ElementSnapResult::Screen );
    return out;
}
