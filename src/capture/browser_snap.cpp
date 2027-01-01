// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "browser_snap.h"

#ifdef Q_OS_WIN
#include <QDeadlineTimer>
#include <QScopeGuard>
// clang-format off
#include <QtCore/qt_windows.h>
#include <oleacc.h>
#include <servprov.h>
#include <wrl/client.h>
// clang-format on

namespace BrowserSnapCom
{
// The first slot after IUnknown is the only ISimpleDOMNode member needed.
// https://chromium.googlesource.com/chromium/src/+/HEAD/third_party/isimpledom/ISimpleDOMNode.idl
constexpr IID simpleDomId = { 0x1814ceeb, 0x49e2, 0x407f, { 0xaf, 0x99, 0xfa, 0x75, 0x5a, 0x7d, 0x26, 0x07 } };
struct SimpleDomNode : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE get_nodeInfo ( BSTR*, short*, BSTR*, UINT*, UINT*, USHORT* ) = 0;
};
} // namespace BrowserSnapCom

namespace
{
using BrowserSnapCom::simpleDomId;
using BrowserSnapCom::SimpleDomNode;
using Microsoft::WRL::ComPtr;

// Only generic containers need an HTML tag. For text, links, document and
// form controls, use the MSAA role alone to avoid requesting their values.
QString containerTag ( IAccessible* item )
{
    ComPtr<IServiceProvider> provider;
    ComPtr<SimpleDomNode>    node;
    if ( FAILED ( item->QueryInterface ( IID_PPV_ARGS ( &provider ) ) ) || !provider )
        return {};
    auto** out = reinterpret_cast<void**> ( node.GetAddressOf () );
    if ( FAILED ( provider->QueryService ( simpleDomId, simpleDomId, out ) ) || !node )
        return {};
    BSTR       name = nullptr, unused = nullptr;
    short      ns       = 0;
    UINT       children = 0, id = 0;
    USHORT     type = 0;
    const auto hr   = node->get_nodeInfo ( &name, &ns, &unused, &children, &id, &type );
    SysFreeString ( unused );
    const auto tag = hr == S_OK && type == 1 && name ? QString::fromWCharArray ( name ).toLower () : QString ();
    SysFreeString ( name );
    return tag;
}

struct RenderTarget
{
    QPoint point;
    HWND   handle = nullptr;
    QRect  bounds;
};

BOOL CALLBACK findRenderer ( HWND child, LPARAM data )
{
    auto&   target = *reinterpret_cast<RenderTarget*> ( data );
    wchar_t cls[ 64 ]{};
    RECT    rect{};
    if ( !GetClassNameW ( child, cls, 64 ) || wcscmp ( cls, L"Chrome_RenderWidgetHostHWND" )
         || !IsWindowVisible ( child ) || !GetWindowRect ( child, &rect ) )
        return TRUE;
    const QRect bounds ( rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top );
    if ( !bounds.contains ( target.point ) )
        return TRUE;
    target.handle = child;
    target.bounds = bounds;
    return FALSE;
}

// Providers can return a leaf, an intermediate IDispatch, or a simple
// child ID whose properties are still served by the current object.
bool hitTest ( ComPtr<IAccessible>& item, VARIANT& child, QPoint point, const QDeadlineTimer& deadline )
{
    for ( int depth = 0; depth < 16 && !deadline.hasExpired (); ++depth )
    {
        VARIANT    hit{};
        const auto clear = qScopeGuard (
            [ & ]
            {
                VariantClear ( &hit );
            }
        );
        const auto hr = item->accHitTest ( point.x (), point.y (), &hit );
        if ( hr == E_NOTIMPL && depth )
            return true;
        if ( hr != S_OK )
            return false;
        ComPtr<IDispatch> dispatch;
        if ( hit.vt == VT_I4 )
        {
            if ( hit.lVal == CHILDID_SELF )
                return true;
            if ( item->get_accChild ( hit, &dispatch ) != S_OK || !dispatch )
            {
                child.lVal = hit.lVal;
                return true;
            }
        }
        else if ( hit.vt == VT_DISPATCH && hit.pdispVal )
            dispatch = hit.pdispVal;
        else
            return false;
        ComPtr<IAccessible> next;
        if ( FAILED ( dispatch.As ( &next ) ) || !next )
            return false;
        if ( next.Get () == item.Get () )
            return true;
        item = std::move ( next );
    }
    return false;
}

struct Element
{
    QRect   rect;
    QString label;
    enum Kind
    {
        Container,
        Control,
        Link,
        Text,
        Image
    } kind = Container;
};

Element describe ( LONG role, const QString& tag )
{
    if ( role == ROLE_SYSTEM_PUSHBUTTON || role == ROLE_SYSTEM_BUTTONDROPDOWN || tag == "button" )
        return { {}, "按钮", Element::Control };
    if ( role == ROLE_SYSTEM_LINK || tag == "a" )
        return { {}, "链接", Element::Link };
    if ( role == ROLE_SYSTEM_GRAPHIC || tag == "img" || tag == "picture" || tag == "svg" || tag == "canvas" )
        return { {}, "图片", Element::Image };
    if ( role == ROLE_SYSTEM_TEXT || tag == "input" || tag == "textarea" )
        return { {}, "输入框", Element::Control };
    if ( role == ROLE_SYSTEM_COMBOBOX || role == ROLE_SYSTEM_DROPLIST || tag == "select" )
        return { {}, "下拉框", Element::Control };
    if ( role == ROLE_SYSTEM_CHECKBUTTON )
        return { {}, "复选框", Element::Control };
    if ( role == ROLE_SYSTEM_RADIOBUTTON )
        return { {}, "单选框", Element::Control };
    if ( role == ROLE_SYSTEM_MENUITEM )
        return { {}, "菜单项", Element::Control };
    if ( role == ROLE_SYSTEM_LISTITEM || tag == "li" )
        return { {}, "列表项" };
    if ( role == ROLE_SYSTEM_COLUMNHEADER || role == ROLE_SYSTEM_ROWHEADER || tag == "th" )
        return { {}, "表头", Element::Control };
    if ( role == ROLE_SYSTEM_CELL || tag == "td" )
        return { {}, "单元格" };
    if ( role == ROLE_SYSTEM_STATICTEXT || tag == "p" || tag == "label" )
        return { {}, "文本", Element::Text };
    if ( tag == "article" || tag == "section" || tag == "form" || tag == "figure" )
        return { {}, "区域" };
    if ( tag == "video" )
        return { {}, "视频" };
    return {};
}

QRect screenBounds ( IAccessible* item, VARIANT child )
{
    LONG x = 0, y = 0, w = 0, h = 0;
    if ( item->accLocation ( &x, &y, &w, &h, child ) != S_OK || w <= 0 || h <= 0 )
        return {};
    return { int ( x ), int ( y ), int ( w ), int ( h ) };
}
} // namespace

