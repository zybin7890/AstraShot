// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "theme.h"

#include "icons.h"
#include "profile.h"
#include "ui.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QMessageBox>
#include <cmath>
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
        action->setMinimumSize ( 84, 34 );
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

// Preserve the selected hue. Foregrounds on pale / deep surfaces and
// solid fills behind white labels need different lightness.
double luminance ( const QColor& c )
{
    const auto linear = [] ( double v )
    {
        return v <= .04045 ? v / 12.92 : std::pow ( ( v + .055 ) / 1.055, 2.4 );
    };
    return .2126 * linear ( c.redF () ) + .7152 * linear ( c.greenF () ) + .0722 * linear ( c.blueF () );
}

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
    return parseColorSetting ( custom, QColor ( "#1d61dc" ) );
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
    return level == 0 ? 16 : level == 2 ? 20 : 18;
}

const PaletteTokens& tokens ()
{
    return g_tokens;
}

QString floatingBarStyle ( bool dark )
{
    const auto& p = tokens ();
    return QString ( R"(
QWidget#strip, QWidget#cropModes { background:%1; border:1px solid %2; border-radius:10px; }
QWidget#strip QPushButton { background:transparent; border:1px solid transparent; border-radius:6px; color:%3; padding:0; }
QWidget#strip QPushButton:hover { background:%4; }
QWidget#strip QPushButton:checked { background:%5; color:%6; }
QWidget#strip QPushButton:pressed { background:%7; }
QWidget#strip QPushButton:focus { border-color:%6; }
QWidget#cropModes QPushButton { background:transparent; border:none; border-radius:6px; padding:0; color:%3; font-size:12px; }
QWidget#cropModes QPushButton:hover { background:%4; }
QWidget#cropModes QPushButton:checked { background:%5; color:%6; font-weight:600; }
QWidget#cropModes QPushButton#finishCrop:enabled { background:%8; color:white; }
QWidget#cropModes QPushButton#finishCrop:hover { background:%9; }
QWidget#cropModes QPushButton#subtractCrop:checked { background:%12; color:%13; }
QWidget#cropModes QPushButton:disabled { color:%14; background:transparent; }
QWidget#strip QPushButton[hudText="true"] { padding:0 8px; }
QWidget#strip QPushButton#primary { background:%8; color:white; }
QWidget#strip QPushButton#primary:hover { background:%9; }
QWidget#strip QPushButton#primary:pressed { background:%10; }
QWidget#strip QPushButton#primary:disabled { color:%14; background:%4; border-color:transparent; }
QWidget#strip QLabel { color:%3; background:transparent; font-size:12px; }
QWidget#strip QSpinBox, QWidget#strip QComboBox { background:%11; color:%3; border:1px solid %2; border-radius:5px; padding:2px 6px; font-size:12px; }
QWidget#strip QSpinBox { padding:1px; }
QWidget#strip QSpinBox:focus, QWidget#strip QComboBox:focus { border-color:%6; }
QWidget#strip QSlider::groove:horizontal { height:4px; background:%2; border-radius:2px; }
QWidget#strip QSlider::sub-page:horizontal { background:%8; border-radius:2px; }
QWidget#strip QSlider::handle:horizontal { width:12px; height:12px; margin:-4px 0; border-radius:6px; background:white; border:1px solid %8; }
)" )
        .arg ( p.toolbarBg.name ( QColor::HexArgb ), p.borderStrong.name ( QColor::HexArgb ),
               p.textPrimary.name (), p.hoverBg.name (), p.accentSoft.name ( QColor::HexArgb ), p.accentInk.name (),
               p.pressedBg.name (), p.accent.name (), p.accentHover.name () )
        .arg ( p.accentPressed.name (), dark ? p.inputBg.name () : p.surfaceBg.name (),
               p.dangerSoft.name ( QColor::HexArgb ), p.danger.name (), p.textMuted.name () );
}

