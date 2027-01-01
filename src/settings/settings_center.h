// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QDialog>
#include <QMap>
#include <QString>

class GlobalKeys;
class QStackedWidget;
class QButtonGroup;
class QLabel;
class QVBoxLayout;

class SettingsCenter final : public QDialog
{
    Q_OBJECT
public:
    enum Page
    {
        SystemPage = 0,
        AppearancePage,
        CapturePage,
        PinPage,
        SavePage,
        AnnotationPage,
        GlobalHotkeysPage,
        LocalHotkeysPage,
        MousePage,
        ImportAboutPage
    };

    explicit SettingsCenter ( QWidget* parent = nullptr, Page initial = SystemPage, GlobalKeys* keys = nullptr );
    void showPage ( Page page );
    void setGlobalIssue ( const QString& issue );
    void setTrayAvailable ( bool available );
    void setClosedPinCount ( int count );
    void setRunAtStartupState ( bool enabled );

signals:
    void themeChanged ();
    void hotkeysChanged ();
    void pinSettingsChanged ();
    void clearClosedPinsRequested ();
    void profileImported ();
    void resetAllRequested ();
    void runAtStartupToggled ( bool enabled );
    void openDataFolderRequested ();

private:
    GlobalKeys*     desktopKeys;
    QStackedWidget* pages            = nullptr;
    QButtonGroup*   navButtons       = nullptr;
    QLabel*         globalIssueLabel = nullptr;
    QLabel*         closedPinsLabel  = nullptr;
    QLabel*         profileBadge     = nullptr;
    bool            trayAvailable    = true;
    bool            rebuilding       = false;

    void     buildUi ();
    void     rebuildAllPages ();
    QWidget* wrapPage ( const QString& title, QWidget* content );
    QWidget* makeCard ( QWidget* parent = nullptr );
    void     addDivider ( QVBoxLayout* layout );
    QWidget* makeRow ( const QString& title, QWidget* control, const QString& subtitle = {} );

    QWidget* buildSystemPage ();
    QWidget* buildAppearancePage ();
    QWidget* buildCapturePage ();
    QWidget* buildPinPage ();
    QWidget* buildSavePage ();
    QWidget* buildAnnotationPage ();
    QWidget* buildGlobalHotkeysPage ();
    QWidget* buildLocalHotkeysPage ();
    QWidget* buildMousePage ();
    QWidget* buildImportAboutPage ();
};
