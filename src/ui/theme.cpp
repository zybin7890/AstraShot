// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "theme.h"

#include "icons.h"
#include "profile.h"
#include "ui.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QMessageBox>
#include <QProxyStyle>
#include <QSettings>
#include <QStyleHints>

namespace
{
Theme::PaletteTokens g_tokens;

class CompactDialogStyle final : public QProxyStyle
{
public:
    CompactDialogStyle ()
        : QProxyStyle ( "Fusion" )
    {
    }

    void polish ( QWidget* widget ) override
    {
        QProxyStyle::polish ( widget );
        auto* action = qobject_cast<QPushButton*> ( widget );
        auto* row    = action ? qobject_cast<QDialogButtonBox*> ( action->parentWidget () ) : nullptr;
        if ( !row )
            return;

        const auto role    = row->standardButton ( action );
        const bool primary = role == QDialogButtonBox::Ok || role == QDialogButtonBox::Yes
                          || role == QDialogButtonBox::Save || role == QDialogButtonBox::Open;
        if ( !primary && role != QDialogButtonBox::No && role != QDialogButtonBox::Cancel
             && role != QDialogButtonBox::Close )
            return;
        auto icon = primary ? Check : Close;
        if ( role == QDialogButtonBox::Save )
            icon = Save;
        if ( role == QDialogButtonBox::Open )
            icon = Open;
        action->setProperty ( "shotPrimary", primary );
        action->setIcon ( Icons::render ( icon, primary ? QColor ( "#ffffff" ) : g_tokens.textPrimary ) );
        action->setIconSize ( { 15, 15 } );
        action->setMinimumSize ( 84, 30 );
        action->setCursor ( Qt::PointingHandCursor );
        if ( qobject_cast<QMessageBox*> ( row->window () ) )
        {
            if ( role == QDialogButtonBox::Ok )
                action->setText ( "确定" );
            else if ( role == QDialogButtonBox::Yes )
                action->setText ( "是(&Y)" );
            else if ( role == QDialogButtonBox::No )
                action->setText ( "否(&N)" );
        }
    }
};

QColor parseColorSetting ( const QString& raw, const QColor& fallback )
{
    if ( raw.isEmpty () )
        return fallback;
    QColor c ( raw );
    if ( !c.isValid () && raw.size () == 8 )
        c = QColor ( "#" + raw );
    return c.isValid () ? c : fallback;
}
} // namespace