void apply ()
{
    Icons::clearCache ();
    const bool dark = isDark ();
    auto accent = accentColor ();
    while ( luminance ( accent ) > .182 )
        accent = accent.darker ( 105 );
    g_tokens.dark          = dark;
    g_tokens.accent        = accent;
    g_tokens.accentHover   = accent.darker ( 109 );
    g_tokens.accentPressed = accent.darker ( 123 );
    g_tokens.accentSoft    = QColor ( accent.red (), accent.green (), accent.blue (), dark ? 64 : 24 );
    g_tokens.accentInk     = accent;
    // Account for the light blue selected row behind foreground icons and text.
    while ( !dark && luminance ( g_tokens.accentInk ) > .119 )
        g_tokens.accentInk = g_tokens.accentInk.darker ( 105 );
    if ( dark )
    {
        const auto mix = [] ( int c ) { return qRound ( .46 * c + .54 * 255 ); };
        g_tokens.accentInk = QColor ( mix ( accent.red () ), mix ( accent.green () ), mix ( accent.blue () ) );
    }
    g_tokens.danger        = QColor ( dark ? "#ff9994" : "#b42327" );
    g_tokens.dangerSoft    = QColor ( 220, 38, 51, dark ? 35 : 20 );
    g_tokens.success       = QColor ( dark ? "#7de4b5" : "#087452" );
    g_tokens.warning       = QColor ( dark ? "#ffd283" : "#8a4b0b" );

    if ( dark )
    {
        g_tokens.windowBg      = QColor ( "#191a1e" );
        g_tokens.sidebarBg     = QColor ( "#15161a" );
        g_tokens.cardBg        = QColor ( "#222429" );
        g_tokens.surfaceBg     = QColor ( "#292b31" );
        g_tokens.toolbarBg     = QColor ( 32, 34, 40, 252 );
        g_tokens.inputBg       = QColor ( "#2d3037" );
        g_tokens.hoverBg       = QColor ( "#333740" );
        g_tokens.pressedBg     = QColor ( "#3b404a" );
        g_tokens.border        = QColor ( 255, 255, 255, 21 );
        g_tokens.borderStrong  = QColor ( 255, 255, 255, 39 );
        g_tokens.textPrimary   = QColor ( "#f3f4f7" );
        g_tokens.textSecondary = QColor ( "#c4c9d3" );
        g_tokens.textMuted     = QColor ( "#a5adbb" );
    }
    else
    {
        g_tokens.windowBg      = QColor ( "#f6f7f9" );
        g_tokens.sidebarBg     = QColor ( "#eff1f5" );
        g_tokens.cardBg        = QColor ( "#ffffff" );
        g_tokens.surfaceBg     = QColor ( "#f5f6f9" );
        g_tokens.toolbarBg     = QColor ( 255, 255, 255, 253 );
        g_tokens.inputBg       = QColor ( "#ffffff" );
        g_tokens.hoverBg       = QColor ( "#edf0f5" );
        g_tokens.pressedBg     = QColor ( "#e1e5ed" );
        g_tokens.border        = QColor ( "#e0e4eb" );
        g_tokens.borderStrong  = QColor ( "#d2d7e0" );
        g_tokens.textPrimary   = QColor ( "#191e28" );
        g_tokens.textSecondary = QColor ( "#424b5d" );
        g_tokens.textMuted     = QColor ( "#5c6779" );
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
    pal.setColor ( QPalette::Link, g_tokens.accentInk );
    qApp->setPalette ( pal );

    const QString css = QString ( R"(
QWidget#home, QDialog, QWidget#settingsRoot { background:%1; color:%2; }
QWidget#home QPushButton[quick="true"] { text-align:left; padding:0 0 0 11px; font-size:13px; font-weight:600; border-radius:9px; }
QWidget#home QLabel#binding { color:%7; background:%11; border-radius:5px; padding:3px 5px; font-size:12px; }
QWidget#home QPushButton#primary QLabel#binding { color:white; background:rgba(255,255,255,34); }
QWidget#home QPushButton#historyLink { border:1px solid transparent; background:transparent; color:%18; padding:4px 8px; }
QWidget#home QPushButton#historyLink:hover { background:%10; }
QWidget#home QPushButton#historyLink:focus { border-color:%18; }
QLabel#shotCount { border-radius:5px; background:%6; color:%7; padding:2px 7px; font-size:12px; }
QWidget#inlineRename { background:%5; border:1px solid %18; border-radius:7px; }
QWidget#inlineRename QLineEdit { background:transparent; border:none; color:%2; padding:2px 6px; font-size:13px; }
QWidget#settingsSidebar { background:%3; border-right:1px solid %4; }
QFrame#settingsCard, QFrame#card, QWidget#historyList { background:%5; border:1px solid %4; border-radius:10px; }
QFrame#settingsDivider { background:%4; max-height:1px; min-height:1px; border:none; }
QFrame#historyRow { background:transparent; border:none; border-radius:7px; }
QFrame#historyRow:hover { background:%11; }
QLabel { background:transparent; color:%2; }
QLabel#title, QLabel#pageTitle { font-weight:600; font-size:20px; color:%2; }
QLabel#section { font-weight:600; font-size:14px; color:%2; }
QLabel#muted { font-size:12px; color:%7; }
QLabel#hint { font-size:12px; color:%8; }
QLabel#binding { font-size:12px; color:%8; }
QLabel#badge, QLabel#stateReady, QLabel#stateMissing { font-size:12px; color:%18; background:%10; border-radius:6px; padding:4px 9px; }
QLabel#stateReady { background:rgba(15,158,103,24); color:%20; }
QLabel#stateMissing { background:%6; color:%7; }
QLabel#brand { font-size:16px; font-weight:600; }
QLabel#subheading { font-size:16px; font-weight:600; }
QLabel#qrPreview { background:%10; border-radius:10px; }
QLabel#qrThumbnail { background:white; border:1px solid %4; border-radius:9px; }
QLabel#recordSymbol { background:%16; border-radius:11px; }
QFrame#recordIntro { background:%5; border:1px solid %4; border-radius:10px; }
QPushButton#recordOpen { color:%18; background:transparent; padding:6px 8px; border-color:transparent; }
QPushButton#recordOpen:hover { background:%10; }
QPushButton#recordOpen:focus { border-color:%18; }
QPushButton#copyTranslation { padding:5px 10px; border-color:transparent; color:%18; background:%10; }
QPushButton#copyTranslation:hover { background:%6; }
QPushButton#copyTranslation:focus { border-color:%18; }
QPushButton#copyTranslation:disabled { color:%8; background:transparent; }
QWidget#picker, QWidget#formulaPicker { background:%6; border:1px solid %4; border-radius:9px; }
QWidget#picker QPushButton, QWidget#formulaPicker QPushButton { background:transparent; color:%7; padding:5px 13px; border:1px solid transparent; border-radius:6px; }
QWidget#picker QPushButton:hover, QWidget#formulaPicker QPushButton:hover { color:%2; background:%11; }
QWidget#picker QPushButton:checked, QWidget#formulaPicker QPushButton:checked { background:%5; color:%18; font-weight:600; }
QWidget#picker QPushButton:focus, QWidget#formulaPicker QPushButton:focus { border-color:%18; }
QPushButton#qrVisit { background:%9; border-color:%9; color:white; font-weight:600; }
QPushButton#qrVisit:hover { background:%14; border-color:%14; }
QPushButton#qrVisit:pressed { background:%15; border-color:%15; }
QPushButton#qrVisit:focus { border-color:%2; }
QPushButton#qrJump, QPushButton#qrResult { background:%5; border:1px solid %12; border-radius:7px; padding:6px 11px; font-size:12px; font-weight:600; }
QPushButton#qrResult:hover { background:%6; }
QPushButton#qrJump { background:%9; border-color:%9; color:white; }
QPushButton#qrJump:hover { background:%14; }
QPushButton#qrJump:pressed { background:%15; }
QPushButton#qrResult:pressed { background:%13; }
QPushButton { background:%5; border:1px solid %12; border-radius:7px; padding:6px 12px; color:%2; }
QPushButton:hover { background:%6; }
QPushButton:pressed { background:%13; }
QPushButton#icon, QPushButton#historyThumb { background:transparent; border:1px solid transparent; border-radius:6px; padding:0; }
QPushButton#historyThumb { background:%11; }
QPushButton#icon:hover, QPushButton#historyThumb:hover { background:%6; }
QPushButton#icon:checked { background:%10; color:%18; }
QPushButton#icon:pressed { background:%13; }
QPushButton#icon:disabled { background:transparent; border-color:transparent; }
QPushButton#primary, QDialogButtonBox QPushButton[shotPrimary="true"] { color:white; background:%9; border-color:%9; padding:6px 14px; font-weight:600; }
QPushButton#primary:hover, QDialogButtonBox QPushButton[shotPrimary="true"]:hover { background:%14; border-color:%14; }
QPushButton#primary:pressed, QDialogButtonBox QPushButton[shotPrimary="true"]:pressed { background:%15; border-color:%15; }
QPushButton#dangerSoft { background:transparent; color:%19; border-color:transparent; }
QPushButton#dangerSoft:hover { background:%16; }
QPushButton#dangerSoft:pressed { background:rgba(220,38,51,48); }
QPushButton#navItem { background:transparent; border:1px solid transparent; border-radius:7px; padding:6px 13px; text-align:left; color:%7; font-size:14px; }
QPushButton#navItem:hover { background:%5; color:%2; }
QPushButton#navItem:checked { background:%10; color:%18; font-weight:600; }
QPushButton#tabChip { background:transparent; border:1px solid transparent; border-radius:6px; padding:6px 8px; color:%7; font-size:12px; }
QPushButton#tabChip:hover { background:%6; color:%2; }
QPushButton#tabChip:checked { background:%10; color:%18; font-weight:600; }
QPushButton#shortcutConflict { font-size:12px; color:%21; background:rgba(221,151,35,28); border-color:transparent; padding:4px 8px; }
QPushButton#shortcutConflict:hover { background:rgba(221,151,35,46); }
QDialogButtonBox QPushButton[shotPrimary] { padding:5px 12px; }
QPushButton:focus, QPushButton#icon:focus, QPushButton#navItem:focus, QPushButton#historyThumb:focus, QPushButton#tabChip:focus, QPushButton#dangerSoft:focus { border-color:%18; }
QPushButton#primary:focus, QDialogButtonBox QPushButton[shotPrimary="true"]:focus { border-color:%2; }
QPushButton:disabled, QPushButton#primary:disabled, QPushButton#dangerSoft:disabled { color:%8; background:%11; border-color:%4; }
QMenu { color:%2; background:%5; border:1px solid %12; padding:5px; border-radius:9px; }
QMenu::item { padding:7px 24px 7px 11px; border-radius:5px; font-size:13px; }
QMenu::item:selected { background:%10; color:%2; }
QMenu::item:disabled { color:%8; }
QMenu::separator { background:%4; height:1px; margin:4px 6px; }
QLineEdit, QPlainTextEdit, QTextBrowser#qrBody, QComboBox, QSpinBox, QDoubleSpinBox, QKeySequenceEdit {
    background: %17; color: %2; border: 1px solid %12; border-radius: 7px; padding: 6px 9px;
}
QLineEdit:focus, QPlainTextEdit:focus, QTextBrowser#qrBody:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QKeySequenceEdit:focus {
    border-color: %18;
}
QTextBrowser#qrBody { font-size:14px; background:%5; padding:10px; border-color:%4; border-radius:9px; }
QTextBrowser#qrBody:focus { border-color:%18; }
QComboBox { padding-right: 24px; }
QComboBox:hover, QSpinBox:hover, QDoubleSpinBox:hover { border-color:%18; }
QComboBox:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QLineEdit:disabled { color:%8; background:%11; border-color:%4; }
QComboBox QAbstractItemView { background:%5; color:%2; border:1px solid %12; selection-background-color:%9; selection-color:white; padding:4px; }
QComboBox QAbstractItemView::item { min-height:26px; padding:0 5px; }
QRadioButton { color:%2; spacing:8px; }
QRadioButton::indicator { width:14px; height:14px; border-radius:8px; background:%17; border:1px solid %8; }
QRadioButton::indicator:checked { border:5px solid %9; width:6px; height:6px; background:white; }
QRadioButton::indicator:focus { border-color:%18; }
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
QCheckBox::indicator:hover { border-color: %18; }
QCheckBox::indicator:checked { background: %9; border-color: %9; image: url(:/tick.svg); }
QCheckBox:focus { color:%18; }
QCheckBox::indicator:disabled { border-color:%4; background:%6; }
QCheckBox::indicator:disabled:checked { background:%8; }
QCheckBox:disabled { color:%8; }
QSlider::groove:horizontal { height: 4px; background: %12; border-radius: 2px; }
QSlider::sub-page:horizontal { background: %9; border-radius: 2px; }
QSlider::handle:horizontal { width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; background: #ffffff; border: 1px solid %9; }
QToolTip { background:%5; color:%2; border:1px solid %12; border-radius:6px; padding: 4px 8px; font-size: 12px; }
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
                            .arg ( g_tokens.inputBg.name () )
                            .arg ( g_tokens.accentInk.name () )
                            .arg ( g_tokens.danger.name () )
                            .arg ( g_tokens.success.name () )
                            .arg ( g_tokens.warning.name () );

    qApp->setStyleSheet ( css + floatingBarStyle ( dark ) );
}
} // namespace Theme
