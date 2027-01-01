// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "explorerfiles.h"

#ifdef Q_OS_WIN
#include <exdisp.h>
#include <QScopeGuard>
#include <QtCore/qt_windows.h>
#include <shlguid.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace
{
using Microsoft::WRL::ComPtr;

QStringList selectedFiles ( IShellView* view )
{
    ComPtr<IFolderView2>    folder;
    ComPtr<IShellItemArray> selection;
    DWORD                   count = 0;
    if ( FAILED ( view->QueryInterface ( IID_PPV_ARGS ( &folder ) ) )
         || folder->GetSelection ( FALSE, &selection ) != S_OK || FAILED ( selection->GetCount ( &count ) ) )
        return {};
    QStringList paths;
    for ( DWORD i = 0; i < count; ++i )
    {
        ComPtr<IShellItem> item;
        SFGAOF             attributes{};
        PWSTR              path = nullptr;
        if ( FAILED ( selection->GetItemAt ( i, &item ) )
             || FAILED ( item->GetAttributes ( SFGAO_FILESYSTEM, &attributes ) ) || !( attributes & SFGAO_FILESYSTEM )
             || FAILED ( item->GetDisplayName ( SIGDN_FILESYSPATH, &path ) ) )
            continue;
        paths.append ( QString::fromWCharArray ( path ) );
        CoTaskMemFree ( path );
    }
    return paths;
}
} // namespace

QStringList selectedExplorerFiles ()
{
    const auto foreground = GetForegroundWindow ();
    wchar_t    name[ 64 ]{};
    if ( !foreground || !GetClassNameW ( foreground, name, 64 )
         || ( wcscmp ( name, L"CabinetWClass" ) && wcscmp ( name, L"ExploreWClass" ) ) )
        return {};
    if ( FAILED ( CoInitializeEx ( nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE ) ) )
        return {};
    const auto cleanup = qScopeGuard (
        []
        {
            CoUninitialize ();
        }
    );
    ComPtr<IShellWindows> windows;
    long                  count = 0;
    if ( FAILED ( CoCreateInstance ( CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS ( &windows ) ) )
         || FAILED ( windows->get_Count ( &count ) ) )
        return {};
    VARIANT index{};
    index.vt = VT_I4;
    for ( long i = 0; i < count; ++i )
    {
        index.lVal = i;
        ComPtr<IDispatch>        item;
        ComPtr<IWebBrowserApp>   app;
        ComPtr<IServiceProvider> provider;
        ComPtr<IShellBrowser>    browser;
        ComPtr<IShellView>       view;
        SHANDLE_PTR              frame = 0;
        HWND                     pane  = nullptr;
        if ( windows->Item ( index, &item ) != S_OK || !item || FAILED ( item.As ( &app ) )
             || FAILED ( app->get_HWND ( &frame ) ) || reinterpret_cast<HWND> ( frame ) != foreground
             || FAILED ( item.As ( &provider ) )
             || FAILED ( provider->QueryService ( SID_STopLevelBrowser, IID_PPV_ARGS ( &browser ) ) )
             || FAILED ( browser->QueryActiveShellView ( &view ) ) || !view || FAILED ( view->GetWindow ( &pane ) ) )
            continue;
        // Windows 11 tabs share the same top-level HWND. Read only the
        // visible view in the still-foreground frame, never a background tab.
        if ( IsWindowVisible ( pane ) && GetAncestor ( pane, GA_ROOT ) == foreground
             && GetForegroundWindow () == foreground )
            return selectedFiles ( view.Get () );
    }
    return {};
}
#else
QStringList selectedExplorerFiles ()
{
    return {};
}
#endif