namespace Theme
{
Mode configuredMode ()
{
    const auto& v = PixProfile::values ();
    if ( v.contains ( "Appearance.ThemeMode" ) )
        return Mode ( qBound ( 0, v.value ( "Appearance.ThemeMode" ).toInt ( 1 ), 2 ) );
    return Mode::Dark;
}

bool isDark ()
{
    const auto m = configuredMode ();
    if ( m == Mode::Light )
        return false;
    if ( m == Mode::Dark )
        return true;
    if ( qApp && qApp->styleHints () )
        return qApp->styleHints ()->colorScheme () != Qt::ColorScheme::Light;
    return true;
}

QColor accentColor ()
{
    const QString custom = QSettings ().value ( "ui/accentColor" ).toString ();
    return parseColorSetting ( custom, QColor ( "#3b82f6" ) );
}

QColor lockBorderColor ()
{
    return parseColorSetting ( QSettings ().value ( "ui/lockBorderColor" ).toString (), QColor ( "#f59e0b" ) );
}

QColor maskColor ()
{
    const QString raw = QSettings ().value ( "ui/maskColor" ).toString ();
    return parseColorSetting ( raw, QColor ( 0, 0, 0, 128 ) );
}

QColor passThroughColor ()
{
    return parseColorSetting ( QSettings ().value ( "ui/passThroughColor" ).toString (), QColor ( "#22c55e" ) );
}

int toolbarIconSize ()
{
    const int level = QSettings ().value ( "ui/toolbarIconSize", 1 ).toInt ();
    return level == 0 ? 15 : level == 2 ? 20 : 17;
}

const PaletteTokens& tokens ()
{
    return g_tokens;
}

QString floatingBarStyle ( bool dark )
{
    const QColor accent = accentColor ();
    if ( dark )
    {
        return QString (
            "QWidget#strip{background:rgba(26,29,35,246);border:1px solid rgba(255,255,255,26);border-radius:8px;}"
            "QWidget#strip QPushButton{background:transparent;border:none;border-radius:5px;color:#e5e9f0;padding:0;}"
            "QWidget#strip QPushButton:hover{background:rgba(255,255,255,22);}"
            "QWidget#strip QPushButton:checked{background:rgba(%1,%2,%3,56);color:#ffffff;}"
            "QWidget#strip QPushButton#primary{background:%4;color:#ffffff;border-radius:5px;}"
            "QWidget#strip QPushButton#primary:hover{background:%5;}"
            "QWidget#strip QLabel{color:#c9d1dc;background:transparent;font-size:12px;}"
            "QWidget#strip QSpinBox,QWidget#strip QComboBox{background:#252931;color:#eef2f6;border:1px solid "
            "rgba(255,255,255,26);border-radius:5px;padding:2px 6px;font-size:12px;}"
            "QWidget#strip QSlider::groove:horizontal{height:3px;background:#3a404c;border-radius:1.5px;}"
            "QWidget#strip QSlider::sub-page:horizontal{background:%4;border-radius:1.5px;}"
            "QWidget#strip QSlider::handle:horizontal{width:12px;height:12px;margin:-4.5px "
            "0;border-radius:6px;background:#f8fafc;border:1px solid %4;}"
        )
            .arg ( accent.red () )
            .arg ( accent.green () )
            .arg ( accent.blue () )
            .arg ( accent.name (), accent.darker ( 112 ).name () );
    }
    return QString (
        "QWidget#strip{background:rgba(255,255,255,248);border:1px solid rgba(15,23,42,26);border-radius:8px;}"
        "QWidget#strip QPushButton{background:transparent;border:none;border-radius:5px;color:#1e293b;padding:0;}"
        "QWidget#strip QPushButton:hover{background:rgba(15,23,42,14);}"
        "QWidget#strip QPushButton:checked{background:rgba(%1,%2,%3,36);color:%4;}"
        "QWidget#strip QPushButton#primary{background:%4;color:#ffffff;border-radius:5px;}"
        "QWidget#strip QPushButton#primary:hover{background:%5;}"
        "QWidget#strip QLabel{color:#334155;background:transparent;font-size:12px;}"
        "QWidget#strip QSpinBox,QWidget#strip QComboBox{background:#f8fafc;color:#0f172a;border:1px solid "
        "#cbd5e1;border-radius:5px;padding:2px 6px;font-size:12px;}"
        "QWidget#strip QSlider::groove:horizontal{height:3px;background:#cbd5e1;border-radius:1.5px;}"
        "QWidget#strip QSlider::sub-page:horizontal{background:%4;border-radius:1.5px;}"
        "QWidget#strip QSlider::handle:horizontal{width:12px;height:12px;margin:-4.5px "
        "0;border-radius:6px;background:#ffffff;border:1px solid %4;}"
    )
        .arg ( accent.red () )
        .arg ( accent.green () )
        .arg ( accent.blue () )
        .arg ( accent.name (), accent.darker ( 112 ).name () );
}

void apply ()
{
    Icons::clearCache ();
    const bool   dark      = isDark ();
    const QColor accent    = accentColor ();
    g_tokens.dark          = dark;
    g_tokens.accent        = accent;
    g_tokens.accentHover   = dark ? accent.lighter ( 112 ) : accent.darker ( 110 );
    g_tokens.accentPressed = dark ? accent.darker ( 114 ) : accent.darker ( 124 );
    g_tokens.accentSoft    = QColor ( accent.red (), accent.green (), accent.blue (), dark ? 52 : 34 );
    g_tokens.danger        = QColor ( "#ef4444" );
    g_tokens.dangerSoft    = QColor ( 239, 68, 68, dark ? 44 : 28 );
    g_tokens.success       = QColor ( "#22c55e" );
    g_tokens.warning       = QColor ( "#f59e0b" );

    if ( dark )
    {
        g_tokens.windowBg      = QColor ( "#16181c" );
        g_tokens.sidebarBg     = QColor ( "#121417" );
        g_tokens.cardBg        = QColor ( "#1e2127" );
        g_tokens.surfaceBg     = QColor ( "#232730" );
        g_tokens.toolbarBg     = QColor ( 26, 29, 35, 246 );
        g_tokens.inputBg       = QColor ( "#252931" );
        g_tokens.hoverBg       = QColor ( "#2b303a" );
        g_tokens.pressedBg     = QColor ( "#323845" );
        g_tokens.border        = QColor ( 255, 255, 255, 22 );
        g_tokens.borderStrong  = QColor ( 255, 255, 255, 38 );
        g_tokens.textPrimary   = QColor ( "#eef2f6" );
        g_tokens.textSecondary = QColor ( "#b6becb" );
        g_tokens.textMuted     = QColor ( "#828c9c" );
    }
    else
    {
        g_tokens.windowBg      = QColor ( "#f5f7fa" );
        g_tokens.sidebarBg     = QColor ( "#eef1f6" );
        g_tokens.cardBg        = QColor ( "#ffffff" );
        g_tokens.surfaceBg     = QColor ( "#f8fafc" );
        g_tokens.toolbarBg     = QColor ( 255, 255, 255, 248 );
        g_tokens.inputBg       = QColor ( "#ffffff" );
        g_tokens.hoverBg       = QColor ( "#edf2f7" );
        g_tokens.pressedBg     = QColor ( "#e2e8f0" );
        g_tokens.border        = QColor ( "#e2e8f0" );
        g_tokens.borderStrong  = QColor ( "#cbd5e1" );
        g_tokens.textPrimary   = QColor ( "#0f172a" );
        g_tokens.textSecondary = QColor ( "#334155" );
        g_tokens.textMuted     = QColor ( "#64748b" );
    }

    qApp->setStyle ( new CompactDialogStyle );

    QFont      f        = qApp->font ();
    const auto families = QFontDatabase::families ();
    for (
        const auto& family :
        QStringList{ "Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans CJK SC", "Segoe UI", "Noto Sans" }
    )
    {
        if ( families.contains ( family ) )
        {
            f.setFamily ( family );
            break;
        }
    }
    auto preferred = PixProfile::values ().value ( "Appearance.ThemeFont#s.win" ).toString ();
    if ( preferred == "微软雅黑" )
        preferred = "Microsoft YaHei";
    if ( !preferred.isEmpty () && families.contains ( preferred ) )
        f.setFamily ( preferred );
    f.setPixelSize ( 13 );
    qApp->setFont ( f );

    auto pal = qApp->palette ();
    pal.setColor ( QPalette::Window, g_tokens.windowBg );
    pal.setColor ( QPalette::Base, g_tokens.inputBg );
    pal.setColor ( QPalette::AlternateBase, g_tokens.surfaceBg );
    pal.setColor ( QPalette::Button, g_tokens.surfaceBg );
    pal.setColor ( QPalette::Highlight, g_tokens.accent );
    pal.setColor ( QPalette::HighlightedText, Qt::white );
    for ( auto role : { QPalette::Text, QPalette::WindowText, QPalette::ButtonText } )
    {
        pal.setColor ( role, g_tokens.textPrimary );
        pal.setColor ( QPalette::Disabled, role, g_tokens.textMuted );
    }
    pal.setColor ( QPalette::PlaceholderText, g_tokens.textMuted );
    qApp->setPalette ( pal );

    const QString css = QString ( R"(
QWidget#home, QDialog, QWidget#settingsRoot { background: %1; color: %2; }
QWidget#settingsSidebar { background: %3; border-right: 1px solid %4; }
QFrame#settingsCard, QFrame#card { background: %5; border: 1px solid %4; border-radius: 8px; }
QFrame#settingsDivider { background: %4; max-height: 1px; min-height: 1px; border: none; }
QWidget#historyList { background: %5; border: 1px solid %4; border-radius: 8px; }
QFrame#historyRow { background: transparent; border: none; border-bottom: 1px solid %4; }
QFrame#historyRow:hover { background: %6; }
QLabel { background: transparent; color: %2; }
QLabel#title { font-weight: 600; font-size: 18px; color: %2; }
QLabel#pageTitle { font-weight: 600; font-size: 17px; color: %2; }
QLabel#section { font-weight: 600; font-size: 13px; color: %2; }
QLabel#muted { font-size: 12px; color: %7; }
QLabel#hint { font-size: 11px; color: %8; }
QLabel#binding { color: %8; font-size: 11px; }
QLabel#badge { font-size: 11px; color: %9; background: %10; border-radius: 5px; padding: 3px 8px; }
QPushButton { background: %11; border: 1px solid %12; border-radius: 6px; padding: 6px 12px; color: %2; }
QPushButton:hover { background: %6; border-color: %12; }
QPushButton:pressed { background: %13; }
QPushButton#icon { background: transparent; border: none; border-radius: 5px; padding: 0; }
QPushButton#icon:hover { background: %6; }
QPushButton#icon:checked { background: %10; color: %9; }
QPushButton#primary { color: #ffffff; background: %9; border: 1px solid %9; border-radius: 6px; padding: 6px 14px; font-weight: 600; }
QPushButton#primary:hover { background: %14; border-color: %14; }
QPushButton#primary:pressed { background: %15; border-color: %15; }
QPushButton#dangerSoft { background: %16; color: #f87171; border: 1px solid transparent; border-radius: 6px; padding: 7px 12px; font-weight: 500; }
QPushButton#dangerSoft:hover { background: rgba(239,68,68,0.28); color: #ffffff; }
QPushButton#navItem { background: transparent; border: none; border-radius: 6px; padding: 7px 12px; text-align: left; color: %7; font-size: 13px; }
QPushButton#navItem:hover { background: %6; color: %2; }
QPushButton#navItem:checked { background: %9; color: #ffffff; font-weight: 600; }
QPushButton#tabChip { background: transparent; border: 1px solid transparent; border-radius: 5px; padding: 5px 10px; color: %7; font-size: 12px; }
QPushButton#tabChip:hover { background: %6; color: %2; }
QPushButton#tabChip:checked { background: %10; color: %9; border-color: %9; font-weight: 600; }
QDialogButtonBox QPushButton[shotPrimary] { padding: 4px 12px; border-radius: 6px; }
QDialogButtonBox QPushButton[shotPrimary="true"] { background: %9; border-color: %9; color: #ffffff; font-weight: 600; }
QDialogButtonBox QPushButton[shotPrimary="true"]:hover { background: %14; border-color: %14; }
QPushButton:disabled, QPushButton#primary:disabled { color: %8; background: transparent; border-color: %4; }
QMenu { color: %2; background: %5; border: 1px solid %12; padding: 4px; border-radius: 8px; }
QMenu::item { padding: 6px 22px 6px 10px; border-radius: 5px; font-size: 12px; }
QMenu::item:selected { background: %9; color: #ffffff; }
QMenu::item:disabled { color: %8; }
QMenu::separator { background: %4; height: 1px; margin: 4px 6px; }
QLineEdit, QPlainTextEdit, QTextBrowser#qrBody, QComboBox, QSpinBox, QDoubleSpinBox, QKeySequenceEdit {
    background: %17; color: %2; border: 1px solid %12; border-radius: 6px; padding: 5px 8px;
}
QLineEdit:focus, QPlainTextEdit:focus, QTextBrowser#qrBody:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QKeySequenceEdit:focus {
    border-color: %9;
}
QComboBox { padding-right: 22px; }
QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: center right; width: 20px; border: none; background: transparent; }
QComboBox::down-arrow { image: url(:/chevron-down.svg); width: 11px; height: 7px; }
QComboBox::down-arrow:on { image: url(:/chevron-up.svg); }
QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
    subcontrol-origin: padding; width: 18px; border: none; background: transparent;
}
QSpinBox::up-button, QDoubleSpinBox::up-button { subcontrol-position: top right; }
QSpinBox::down-button, QDoubleSpinBox::down-button { subcontrol-position: bottom right; }
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { image: url(:/chevron-up.svg); width: 9px; height: 5px; }
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { image: url(:/chevron-down.svg); width: 9px; height: 5px; }
QCheckBox { spacing: 8px; color: %2; }
QCheckBox::indicator { width: 15px; height: 15px; border-radius: 4px; border: 1px solid %12; background: %17; }
QCheckBox::indicator:hover { border-color: %9; }
QCheckBox::indicator:checked { background: %9; border-color: %9; image: url(:/tick.svg); }
QCheckBox::indicator:disabled { opacity: 0.45; }
QSlider::groove:horizontal { height: 4px; background: %12; border-radius: 2px; }
QSlider::sub-page:horizontal { background: %9; border-radius: 2px; }
QSlider::handle:horizontal { width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; background: #ffffff; border: 1px solid %9; }
QToolTip { background: #1e2127; color: #eef2f6; border: 1px solid rgba(255,255,255,28); border-radius: 5px; padding: 4px 8px; font-size: 12px; }
QScrollArea { border: none; background: transparent; }
QScrollArea > QWidget > QWidget { background: transparent; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 2px; }
QScrollBar::handle:vertical { background: %12; min-height: 28px; border-radius: 4px; }
QScrollBar::handle:vertical:hover { background: %8; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 2px; }
QScrollBar::handle:horizontal { background: %12; min-width: 28px; border-radius: 4px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
)" )
                            .arg ( g_tokens.windowBg.name () )
                            .arg ( g_tokens.textPrimary.name () )
                            .arg ( g_tokens.sidebarBg.name () )
                            .arg ( g_tokens.border.name ( QColor::HexArgb ) )
                            .arg ( g_tokens.cardBg.name () )
                            .arg ( g_tokens.hoverBg.name () )
                            .arg ( g_tokens.textSecondary.name () )
                            .arg ( g_tokens.textMuted.name () )
                            .arg ( g_tokens.accent.name () )
                            .arg ( g_tokens.accentSoft.name ( QColor::HexArgb ) )
                            .arg ( g_tokens.surfaceBg.name () )
                            .arg ( g_tokens.borderStrong.name ( QColor::HexArgb ) )
                            .arg ( g_tokens.pressedBg.name () )
                            .arg ( g_tokens.accentHover.name () )
                            .arg ( g_tokens.accentPressed.name () )
                            .arg ( g_tokens.dangerSoft.name ( QColor::HexArgb ) )
                            .arg ( g_tokens.inputBg.name () );

    qApp->setStyleSheet ( css + floatingBarStyle ( dark ) );
}
} // namespace Theme