QList<ElementSnapResult> browserElementsAt (
    quintptr       handle,
    const QString& windowClass,
    QPoint         screenPt,
    QRect          clipBounds,
    QPoint         imageOrigin,
    int            padding
)
{
    const bool chromium = windowClass.startsWith ( "Chrome_WidgetWin_" );
    if ( !handle || !clipBounds.contains ( screenPt )
         || ( !chromium && windowClass != "Chrome_RenderWidgetHostHWND" && windowClass != "MozillaWindowClass"
              && windowClass != "Internet Explorer_Server" && windowClass != "IEFrame" ) )
        return {};

    // A global hit test would see the screenshot overlay. Start at the
    // captured window, preferring its visible renderer where available.
    auto hwnd = reinterpret_cast<HWND> ( handle );
    if ( !IsWindow ( hwnd ) || IsHungAppWindow ( hwnd ) )
        return {};
    if ( chromium )
    {
        RenderTarget renderer{ screenPt, nullptr, {} };
        EnumChildWindows ( hwnd, findRenderer, reinterpret_cast<LPARAM> ( &renderer ) );
        if ( renderer.handle )
        {
            hwnd = renderer.handle;
            clipBounds &= renderer.bounds;
        }
    }

    // Bound additional work between calls. An in-progress provider call
    // cannot be interrupted, so this entire function stays on the worker.
    const QDeadlineTimer deadline ( 65 );
    ComPtr<IAccessible>  item;
    VARIANT              child{};
    child.vt   = VT_I4;
    child.lVal = CHILDID_SELF;
    auto** out = reinterpret_cast<void**> ( item.GetAddressOf () );
    if ( FAILED ( AccessibleObjectFromWindow ( hwnd, OBJID_CLIENT, IID_IAccessible, out ) ) || !item
         || !hitTest ( item, child, screenPt, deadline ) )
        return {};

    QList<Element> path;
    bool           webContent = false;
    for ( int depth = 0; depth < 24 && !deadline.hasExpired (); ++depth )
    {
        VARIANT    value{};
        const auto hr   = item->get_accRole ( child, &value );
        const auto role = hr == S_OK && value.vt == VT_I4 ? value.lVal : 0;
        VariantClear ( &value );
        if ( role == ROLE_SYSTEM_WINDOW || role == ROLE_SYSTEM_TOOLBAR || role == ROLE_SYSTEM_MENUBAR )
            break;
        if ( role == ROLE_SYSTEM_DOCUMENT )
        {
            webContent          = true;
            const auto viewport = screenBounds ( item.Get (), child );
            if ( !viewport.isEmpty () )
                clipBounds &= viewport;
            break;
        }
        QString tag;
        if ( child.lVal == CHILDID_SELF
             && ( role == ROLE_SYSTEM_GROUPING || role == ROLE_SYSTEM_PANE || role == ROLE_SYSTEM_CLIENT ) )
        {
            tag = containerTag ( item.Get () );
            webContent |= !tag.isEmpty ();
        }
        auto node = describe ( role, tag );
        if ( !node.label.isEmpty () )
        {
            node.rect = screenBounds ( item.Get (), child );
            if ( node.rect.contains ( screenPt ) )
            {
                // Ignore a button's decorative text/icon, but keep an
                // independently selectable image inside a larger link.
                while (
                    !path.isEmpty () && ( node.kind == Element::Control || node.kind == Element::Link )
                    && ( path.last ().kind == Element::Text
                         || ( path.last ().kind == Element::Image
                              && ( node.kind == Element::Control || path.last ().rect == node.rect ) ) )
                )
                    path.removeLast ();
                path.append ( std::move ( node ) );
            }
        }
        if ( child.lVal != CHILDID_SELF )
        {
            child.lVal = CHILDID_SELF;
            continue;
        }
        ComPtr<IDispatch>   parent;
        ComPtr<IAccessible> next;
        if ( item->get_accParent ( &parent ) != S_OK || !parent || FAILED ( parent.As ( &next ) ) || !next
             || next.Get () == item.Get () )
            break;
        item = std::move ( next );
    }
    if ( !webContent || !clipBounds.contains ( screenPt ) )
        return {};

    QList<ElementSnapResult> result;
    for ( const auto& node : path )
    {
        const auto rect = node.rect.adjusted ( -padding, -padding, padding, padding ).intersected ( clipBounds );
        if ( !rect.contains ( screenPt ) || rect == clipBounds || rect.width () < 6 || rect.height () < 6 )
            continue;
        const auto local = rect.translated ( -imageOrigin );
        if ( !result.isEmpty () && ( result.last ().rect == local || !local.contains ( result.last ().rect ) ) )
            continue;
        const auto kind = node.kind == Element::Control || node.kind == Element::Link ? ElementSnapResult::Control
                        : node.kind == Element::Image                                 ? ElementSnapResult::Image
                                                                                      : ElementSnapResult::Other;
        result.append ( { local, node.label, kind } );
    }
    return result;
}
#else
QList<ElementSnapResult> browserElementsAt ( quintptr, const QString&, QPoint, QRect, QPoint, int )
{
    return {};
}
#endif
