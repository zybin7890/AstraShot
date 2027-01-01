// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "browser_snap.h"

#include <QTest>
#ifdef Q_OS_WIN
// clang-format off
#include <QtCore/qt_windows.h>
#include <oleacc.h>
#include <servprov.h>
// clang-format on

namespace
{
const QRect  frame ( -1000, -200, 920, 700 );
const QRect  viewport ( -950, -120, 800, 580 );
const QPoint origin ( -1600, -600 );
const QPoint sample ( -902, 20 );

struct TagProvider : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE get_nodeInfo ( BSTR*, short*, BSTR*, UINT*, UINT*, USHORT* ) = 0;
};

// Stack-owned MSAA provider. It serves only synthetic roles and screen bounds,
// never browser content. Count calls that would request text or form values.
struct Node final
    : IAccessible
    , IServiceProvider
    , TagProvider
{
    LONG           role;
    QRect          rect;
    Node*          parent;
    Node*          hit        = nullptr;
    const wchar_t* tag        = nullptr;
    LONG           simpleRole = 0;
    QRect          simpleRect;
    int            textRequests = 0, tagRequests = 0, hits = 0;
    ULONG          refs = 1;

    Node ( LONG role, QRect rect, Node* parent = nullptr )
        : role ( role )
        , rect ( rect )
        , parent ( parent )
    {
    }

    STDMETHODIMP QueryInterface ( REFIID id, void** out ) override
    {
        *out = nullptr;
        if ( id == IID_IUnknown || id == IID_IDispatch || id == IID_IAccessible )
            *out = static_cast<IAccessible*> ( this );
        else if ( id == IID_IServiceProvider )
            *out = static_cast<IServiceProvider*> ( this );
        else
            return E_NOINTERFACE;
        AddRef ();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef () override
    {
        return ++refs;
    }
    ULONG STDMETHODCALLTYPE Release () override
    {
        return --refs;
    }
    STDMETHODIMP QueryService ( REFGUID service, REFIID id, void** out ) override
    {
        constexpr IID dom = { 0x1814ceeb, 0x49e2, 0x407f, { 0xaf, 0x99, 0xfa, 0x75, 0x5a, 0x7d, 0x26, 0x07 } };
        *out              = nullptr;
        if ( service != dom || id != dom || !tag )
            return E_NOINTERFACE;
        *out = static_cast<TagProvider*> ( this );
        AddRef ();
        return S_OK;
    }
    STDMETHODIMP get_nodeInfo ( BSTR* name, short* ns, BSTR* value, UINT* count, UINT* id, USHORT* type ) override
    {
        ++tagRequests;
        *name  = SysAllocString ( tag );
        *type  = 1;
        *value = nullptr;
        *ns = *count = *id = 0;
        return S_OK;
    }
    STDMETHODIMP get_accParent ( IDispatch** out ) override
    {
        *out = parent;
        if ( !parent )
            return S_FALSE;
        parent->AddRef ();
        return S_OK;
    }
    STDMETHODIMP accHitTest ( LONG x, LONG y, VARIANT* out ) override
    {
        ++hits;
        VariantInit ( out );
        if ( !rect.contains ( x, y ) )
            return S_OK; // VT_EMPTY with S_OK is legal.
        if ( hit )
        {
            out->vt       = VT_DISPATCH;
            out->pdispVal = hit;
            hit->AddRef ();
        }
        else
        {
            out->vt   = VT_I4;
            out->lVal = simpleRole ? 7 : CHILDID_SELF;
        }
        return S_OK;
    }
    STDMETHODIMP get_accChild ( VARIANT, IDispatch** child ) override
    {
        *child = nullptr;
        return S_FALSE;
    }
    STDMETHODIMP get_accRole ( VARIANT child, VARIANT* out ) override
    {
        out->vt   = VT_I4;
        out->lVal = child.lVal == 7 ? simpleRole : role;
        return S_OK;
    }
    STDMETHODIMP accLocation ( LONG* x, LONG* y, LONG* width, LONG* height, VARIANT child ) override
    {
        const QRect r = child.lVal == 7 ? simpleRect : rect;
        *x            = r.x ();
        *y            = r.y ();
        *width        = r.width ();
        *height       = r.height ();
        return S_OK;
    }
    STDMETHODIMP get_accName ( VARIANT, BSTR* ) override
    {
        ++textRequests;
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accValue ( VARIANT, BSTR* ) override
    {
        ++textRequests;
        return E_NOTIMPL;
    }
    STDMETHODIMP GetTypeInfoCount ( UINT* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP GetTypeInfo ( UINT, LCID, ITypeInfo** ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP GetIDsOfNames ( REFIID, LPOLESTR*, UINT, LCID, DISPID* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP Invoke ( DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accChildCount ( LONG* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accDescription ( VARIANT, BSTR* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accState ( VARIANT, VARIANT* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accHelp ( VARIANT, BSTR* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accHelpTopic ( BSTR*, VARIANT, LONG* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accKeyboardShortcut ( VARIANT, BSTR* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accFocus ( VARIANT* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accSelection ( VARIANT* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP get_accDefaultAction ( VARIANT, BSTR* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP accSelect ( LONG, VARIANT ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP accNavigate ( LONG, VARIANT, VARIANT* ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP accDoDefaultAction ( VARIANT ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP put_accName ( VARIANT, BSTR ) override
    {
        return E_NOTIMPL;
    }
    STDMETHODIMP put_accValue ( VARIANT, BSTR ) override
    {
        return E_NOTIMPL;
    }
};

LRESULT CALLBACK serve ( HWND host, UINT message, WPARAM w, LPARAM l )
{
    if ( message == WM_GETOBJECT && DWORD ( l ) == DWORD ( OBJID_CLIENT ) )
    {
        auto* root = reinterpret_cast<Node*> ( GetWindowLongPtrW ( host, GWLP_USERDATA ) );
        if ( root )
            return LresultFromObject ( IID_IAccessible, w, static_cast<IAccessible*> ( root ) );
    }
    return DefWindowProcW ( host, message, w, l );
}
} // namespace

class BrowserSnapTests : public QObject
{
    Q_OBJECT
    HWND      host = nullptr;
    WNDCLASSW cls{};
    bool      initialized = false;

    QList<ElementSnapResult> read ( Node& doc, int padding = 0, QString windowClass = "Chrome_WidgetWin_1" )
    {
        SetWindowLongPtrW ( host, GWLP_USERDATA, reinterpret_cast<LONG_PTR> ( &doc ) );
        auto result = browserElementsAt ( quintptr ( host ), windowClass, sample, frame, origin, padding );
        SetWindowLongPtrW ( host, GWLP_USERDATA, 0 );
        return result;
    }
private slots:
    void initTestCase ()
    {
        initialized = SUCCEEDED ( CoInitializeEx ( nullptr, COINIT_MULTITHREADED ) );
        QVERIFY ( initialized );
        cls.hInstance     = GetModuleHandleW ( nullptr );
        cls.lpfnWndProc   = serve;
        cls.lpszClassName = L"AstraShot_TestOnly_SnapProvider";
        QVERIFY ( RegisterClassW ( &cls ) );
        host =
            CreateWindowExW ( 0, cls.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, cls.hInstance, nullptr );
        QVERIFY ( host );
        QVERIFY ( !IsWindowVisible ( host ) );
    }

    void cleanupTestCase ()
    {
        if ( host )
            DestroyWindow ( host );
        UnregisterClassW ( cls.lpszClassName, cls.hInstance );
        if ( initialized )
            CoUninitialize ();
    }

    void nestedLabelAndButton ()
    {
        Node doc ( ROLE_SYSTEM_DOCUMENT, viewport );
        Node section ( ROLE_SYSTEM_GROUPING, { -950, -50, 600, 370 }, &doc );
        section.tag = L"SECTION";
        Node button ( ROLE_SYSTEM_PUSHBUTTON, { -968, 0, 128, 44 }, &section );
        Node label ( ROLE_SYSTEM_STATICTEXT, { -934, 9, 70, 18 }, &button );
        doc.hit           = &button;
        button.hit        = &label;
        const auto result = read ( doc, 3 );
        QCOMPARE ( result.size (), 2 );
        QCOMPARE ( result[ 0 ].roleLabel, "按钮" );
        QCOMPARE ( result[ 0 ].rect, QRect ( 650, 597, 113, 50 ) );
        QCOMPARE ( result[ 1 ].roleLabel, "区域" );
        QCOMPARE ( result[ 1 ].rect, QRect ( 650, 547, 603, 376 ) );
        QCOMPARE ( section.tagRequests, 1 );
        QCOMPARE ( button.textRequests + label.textRequests, 0 );
        QCOMPARE ( button.refs + label.refs + section.refs + doc.refs, 4UL );
    }

    void tableHeader ()
    {
        Node doc ( ROLE_SYSTEM_DOCUMENT, viewport );
        Node section ( ROLE_SYSTEM_GROUPING, { -950, -50, 600, 370 }, &doc );
        section.tag = L"SECTION";
        Node header ( ROLE_SYSTEM_COLUMNHEADER, { -937, 3, 122, 33 }, &section );
        Node label ( ROLE_SYSTEM_STATICTEXT, { -923, 9, 70, 18 }, &header );
        for ( auto role : { ROLE_SYSTEM_COLUMNHEADER, ROLE_SYSTEM_ROWHEADER, ROLE_SYSTEM_GROUPING } )
        {
            header.role = role;
            header.tag  = L"TH";
            for ( auto* target : { &header, &label } )
            {
                doc.hit           = target;
                const auto result = read ( doc );
                QCOMPARE ( result.size (), 2 );
                QCOMPARE ( result[ 0 ].roleLabel, "表头" );
                QCOMPARE ( result[ 0 ].rect, header.rect.translated ( -origin ) );
                QCOMPARE ( result[ 1 ].roleLabel, "区域" );
            }
        }
        QCOMPARE ( header.textRequests + label.textRequests, 0 );
    }

    void imageInsideLink ()
    {
        Node doc ( ROLE_SYSTEM_DOCUMENT, viewport );
        Node link ( ROLE_SYSTEM_LINK, { -940, -12, 200, 100 }, &doc );
        Node image ( ROLE_SYSTEM_GRAPHIC, { -920, 5, 40, 40 }, &link );
        doc.hit     = &image;
        auto result = read ( doc, 0, "MozillaWindowClass" );
        QCOMPARE ( result.size (), 2 );
        QCOMPARE ( result[ 0 ].roleLabel, "图片" );
        QCOMPARE ( result[ 1 ].roleLabel, "链接" );
        image.rect = link.rect;
        result     = read ( doc );
        QCOMPARE ( result.size (), 1 );
        QCOMPARE ( result.first ().roleLabel, "链接" );
        link.role  = ROLE_SYSTEM_PUSHBUTTON;
        image.rect = { -920, 5, 40, 40 };
        result     = read ( doc );
        QCOMPARE ( result.size (), 1 );
        QCOMPARE ( result.first ().roleLabel, "按钮" );
    }

    void simpleChildAndHtmlControl ()
    {
        Node doc ( ROLE_SYSTEM_DOCUMENT, viewport );
        doc.simpleRole = ROLE_SYSTEM_TEXT;
        doc.simpleRect = { -917, 3, 180, 40 };
        auto result    = read ( doc );
        QCOMPARE ( result.size (), 1 );
        QCOMPARE ( result.first ().roleLabel, "输入框" );
        QCOMPARE ( result.first ().rect, QRect ( 683, 603, 180, 40 ) );
        QCOMPARE ( doc.textRequests + doc.tagRequests, 0 );

        Node custom ( ROLE_SYSTEM_GROUPING, doc.simpleRect, &doc );
        doc.hit    = &custom;
        custom.tag = L"button";
        result     = read ( doc );
        QCOMPARE ( result.size (), 1 );
        QCOMPARE ( result.first ().roleLabel, "按钮" );
        QCOMPARE ( custom.tagRequests, 1 );
    }

    void nonPageAndStaleGeometry ()
    {
        Node toolbar ( ROLE_SYSTEM_TOOLBAR, frame );
        Node button ( ROLE_SYSTEM_PUSHBUTTON, { -918, 0, 80, 44 }, &toolbar );
        toolbar.hit = &button;
        QVERIFY ( read ( toolbar, 0, "CabinetWClass" ).isEmpty () );
        QCOMPARE ( toolbar.hits, 0 );
        QVERIFY ( read ( toolbar ).isEmpty () );
        toolbar.role = ROLE_SYSTEM_DOCUMENT;
        button.rect  = { -840, 2, 150, 60 };
        QVERIFY ( read ( toolbar ).isEmpty () );
        toolbar.hit = &toolbar;
        QVERIFY ( read ( toolbar ).isEmpty () );
        QVERIFY ( browserElementsAt ( 0, "Chrome_WidgetWin_1", sample, frame, origin, 0 ).isEmpty () );
    }
};

QTEST_GUILESS_MAIN ( BrowserSnapTests )
#include "browser_snap_tests.moc"
#endif
