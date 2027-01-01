// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "settings_center.h"

#include "capture.h"
#include "hotkeys.h"
#include "icons.h"
#include "key_capture_edit.h"
#include "profile.h"
#include "saveoptions.h"
#include "shortcut_registry.h"
#include "theme.h"
#include "ui.h"

#include <QApplication>
#include <iterator>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariantAnimation>

namespace
{
// Commit the new page immediately. Only the departing image fades, so focus,
// scrolling and clicks continue to belong to the live controls underneath.
class PageFade final : public QWidget
{
public:
    PageFade ( QStackedWidget* pages, QButtonGroup* tabs )
        : QWidget ( pages )
    {
        hide ();
        setAttribute ( Qt::WA_TransparentForMouseEvents );
        pages->installEventFilter ( this );
        timer.setTimerType ( Qt::PreciseTimer );
        connect (
            &timer,
            &QTimer::timeout,
            this,
            [ this ]
            {
                const qreal t = elapsed.elapsed () / 154.;
                if ( t >= 1. )
                    hide ();
                else
                {
                    opacity = ( 1. - t ) * ( 1. - t );
                    update ();
                }
            }
        );
        connect ( pages, &QStackedWidget::currentChanged, this, &QWidget::hide );
        connect (
            tabs,
            &QButtonGroup::idClicked,
            this,
            [ this, pages ] ( int index )
            {
                if ( index == pages->currentIndex () )
                    return;
                const int interval = transitionInterval ( pages );
                // A shortcut list may be taller than its viewport. Never rasterise
                // more than the visible area, including on high-DPI displays.
                QRect area = pages->rect ();
                for ( auto* p = pages->parentWidget (); p; p = p->parentWidget () )
                {
                    area &= QRect ( pages->mapFrom ( p, QPoint () ), p->size () );
                    if ( p->isWindow () )
                        break;
                }
                // A second click captures the current composite before currentChanged
                // hides the old overlay. No stale previous page can flash back.
                QPixmap previous = interval && !area.isEmpty () ? pages->grab ( area ) : QPixmap ();
                pages->setCurrentIndex ( index );
                if ( previous.isNull () )
                    return;
                frame   = std::move ( previous );
                opacity = 1.;
                setGeometry ( area );
                raise ();
                show ();
                elapsed.start ();
                timer.start ( interval );
            }
        );
    }

protected:
    bool eventFilter ( QObject*, QEvent* event ) override
    {
        if ( event->type () == QEvent::Resize || event->type () == QEvent::StyleChange
             || event->type () == QEvent::Hide )
            hide ();
        return false;
    }

    void hideEvent ( QHideEvent* ) override
    {
        timer.stop ();
        frame = {};
    }

    void paintEvent ( QPaintEvent* ) override
    {
        QPainter painter ( this );
        painter.setOpacity ( opacity );
        painter.drawPixmap ( 0, 0, frame );
    }

private:
    QTimer        timer;
    QElapsedTimer elapsed;
    QPixmap       frame;
    qreal         opacity = 1.;
};

// QCheckBox retains native keyboard toggling, accessibility and signals.
// Paint only the switch here. Its descriptive text lives on the same row.
class SettingSwitch final : public QCheckBox
{
public:
    explicit SettingSwitch ( const QString& text )
        : QCheckBox ( text )
    {
        setAccessibleName ( text );
        setFixedSize ( 46, 28 );
        setCursor ( Qt::PointingHandCursor );
        slide.setDuration ( 146 );
        slide.setEasingCurve ( QEasingCurve::OutCubic );
        connect ( &slide, &QVariantAnimation::valueChanged, this, [ this ] ( const QVariant& value )
        {
            position = value.toReal ();
            update ();
        } );
        connect ( this, &QCheckBox::toggled, this, [ this ] ( bool on )
        {
            slide.stop ();
            if ( !transitionInterval ( this ) )
            {
                position = on;
                update ();
                return;
            }
            slide.setStartValue ( position );
            slide.setEndValue ( qreal ( on ) );
            slide.start ();
        } );
    }

protected:
    // The caption is outside the painted switch but remains part of its click target.
    bool eventFilter ( QObject* watched, QEvent* event ) override
    {
        if ( isEnabled () && ( event->type () == QEvent::MouseButtonPress
                              || event->type () == QEvent::MouseButtonRelease ) )
        {
            auto* caption = qobject_cast<QLabel*> ( watched );
            auto* mouse   = static_cast<QMouseEvent*> ( event );
            if ( caption && caption->buddy () == this && mouse->button () == Qt::LeftButton )
            {
                const bool pressed = event->type () == QEvent::MouseButtonPress;
                const bool toggle  = !pressed && isDown () && caption->rect ().contains ( mouse->pos () );
                setDown ( pressed );
                if ( toggle )
                    click ();
                return true;
            }
        }
        return QCheckBox::eventFilter ( watched, event );
    }

    bool hitButton ( const QPoint& pt ) const override
    {
        return rect ().contains ( pt );
    }

    void paintEvent ( QPaintEvent* ) override
    {
        const auto& theme = Theme::tokens ();
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setOpacity ( isEnabled () ? 1. : .55 );
        if ( hasFocus () && window ()->testAttribute ( Qt::WA_KeyboardFocusChange ) )
        {
            p.setPen ( QPen ( theme.accentInk, 1.5 ) );
            p.drawRoundedRect ( QRectF ( 1, 1, 44, 26 ), 13, 13 );
        }
        const auto accent = isDown () ? theme.accentPressed : underMouse () ? theme.accentHover : theme.accent;
        const auto idle = theme.dark ? QColor ( "#646c7a" ) : QColor ( "#818b9c" );
        const auto mix = [ this ] ( int a, int b ) { return qRound ( a + position * ( b - a ) ); };
        p.setPen ( Qt::NoPen );
        p.setBrush ( QColor ( mix ( idle.red (), accent.red () ), mix ( idle.green (), accent.green () ),
                              mix ( idle.blue (), accent.blue () ) ) );
        p.drawRoundedRect ( QRectF ( 4, 4, 38, 20 ), 10, 10 );
        p.setBrush ( Qt::white );
        const qreal width = isDown () ? 17. : 14.;
        p.drawRoundedRect ( QRectF ( 7. + position * ( 32. - width ), 7., width, 14. ), 7., 7. );
    }

private:
    QVariantAnimation slide;
    qreal position = 0.;
};

#ifdef Q_OS_WIN
bool toolExists ( const QString& relativePortable, const QString& fallbackExe )
{
    const QString root = QCoreApplication::applicationDirPath ();
    if ( QFileInfo::exists ( root + "/" + relativePortable ) )
        return true;
    return !fallbackExe.isEmpty () && !QStandardPaths::findExecutable ( fallbackExe ).isEmpty ();
}

#endif

QPushButton* colorSwatchButton ( const QColor& initial, std::function<void ( const QColor& )> onPicked )
{
    auto* btn = button ( {} );
    btn->setCursor ( Qt::PointingHandCursor );
    btn->setFixedHeight ( 33 );
    auto updateAppearance = [ btn ] ( const QColor& c )
    {
        QPixmap pm ( 48, 48 );
        pm.fill ( Qt::transparent );
        QPainter painter ( &pm );
        painter.setRenderHint ( QPainter::Antialiasing );
        painter.setPen ( QPen ( Theme::tokens ().borderStrong, 2 ) );
        painter.setBrush ( c );
        painter.drawRoundedRect ( QRect ( 1, 1, 46, 46 ), 12, 12 );
        painter.end ();
        btn->setIcon ( QIcon ( pm ) );
        btn->setIconSize ( { 16, 16 } );
        btn->setText ( "更改颜色" );
        btn->setToolTip ( c.name ( QColor::HexArgb ) );
    };
    updateAppearance ( initial );
    QObject::connect (
        btn,
        &QPushButton::clicked,
        btn,
        [ btn, current = initial, updateAppearance, onPicked = std::move ( onPicked ) ] () mutable
        {
            const QColor picked =
                QColorDialog::getColor ( current, btn->window (), "选择颜色", QColorDialog::ShowAlphaChannel );
            if ( picked.isValid () )
            {
                updateAppearance ( picked );
                current = picked;
                onPicked ( picked );
            }
        }
    );
    return btn;
}

QLabel* statusChip ( const QString& text, bool ready )
{
    return label ( text, ready ? "stateReady" : "stateMissing" );
}
} // namespace

SettingsCenter::SettingsCenter ( QWidget* parent, Page initial, GlobalKeys* keys )
    : QDialog ( parent )
    , desktopKeys ( keys )
{
    setWindowTitle ( "AstraShot 配置" );
    setObjectName ( "settingsRoot" );
    setWindowIcon ( Icons::render ( Logo ) );
    resize ( 936, 724 );
    setMinimumSize ( 760, 520 );
    buildUi ();
    showPage ( initial );
}

void SettingsCenter::buildUi ()
{
    auto* outer = new QHBoxLayout ( this );
    outer->setContentsMargins ( 0, 0, 0, 0 );
    outer->setSpacing ( 0 );

    auto* sidebar = new QWidget ( this );
    sidebar->setObjectName ( "settingsSidebar" );
    sidebar->setFixedWidth ( 194 );
    sidebar->setAttribute ( Qt::WA_StyledBackground );
    auto* navCol = new QVBoxLayout ( sidebar );
    navCol->setContentsMargins ( 12, 18, 12, 12 );
    navCol->setSpacing ( 3 );

    auto* brandRow = new QHBoxLayout;
    brandRow->setContentsMargins ( 8, 0, 6, 14 );
    brandRow->setSpacing ( 8 );
    auto* brandLogo = new QLabel ( sidebar );
    brandLogo->setPixmap ( Icons::pixmap ( Logo, { 30, 30 }, devicePixelRatioF () ) );
    brandRow->addWidget ( brandLogo );
    auto* brandText = label ( "AstraShot", "brand" );
    brandRow->addWidget ( brandText );
    brandRow->addStretch ();
    navCol->addLayout ( brandRow );

    struct NavItem
    {
        QString title;
        Icon    icon;
    };
    const QList<NavItem> items = {
        { "系统", SystemIcon },
        { "外观", Palette },
        { "截图", Focus },
        { "贴图", Pin },
        { "保存", Save },
        { "标注", Pen },
#ifdef Q_OS_WIN
        { "快捷键 / 动作", GlobalKeyIcon },
#else
        { "全局快捷键", GlobalKeyIcon },
#endif
        { "内置快捷键", KeyboardIcon },
        { "鼠标", MouseIcon },
        { "导入 / 关于", ImportExportIcon },
    };

    navButtons = new QButtonGroup ( sidebar );
    for ( int i = 0; i < items.size (); ++i )
    {
        if ( i == 2 || i == 6 || i == 9 )
            navCol->addSpacing ( 7 );
        auto* b = button ( items[ i ].title, sidebar );
        b->setAutoDefault ( false );
        b->setIcon ( Icons::render ( items[ i ].icon, Theme::tokens ().textSecondary ) );
        b->setObjectName ( "navItem" );
        b->setCheckable ( true );
        b->setIconSize ( { 19, 19 } );
        b->setFixedHeight ( 37 );
        b->setCursor ( Qt::PointingHandCursor );
        connect (
            b,
            &QPushButton::toggled,
            b,
            [ b, icon = items[ i ].icon ] ( bool selected )
            {
                b->setIcon ( Icons::render ( icon, selected ? Theme::tokens ().accentInk : Theme::tokens ().textSecondary ) );
            }
        );
        navCol->addWidget ( b );
        navButtons->addButton ( b, i );
    }

    navCol->addStretch ();

    auto* resetBtn = button ( "恢复所有默认设置", sidebar );
    resetBtn->setObjectName ( "dangerSoft" );
    resetBtn->setIcon ( Icons::render ( Undo, Theme::tokens ().danger ) );
    resetBtn->setIconSize ( { 16, 16 } );
    resetBtn->setAutoDefault ( false );
    connect (
        resetBtn,
        &QPushButton::clicked,
        this,
        [ this ]
        {
            if ( QMessageBox::question ( this, "恢复默认设置", "重置全部外观、标注预设、保存规则与快捷键？" )
                 == QMessageBox::Yes )
            {
                PixProfile::resetToDefaults ();
                ShortcutRegistry::resetAllGlobal ();
                ShortcutRegistry::resetAllLocal ();
                QSettings prefs;
                prefs.remove ( "ui" );
                prefs.setValue ( "resident", true );
#ifndef Q_OS_WIN
                prefs.remove ( "portalOptions" );
                desktopKeys->disconnectSession ();
#endif
                emit themeChanged ();
                emit hotkeysChanged ();
                emit resetAllRequested ();
                rebuildAllPages ();
            }
        }
    );
    navCol->addWidget ( resetBtn );

    pages = new QStackedWidget ( this );
    new PageFade ( pages, navButtons );
    outer->addWidget ( sidebar );
    outer->addWidget ( pages, 1 );

    rebuildAllPages ();
}

void SettingsCenter::rebuildAllPages ()
{
    if ( rebuilding )
        return;
    rebuilding        = true;
    const int current = qMax ( 0, pages->currentIndex () );
    while ( pages->count () > 0 )
    {
        auto* w = pages->widget ( 0 );
        pages->removeWidget ( w );
        w->deleteLater ();
    }
    globalIssueLabel = nullptr;
    closedPinsLabel  = nullptr;
    profileBadge     = nullptr;

    pages->addWidget ( buildSystemPage () );
    pages->addWidget ( buildAppearancePage () );
    pages->addWidget ( buildCapturePage () );
    pages->addWidget ( buildPinPage () );
    pages->addWidget ( buildSavePage () );
    pages->addWidget ( buildAnnotationPage () );
    pages->addWidget ( buildGlobalHotkeysPage () );
    pages->addWidget ( buildLocalHotkeysPage () );
    pages->addWidget ( buildMousePage () );
    pages->addWidget ( buildImportAboutPage () );

    pages->setCurrentIndex ( qBound ( 0, current, pages->count () - 1 ) );
    rebuilding = false;
}

void SettingsCenter::showPage ( Page page )
{
    const int idx = qBound ( 0, int ( page ), pages->count () - 1 );
    pages->setCurrentIndex ( idx );
    navButtons->button ( idx )->setChecked ( true );
}

void SettingsCenter::setGlobalIssue ( const QString& issue )
{
    if ( !globalIssueLabel )
        return;
    if ( issue.isEmpty () )
    {
        globalIssueLabel->setText ( "全局快捷键状态正常" );
        globalIssueLabel->setStyleSheet ( QString ( "font-size:12px;color:%1;" ).arg ( Theme::tokens ().success.name () ) );
    }
    else
    {
        globalIssueLabel->setText ( issue );
        globalIssueLabel->setStyleSheet ( QString ( "font-size:12px;color:%1;" ).arg ( Theme::tokens ().danger.name () ) );
    }
}

void SettingsCenter::setTrayAvailable ( bool available )
{
    trayAvailable = available;
    if ( auto* toggle = pages->widget ( SystemPage )->findChild<QCheckBox*> ( "trayResident" ) )
        toggle->setEnabled ( available );
}

void SettingsCenter::setClosedPinCount ( int count )
{
    if ( closedPinsLabel )
        closedPinsLabel->setText ( QString ( "当前已保存 %1 条关闭记录" ).arg ( count ) );
}

void SettingsCenter::setRunAtStartupState ( bool enabled )
{
    QSettings ().setValue ( "system/runAtStartup", enabled );
}

QWidget* SettingsCenter::wrapPage ( const QString& title, QWidget* content )
{
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable ( true );
    scroll->setFrameShape ( QFrame::NoFrame );

    auto* host = new QWidget;
    auto* col  = new QVBoxLayout ( host );
    col->setContentsMargins ( 26, 20, 26, 24 );
    col->setSpacing ( 14 );
    col->addWidget ( label ( title, "pageTitle" ) );
    col->addWidget ( content );
    col->addStretch ();

    scroll->setWidget ( host );
    return scroll;
}

QWidget* SettingsCenter::makeCard ( QWidget* parent )
{
    auto* card = new QFrame ( parent );
    card->setObjectName ( "settingsCard" );
    auto* layout = new QVBoxLayout ( card );
    layout->setContentsMargins ( 18, 5, 18, 5 );
    layout->setSpacing ( 0 );
    return card;
}

void SettingsCenter::addDivider ( QVBoxLayout* layout )
{
    auto* line = new QFrame;
    line->setObjectName ( "settingsDivider" );
    layout->addWidget ( line );
}

QWidget* SettingsCenter::makeRow ( const QString& title, QWidget* control, const QString& subtitle )
{
    auto* row = new QWidget;
    auto* h   = new QHBoxLayout ( row );
    h->setContentsMargins ( 0, 9, 0, 9 );
    h->setSpacing ( 16 );

    auto* textCol = new QVBoxLayout;
    textCol->setContentsMargins ( 0, 0, 0, 0 );
    textCol->setSpacing ( 2 );
    auto* toggle = qobject_cast<QCheckBox*> ( control );
    auto* t = label ( toggle ? toggle->text () : title );
    t->setWordWrap ( true );
    if ( toggle )
    {
        toggle->setAccessibleDescription ( subtitle );
        toggle->setToolTip ( title );
        t->setBuddy ( toggle );
        t->setCursor ( Qt::PointingHandCursor );
        t->installEventFilter ( toggle );
    }
    textCol->addWidget ( t );
    if ( !subtitle.isEmpty () )
    {
        auto* s = new QLabel ( subtitle );
        s->setObjectName ( "hint" );
        s->setWordWrap ( true );
        textCol->addWidget ( s );
    }
    h->addLayout ( textCol, 1 );
    if ( control )
    {
        if ( !toggle )
        {
            if ( control->accessibleName ().isEmpty () )
                control->setAccessibleName ( title );
            if ( auto* field = control->findChild<QLineEdit*> () )
                field->setAccessibleName ( title );
            control->setMinimumWidth ( qobject_cast<QComboBox*> ( control ) ? 208 : 144 );
        }
        h->addWidget ( control, 0, Qt::AlignRight | Qt::AlignVCenter );
    }
    return row;
}

QWidget* SettingsCenter::buildSystemPage ()
{
    QSettings prefs;
    auto*     wrap = new QWidget;
    auto*     col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* card = makeCard ();
    auto* lay  = qobject_cast<QVBoxLayout*> ( card->layout () );

    auto* resident = new SettingSwitch ( "静默驻留系统托盘" );
    resident->setObjectName ( "trayResident" );
    resident->setChecked ( prefs.value ( "resident", true ).toBool () );
    resident->setEnabled ( trayAvailable );
    connect (
        resident,
        &QCheckBox::toggled,
        this,
        [ this ] ( bool on )
        {
            QSettings ().setValue ( "resident", on );
        }
    );
#ifdef Q_OS_WIN
    lay->addWidget ( makeRow ( "常驻方式", resident, "启动时不弹出主窗口，通过 Ctrl+1 或单击托盘快速操作" ) );
    addDivider ( lay );

    auto* autostart = new SettingSwitch ( "开机自动启动（当前用户）" );
    autostart->setChecked ( prefs.value ( "system/runAtStartup", false ).toBool () );
    connect (
        autostart,
        &QCheckBox::toggled,
        this,
        [ this ] ( bool on )
        {
            QSettings ().setValue ( "system/runAtStartup", on );
            emit runAtStartupToggled ( on );
        }
    );
    lay->addWidget ( makeRow ( "开机启动", autostart ) );
    addDivider ( lay );

    auto* gamePause = new SettingSwitch ( "全屏游戏中自动暂停全局快捷键" );
    gamePause->setChecked ( prefs
            .value (
                "keys/pauseDuringGames",
                PixProfile::value ( "Shortcuts/Actions.disableOnGameFullScreen", true ).toBool ()
            )
            .toBool () );
    connect (
        gamePause,
        &QCheckBox::toggled,
        this,
        [ this ] ( bool on )
        {
            QSettings ().setValue ( "keys/pauseDuringGames", on );
            PixProfile::setValue ( "Shortcuts/Actions.disableOnGameFullScreen", on );
            emit hotkeysChanged ();
        }
    );
    lay->addWidget ( makeRow ( "游戏防误触", gamePause, "仅检测独占全屏游戏，不影响普通最大化窗口" ) );
    addDivider ( lay );

    auto* hwAccel = new SettingSwitch ( "硬件加速捕获窗口" );
    hwAccel->setChecked ( PixProfile::value ( "EnableHardwareAcceleration", true ).toBool () );
    connect (
        hwAccel,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "EnableHardwareAcceleration", on );
        }
    );
    lay->addWidget ( makeRow ( "硬件加速", hwAccel, "实时窗口贴图优先使用 Windows 图形捕获" ) );
#else
    lay->addWidget ( makeRow ( "常驻方式", resident, "启动时隐藏主窗口，可从系统托盘或已连接的全局快捷键使用" ) );
#endif
    col->addWidget ( card );

    col->addWidget ( label ( "剪贴板与识别", "section" ) );
    auto* ocrCard = makeCard ();
    auto* ocrLay  = qobject_cast<QVBoxLayout*> ( ocrCard->layout () );

    auto* clipFmt = new QComboBox;
    clipFmt->addItem ( "复制为 PNG（无损透明）", 0 );
    clipFmt->addItem ( "仅复制位图", 1 );
    clipFmt->setCurrentIndex (
        qMax ( 0, clipFmt->findData ( PixProfile::value ( "System.Clipboard.CopyImageFileFormat", 0 ).toInt () ) )
    );
    connect (
        clipFmt,
        &QComboBox::currentIndexChanged,
        this,
        [ clipFmt ]
        {
            PixProfile::setValue ( "System.Clipboard.CopyImageFileFormat", clipFmt->currentData ().toInt () );
        }
    );
    ocrLay->addWidget ( makeRow ( "复制图像为文件", clipFmt ) );
    addDivider ( ocrLay );

    auto* lang = new QComboBox;
    lang->addItem ( "简体中文 + English", "chi_sim+eng" );
    lang->addItem ( "简体中文", "chi_sim" );
    lang->addItem ( "English", "eng" );
    lang->setCurrentIndex ( qMax ( 0, lang->findData ( prefs.value ( "language", "chi_sim+eng" ) ) ) );
    connect (
        lang,
        &QComboBox::currentIndexChanged,
        this,
        [ lang ]
        {
            QSettings ().setValue ( "language", lang->currentData ().toString () );
        }
    );
    ocrLay->addWidget ( makeRow ( "OCR 识别语言", lang ) );
    addDivider ( ocrLay );

    auto* punct = new QComboBox;
    punct->addItem ( "保留原始标点", 0 );
    punct->addItem ( "转为半角标点", 1 );
    punct->setCurrentIndex ( qMax (
        0,
        punct->findData ( PixProfile::value ( "System.Text Recognition.PunctuationProcessing", 1 ).toInt () )
    ) );
    connect (
        punct,
        &QComboBox::currentIndexChanged,
        this,
        [ punct ]
        {
            PixProfile::setValue ( "System.Text Recognition.PunctuationProcessing", punct->currentData ().toInt () );
        }
    );
    ocrLay->addWidget ( makeRow ( "文字识别标点", punct ) );
    addDivider ( ocrLay );

    auto* copyConfirm = new QComboBox;
    copyConfirm->addItem ( "始终直接复制", 0 );
    copyConfirm->addItem ( "复制贴图全文前确认", 4 );
    copyConfirm->setCurrentIndex ( qMax (
        0,
        copyConfirm->findData ( PixProfile::value ( "System.Text Recognition.CopyTextConfirmation", 4 ).toInt () )
    ) );
    connect (
        copyConfirm,
        &QComboBox::currentIndexChanged,
        this,
        [ copyConfirm ]
        {
            PixProfile::setValue (
                "System.Text Recognition.CopyTextConfirmation",
                copyConfirm->currentData ().toInt ()
            );
        }
    );
    ocrLay->addWidget ( makeRow ( "复制识别结果", copyConfirm ) );
    addDivider ( ocrLay );

    auto* fallbackLang = new SettingSwitch ( "识别到中文时自动翻译成英语" );
    fallbackLang->setChecked ( PixProfile::value ( "System.Translate.FallbackLanguage", true ).toBool () );
    connect (
        fallbackLang,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "System.Translate.FallbackLanguage", on );
        }
    );
    ocrLay->addWidget ( makeRow ( "离线翻译回退", fallbackLang ) );
    col->addWidget ( ocrCard );

    col->addWidget ( label ( "本地离线组件状态", "section" ) );
    auto* engCard = makeCard ();
    auto* engLay  = qobject_cast<QVBoxLayout*> ( engCard->layout () );
    auto* rowBox  = new QHBoxLayout;
    rowBox->setContentsMargins ( 0, 10, 0, 10 );
    rowBox->setSpacing ( 8 );
#ifdef Q_OS_WIN
    const bool hasTranslate =
        ( toolExists ( "Tools/Translate/node.exe", {} ) && toolExists ( "Tools/Translate/bridge.cjs", {} ) )
        || toolExists ( "Tools/Translate/translateLocally.exe", "translateLocally" );
    const bool hasOcr     = toolExists ( "Tools/OCR/tesseract.exe", "tesseract" );
    const bool hasFormula = toolExists ( "astrashot-formula.exe", {} );
    const bool hasFfmpeg  = toolExists ( "Tools/FFmpeg/ffmpeg.exe", "ffmpeg" );
#else
    const bool hasTranslate = !QStandardPaths::findExecutable ( "translateLocally" ).isEmpty ();
    const bool hasOcr       = !QStandardPaths::findExecutable ( "tesseract" ).isEmpty ();
    const bool hasFormula   = QFileInfo ( "/usr/lib/astrashot/astrashot-formula" ).isExecutable ();
    const bool hasFfmpeg    = !QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty ();
#endif
    rowBox->addWidget ( statusChip ( hasOcr ? "OCR 引擎就绪" : "OCR 未安装", hasOcr ) );
    rowBox->addWidget ( statusChip ( hasTranslate ? "离线翻译就绪" : "翻译未安装", hasTranslate ) );
    rowBox->addWidget ( statusChip ( hasFormula ? "LaTeX 公式就绪" : "公式未安装", hasFormula ) );
    rowBox->addWidget ( statusChip ( hasFfmpeg ? "FFmpeg 录屏就绪" : "FFmpeg 未安装", hasFfmpeg ) );
    rowBox->addStretch ();
    rowBox->setContentsMargins ( 0, 8, 0, 8 );
    engLay->addLayout ( rowBox );
    col->addWidget ( engCard );

    return wrapPage ( "系统", wrap );
}

QWidget* SettingsCenter::buildAppearancePage ()
{
    auto* wrap = new QWidget;
    auto* col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* card = makeCard ();
    auto* lay  = qobject_cast<QVBoxLayout*> ( card->layout () );

    auto* mode = new QComboBox;
    mode->addItem ( "浅色模式", 0 );
    mode->addItem ( "深色模式", 1 );
    mode->addItem ( "跟随系统", 2 );
    mode->setCurrentIndex ( qMax ( 0, mode->findData ( PixProfile::value ( "Appearance.ThemeMode", 1 ).toInt () ) ) );
    connect (
        mode,
        &QComboBox::currentIndexChanged,
        this,
        [ this, mode ]
        {
            PixProfile::setValue ( "Appearance.ThemeMode", mode->currentData ().toInt () );
            emit themeChanged ();
            rebuildAllPages ();
        }
    );
    lay->addWidget ( makeRow ( "主题模式", mode ) );
    addDivider ( lay );

    auto*       fontBox     = new QComboBox;
    QStringList commonFonts = { "微软雅黑", "Microsoft YaHei UI", "Segoe UI", "Noto Sans CJK SC" };
    const auto  installed   = QFontDatabase::families ();
    for ( const auto& f : commonFonts )
    {
        if ( f == "微软雅黑" || installed.contains ( f ) )
            fontBox->addItem ( f, f );
    }
    const QString curFont = PixProfile::value ( "Appearance.ThemeFont#s.win", "微软雅黑" ).toString ();
    const int     fIdx    = fontBox->findData ( curFont );
    if ( fIdx >= 0 )
        fontBox->setCurrentIndex ( fIdx );
    connect (
        fontBox,
        &QComboBox::currentIndexChanged,
        this,
        [ this, fontBox ]
        {
            PixProfile::setValue ( "Appearance.ThemeFont#s.win", fontBox->currentData ().toString () );
            emit themeChanged ();
        }
    );
    lay->addWidget ( makeRow ( "主题字体", fontBox ) );
    addDivider ( lay );

    lay->addWidget ( makeRow (
        "主题强调色",
        colorSwatchButton (
            Theme::accentColor (),
            [ this ] ( const QColor& c )
            {
                QSettings ().setValue ( "ui/accentColor", c.name ( QColor::HexRgb ) );
                emit themeChanged ();
                rebuildAllPages ();
            }
        )
    ) );
    addDivider ( lay );

    lay->addWidget ( makeRow (
        "锁定贴图边框色",
        colorSwatchButton (
            Theme::lockBorderColor (),
            [] ( const QColor& c )
            {
                QSettings ().setValue ( "ui/lockBorderColor", c.name ( QColor::HexRgb ) );
            }
        )
    ) );
    addDivider ( lay );

    lay->addWidget ( makeRow (
        "未选区域遮罩颜色",
        colorSwatchButton (
            Theme::maskColor (),
            [] ( const QColor& c )
            {
                QSettings ().setValue ( "ui/maskColor", c.name ( QColor::HexArgb ) );
            }
        )
    ) );
    addDivider ( lay );

    lay->addWidget ( makeRow (
        "鼠标穿透提示色",
        colorSwatchButton (
            Theme::passThroughColor (),
            [] ( const QColor& c )
            {
                QSettings ().setValue ( "ui/passThroughColor", c.name ( QColor::HexRgb ) );
            }
        )
    ) );
    addDivider ( lay );

    auto* iconSz = new QComboBox;
    iconSz->addItem ( "小", 0 );
    iconSz->addItem ( "中（推荐）", 1 );
    iconSz->addItem ( "大", 2 );
    iconSz->setCurrentIndex ( qBound ( 0, QSettings ().value ( "ui/toolbarIconSize", 1 ).toInt (), 2 ) );
    connect (
        iconSz,
        &QComboBox::currentIndexChanged,
        this,
        [ this, iconSz ]
        {
            QSettings ().setValue ( "ui/toolbarIconSize", iconSz->currentData ().toInt () );
            emit themeChanged ();
        }
    );
    lay->addWidget ( makeRow ( "工具栏图标大小", iconSz ) );
    col->addWidget ( card );

    return wrapPage ( "外观", wrap );
}

QWidget* SettingsCenter::buildCapturePage ()
{
    QSettings prefs;
    auto*     wrap = new QWidget;
    auto*     col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* card = makeCard ();
    auto* lay  = qobject_cast<QVBoxLayout*> ( card->layout () );

#ifdef Q_OS_WIN
    auto* uiDetect = new QComboBox;
    uiDetect->addItem ( "检测 UI 元素（DWM + UIAutomation）", 0 );
    uiDetect->addItem ( "仅检测窗口边界", 1 );
    uiDetect->addItem ( "仅图像边缘轮廓", 2 );
    uiDetect->setCurrentIndex ( qBound ( 0, prefs.value ( "capture/detectMode", 0 ).toInt (), 2 ) );
    connect (
        uiDetect,
        &QComboBox::currentIndexChanged,
        this,
        [ uiDetect ]
        {
            QSettings ().setValue ( "capture/detectMode", uiDetect->currentData ().toInt () );
        }
    );
    lay->addWidget ( makeRow ( "智能元素检测", uiDetect, "支持滚轮扩缩父子层级，Tab 临时切换模式" ) );
    addDivider ( lay );

    auto* pad = new QSpinBox;
    pad->setRange ( -8, 24 );
    pad->setSuffix ( " px" );
    pad->setValue ( prefs.value ( "capture/elementPadding", 0 ).toInt () );
    connect (
        pad,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            QSettings ().setValue ( "capture/elementPadding", v );
        }
    );
    lay->addWidget ( makeRow ( "元素检测边距", pad ) );
    addDivider ( lay );

    auto* capMode = new QComboBox;
    capMode->addItem ( "兼容模式（GDI）", 0 );
    capMode->addItem ( "性能模式（预热极速）", 1 );
    capMode->addItem ( "自动选择", 2 );
    capMode->setCurrentIndex (
        qMax ( 0, capMode->findData ( PixProfile::value ( "Screenshot.Screenshot mode", 1 ).toInt () ) )
    );
    connect (
        capMode,
        &QComboBox::currentIndexChanged,
        this,
        [ capMode ]
        {
            PixProfile::setValue ( "Screenshot.Screenshot mode", capMode->currentData ().toInt () );
        }
    );
    lay->addWidget ( makeRow ( "截图捕获模式", capMode ) );
#else
    if ( Capture::usesPortal () )
    {
        auto* chooser = new SettingSwitch ( "截图前显示系统的屏幕和窗口选择器" );
        chooser->setObjectName ( "portalOptions" );
        chooser->setChecked ( prefs.value ( "portalOptions", false ).toBool () );
        connect ( chooser, &QCheckBox::toggled, this, [] ( bool enabled )
        {
            QSettings ().setValue ( "portalOptions", enabled );
        } );
        lay->addWidget ( makeRow ( "Wayland 截图", chooser, "由桌面授权截图。关闭后直接框选截图区域" ) );
    }
    else
        lay->addWidget ( makeRow ( "X11 截图", nullptr, "截取指针所在的屏幕，再框选区域" ) );
    addDivider ( lay );
    lay->addWidget ( makeRow ( "图像轮廓检测", nullptr, "滚轮切换层级，Tab 切换内外轮廓，按住 Shift 跳过吸附" ) );
#endif
    addDivider ( lay );

    auto* borderW = new QSpinBox;
    borderW->setRange ( 1, 12 );
    borderW->setSuffix ( " px" );
    borderW->setValue ( PixProfile::value ( "Appearance.Screenshot.SelectionBorderWidth", 3 ).toInt () );
    connect (
        borderW,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            PixProfile::setValue ( "Appearance.Screenshot.SelectionBorderWidth", v );
        }
    );
    lay->addWidget ( makeRow ( "选框线宽", borderW ) );
    addDivider ( lay );

    auto* showLens = new SettingSwitch ( "框选时显示像素放大镜" );
    showLens->setChecked ( prefs.value ( "lens", true ).toBool () );
    connect (
        showLens,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            QSettings ().setValue ( "lens", on );
        }
    );
    lay->addWidget ( makeRow ( "放大镜", showLens ) );
    addDivider ( lay );

    auto* mag = new QSpinBox;
    mag->setRange ( 2, 32 );
    mag->setSuffix ( " x" );
    mag->setValue ( PixProfile::value ( "Screenshot.MagnifierPower", 10 ).toInt () );
    connect (
        mag,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            PixProfile::setValue ( "Screenshot.MagnifierPower", v );
        }
    );
    lay->addWidget ( makeRow ( "放大镜倍率", mag ) );
    addDivider ( lay );

    auto* delay = new QSpinBox;
    delay->setRange ( 1, 30 );
    delay->setSuffix ( " 秒" );
    delay->setValue ( prefs.value ( "delay", 3 ).toInt () );
    connect (
        delay,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            QSettings ().setValue ( "delay", v );
        }
    );
    lay->addWidget ( makeRow ( "延时截图秒数", delay ) );
    addDivider ( lay );

    auto* roundOn = new SettingSwitch ( "默认启用圆角截图" );
    roundOn->setChecked ( PixProfile::value ( "Screenshot.enableRoundRect", false ).toBool () );
    connect (
        roundOn,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Screenshot.enableRoundRect", on );
        }
    );
    lay->addWidget ( makeRow ( "默认圆角", roundOn ) );
    addDivider ( lay );

    auto* roundRatio = new QSpinBox;
    roundRatio->setRange ( 0, 100 );
    roundRatio->setSuffix ( " %" );
    roundRatio->setValue ( PixProfile::value ( "Screenshot.roundRectRatio", 35 ).toInt () );
    connect (
        roundRatio,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            PixProfile::setValue ( "Screenshot.roundRectRatio", v );
        }
    );
    lay->addWidget ( makeRow ( "圆角比例", roundRatio ) );
    addDivider ( lay );

    auto* pinAndCopy = new SettingSwitch ( "截图贴图时同时复制到剪贴板" );
    pinAndCopy->setChecked ( PixProfile::value ( "Screenshot.SaveAndCopy", true ).toBool () );
    connect (
        pinAndCopy,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Screenshot.SaveAndCopy", on );
        }
    );
    lay->addWidget ( makeRow ( "贴图并复制", pinAndCopy ) );
    addDivider ( lay );

    auto* confirmEsc = new SettingSwitch ( "按 Esc 退出截图前询问确认" );
    confirmEsc->setChecked ( PixProfile::value ( "Screenshot.ConfirmOnCloseByKey", false ).toBool () );
    connect (
        confirmEsc,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Screenshot.ConfirmOnCloseByKey", on );
        }
    );
    lay->addWidget ( makeRow ( "退出确认", confirmEsc ) );
    addDivider ( lay );

    auto* autoCrop = new SettingSwitch ( "长截图回滚时自动裁剪重复尾部" );
    autoCrop->setChecked ( PixProfile::value ( "Screenshot.Long Screenshot.AutoCrop", true ).toBool () );
    connect (
        autoCrop,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Screenshot.Long Screenshot.AutoCrop", on );
        }
    );
    lay->addWidget ( makeRow ( "长截图自动裁剪", autoCrop ) );
    addDivider ( lay );

    auto* autoMask = new SettingSwitch ( "自动马赛克预选隐私信息" );
    autoMask->setChecked ( prefs.value ( "privacy/automatic", true ).toBool () );
    connect (
        autoMask,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            QSettings ().setValue ( "privacy/automatic", on );
        }
    );
    lay->addWidget ( makeRow ( "原位自动马赛克", autoMask, "按 Shift+[ 时自动识别头像、电话、邮箱、IP 与二维码" ) );
    addDivider ( lay );

    auto* syncMask = new SettingSwitch ( "点击一处同步遮盖相同内容" );
    syncMask->setChecked ( prefs.value ( "privacy/sync", true ).toBool () );
    connect (
        syncMask,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            QSettings ().setValue ( "privacy/sync", on );
        }
    );
    lay->addWidget ( makeRow ( "同步相同敏感内容", syncMask ) );

    col->addWidget ( card );
    return wrapPage ( "截图", wrap );
}

QWidget* SettingsCenter::buildPinPage ()
{
    QSettings prefs;
    auto*     wrap = new QWidget;
    auto*     col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* card = makeCard ();
    auto* lay  = qobject_cast<QVBoxLayout*> ( card->layout () );

    const bool imported = !PixProfile::values ().isEmpty ();
    auto*      persist  = new SettingSwitch ( "正常退出时在本机保留贴图记录" );
    persist->setChecked (
        prefs.value ( "pins/persist", imported && prefs.value ( "history", 20 ).toInt () > 0 ).toBool ()
    );
    connect (
        persist,
        &QCheckBox::toggled,
        this,
        [ this ] ( bool on )
        {
            QSettings ().setValue ( "pins/persist", on );
            emit pinSettingsChanged ();
        }
    );
#ifdef Q_OS_WIN
    lay->addWidget ( makeRow ( "贴图记录持久化", persist, "窗口贴图需先按 P 固定；写入 Data/AstraShot/Pins.cbor" ) );
#else
    lay->addWidget ( makeRow ( "贴图记录持久化", persist, "将贴图记录保存在当前用户的应用数据目录" ) );
#endif
    addDivider ( lay );

    auto* restoreOpen = new SettingSwitch ( "启动时恢复上次未关闭的贴图" );
    restoreOpen->setChecked (
        prefs.value ( "pins/restoreOpen", imported && prefs.value ( "history", 20 ).toInt () > 0 ).toBool ()
    );
    connect (
        restoreOpen,
        &QCheckBox::toggled,
        this,
        [ this ] ( bool on )
        {
            QSettings ().setValue ( "pins/restoreOpen", on );
            emit pinSettingsChanged ();
        }
    );
    lay->addWidget ( makeRow ( "启动恢复贴图", restoreOpen ) );
    addDivider ( lay );

    auto* limit = new QSpinBox;
    limit->setRange ( 0, 200 );
    limit->setSuffix ( " 条" );
    limit->setValue ( prefs.value ( "pins/closedLimit", imported ? 100 : 24 ).toInt () );
    connect (
        limit,
        &QSpinBox::valueChanged,
        this,
        [ this ] ( int v )
        {
            QSettings ().setValue ( "pins/closedLimit", v );
            emit pinSettingsChanged ();
        }
    );
    lay->addWidget ( makeRow ( "每组关闭记录上限", limit ) );
    addDivider ( lay );

    auto* clearRow = new QWidget;
    auto* ch       = new QHBoxLayout ( clearRow );
    ch->setContentsMargins ( 0, 0, 0, 0 );
    closedPinsLabel = label ( "管理本机已关闭记录", "muted" );
    ch->addWidget ( closedPinsLabel );
    auto* clearBtn = button (
        "清空已关闭记录",
        Trash,
        "",
        [ this ]
        {
            if ( QMessageBox::question ( this, "清空贴图记录", "清除所有分组的已关闭贴图恢复记录？" )
                 == QMessageBox::Yes )
                emit clearClosedPinsRequested ();
        }
    );
    clearBtn->setFixedHeight ( 30 );
    ch->addWidget ( clearBtn );
    lay->addWidget ( makeRow ( "已关闭记录", clearRow ) );
    addDivider ( lay );

#ifdef Q_OS_WIN
    auto* hideSource = new SettingSwitch ( "新建实时窗口贴图时临时隐藏原窗口" );
    hideSource->setChecked ( prefs.value ( "pins/hideWindowSource", false ).toBool () );
    connect (
        hideSource,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            QSettings ().setValue ( "pins/hideWindowSource", on );
        }
    );
    lay->addWidget ( makeRow ( "隐藏原窗口", hideSource, "右键可提前恢复，按 P 固定或关闭贴图时自动还原" ) );
    addDivider ( lay );
#endif
    auto* roiText = new SettingSwitch ( "缩略图模式下允许选择文字" );
    roiText->setChecked ( PixProfile::value ( "Pin.textSelectableInRoiMode", true ).toBool () );
    connect (
        roiText,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Pin.textSelectableInRoiMode", on );
        }
    );
    lay->addWidget ( makeRow ( "缩略图文字可选", roiText ) );
    addDivider ( lay );

    auto* opacity = new QSpinBox;
    opacity->setRange ( 15, 100 );
    opacity->setSuffix ( " %" );
    opacity->setValue ( prefs.value ( "opacity", 100 ).toInt () );
    connect (
        opacity,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            QSettings ().setValue ( "opacity", v );
        }
    );
    lay->addWidget ( makeRow ( "贴图默认不透明度", opacity ) );
    addDivider ( lay );

    auto* replaceAct = new QComboBox;
    replaceAct->addItem ( "新增贴图", 0 );
    replaceAct->addItem ( "原位替换并保留位置", 2 );
    replaceAct->setCurrentIndex (
        qMax ( 0, replaceAct->findData ( PixProfile::value ( "Pin.ActionOnReplace", 2 ).toInt () ) )
    );
    connect (
        replaceAct,
        &QComboBox::currentIndexChanged,
        this,
        [ replaceAct ]
        {
            PixProfile::setValue ( "Pin.ActionOnReplace", replaceAct->currentData ().toInt () );
        }
    );
    lay->addWidget ( makeRow ( "替换贴图行为", replaceAct ) );
    addDivider ( lay );

    auto* destroyConfirm = new SettingSwitch ( "销毁贴图（Ctrl+D / Shift+Esc）前二次确认" );
    destroyConfirm->setChecked ( PixProfile::value ( "Pin.ConfirmationFlags", 10 ).toInt () != 0 );
    connect (
        destroyConfirm,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Pin.ConfirmationFlags", on ? 10 : 0 );
        }
    );
    lay->addWidget ( makeRow ( "销毁确认", destroyConfirm ) );

    col->addWidget ( card );
    return wrapPage ( "贴图", wrap );
}

QWidget* SettingsCenter::buildSavePage ()
{
    QSettings prefs;
    auto*     wrap  = new QWidget;
    auto*     col   = new QVBoxLayout ( wrap );
    auto      rules = SaveOptions::Rules::read ();
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* card = makeCard ();
    auto* lay  = qobject_cast<QVBoxLayout*> ( card->layout () );

    auto* quality = new QSpinBox;
    quality->setRange ( 1, 100 );
    quality->setValue ( PixProfile::value ( "Save.SaveQuality", 100 ).toInt () );
    connect (
        quality,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            PixProfile::setValue ( "Save.SaveQuality", v );
        }
    );
    lay->addWidget ( makeRow ( "保存 / 复制图像质量", quality, "适用于 JPEG、WebP、AVIF 等有损格式" ) );
    addDivider ( lay );

    auto* after = new QComboBox;
    after->addItem ( "不执行额外动作", 0 );
    after->addItem ( "同时复制文件与图像", 1 );
    after->setCurrentIndex (
        qMax ( 0, after->findData ( PixProfile::value ( "Save.AfterSaveActions", 1 ).toInt () ) )
    );
    connect (
        after,
        &QComboBox::currentIndexChanged,
        this,
        [ after ]
        {
            PixProfile::setValue ( "Save.AfterSaveActions", after->currentData ().toInt () );
        }
    );
    lay->addWidget ( makeRow ( "保存完成后", after ) );
    addDivider ( lay );

    auto* histLimit = new QSpinBox;
    histLimit->setRange ( 0, 200 );
    histLimit->setSuffix ( " 张" );
    histLimit->setSpecialValueText ( "不记录" );
    histLimit->setValue ( prefs.value ( "history", 100 ).toInt () );
    connect (
        histLimit,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            QSettings ().setValue ( "history", v );
        }
    );
    lay->addWidget ( makeRow ( "截图历史上限", histLimit ) );
    col->addWidget ( card );

    col->addWidget ( label ( "快速保存与模板", "section" ) );
    auto* saveCard = makeCard ();
    auto* saveLay  = qobject_cast<QVBoxLayout*> ( saveCard->layout () );

    auto* dirBox = new QWidget;
    auto* dh     = new QHBoxLayout ( dirBox );
    dh->setContentsMargins ( 0, 0, 0, 0 );
    dh->setSpacing ( 6 );
    auto* folder = new QLineEdit ( prefs.value ( "folder", SaveOptions::defaultFolder () ).toString () );
    folder->setMinimumWidth ( 240 );
    dh->addWidget ( folder, 1 );
    auto* pickDir = actionButton (
        FolderIcon,
        "浏览目录",
        [ this, folder ]
        {
            const auto d = QFileDialog::getExistingDirectory (
                this,
                "选择快速保存目录",
                SaveOptions::resolveFolder ( folder->text () )
            );
            if ( !d.isEmpty () )
            {
                folder->setText ( d );
                QSettings ().setValue ( "folder", d );
            }
        }
    );
    connect (
        folder,
        &QLineEdit::editingFinished,
        this,
        [ folder ]
        {
            if ( !SaveOptions::resolveFolder ( folder->text () ).isEmpty () )
                QSettings ().setValue ( "folder", folder->text () );
        }
    );
    dh->addWidget ( pickDir );
    saveLay->addWidget ( makeRow ( "快速保存目录", dirBox ) );
    addDivider ( saveLay );

    auto* rulesBtn = button (
        "编辑文件名规则与预览",
        Settings,
        "",
        [ this, folder ]
        {
            auto current = SaveOptions::Rules::read ();
            SaveOptions::edit ( this, folder->text (), current );
            current.store ();
        }
    );
    saveLay->addWidget ( makeRow ( "文件名模板", rulesBtn, "支持 $yyyy-MM-dd_HH-mm-ss$ 等变量及重名策略" ) );
    addDivider ( saveLay );

    auto* autoSave = new SettingSwitch ( "自动保存截图到专用备份目录" );
    autoSave->setChecked ( PixProfile::value ( "Save.AutoSave.enable", false ).toBool () );
    connect (
        autoSave,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Save.AutoSave.enable", on );
            if ( on && PixProfile::value ( "Save.AutoSave.saveTypes", 0 ).toInt () == 0 )
                PixProfile::setValue ( "Save.AutoSave.saveTypes", 127 );
        }
    );
    saveLay->addWidget ( makeRow ( "自动保存", autoSave, "便携版存放于 Data/AstraShot/AutoSave" ) );
    addDivider ( saveLay );

    auto* autoClean = new SettingSwitch ( "自动清理 7 天前的自动保存备份" );
    autoClean->setChecked ( PixProfile::value ( "Save.AutoSave.autoCleanupEnabled", true ).toBool () );
    connect (
        autoClean,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Save.AutoSave.autoCleanupEnabled", on );
        }
    );
    saveLay->addWidget ( makeRow ( "过期自动清理", autoClean ) );
    addDivider ( saveLay );

    auto* quickRec = new SettingSwitch ( "录屏使用快速录制独立命名前缀" );
    quickRec->setChecked ( PixProfile::value ( "Save.QuickRecording.enable", true ).toBool () );
    connect (
        quickRec,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Save.QuickRecording.enable", on );
        }
    );
    saveLay->addWidget ( makeRow ( "快速录制", quickRec ) );

    col->addWidget ( saveCard );

    col->addWidget ( label ( "录屏与回放（PixMovie）", "section" ) );
    auto* recCard = makeCard ();
    auto* rLay    = qobject_cast<QVBoxLayout*> ( recCard->layout () );

    auto* recFps = new QComboBox;
    for ( int fps : { 5, 16, 20, 24, 30, 60 } )
        recFps->addItem ( QString ( "%1 fps" ).arg ( fps ), fps );
    recFps->setCurrentIndex (
        qMax ( 0, recFps->findData ( PixProfile::value ( "PixMovie.record.fps", 30 ).toInt () ) )
    );
    connect (
        recFps,
        &QComboBox::currentIndexChanged,
        this,
        [ recFps ]
        {
            PixProfile::setValue ( "PixMovie.record.fps", recFps->currentData ().toInt () );
        }
    );
    rLay->addWidget ( makeRow ( "默认录屏帧率", recFps ) );
    addDivider ( rLay );

    auto* recBar = new QComboBox;
    recBar->addItem ( "重叠时询问", 0 );
    recBar->addItem ( "始终显示", 1 );
    recBar->addItem ( "从录屏中隐藏", 2 );
    recBar->setCurrentIndex ( qMax (
        0,
        recBar->findData (
            PixProfile::value ( "Screenshot.Dynamic Screenshot.PixMovie.record.recordToolbarDisplayType", 2 ).toInt ()
        )
    ) );
    connect (
        recBar,
        &QComboBox::currentIndexChanged,
        this,
        [ recBar ]
        {
            PixProfile::setValue (
                "Screenshot.Dynamic Screenshot.PixMovie.record.recordToolbarDisplayType",
                recBar->currentData ().toInt ()
            );
        }
    );
    rLay->addWidget ( makeRow ( "录制控制窗", recBar ) );
    addDivider ( rLay );

    auto* exitAfter = new SettingSwitch ( "编码保存后自动退出录屏窗口" );
    exitAfter->setChecked ( PixProfile::value ( "PixMovie.encode.exitRecordAfterEncode", true ).toBool () );
    connect (
        exitAfter,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "PixMovie.encode.exitRecordAfterEncode", on );
        }
    );
    rLay->addWidget ( makeRow ( "完成后退出", exitAfter ) );
    addDivider ( rLay );

    auto* hideWarn = new SettingSwitch ( "录制时隐藏声音来源提醒按钮" );
    hideWarn->setChecked ( PixProfile::value ( "PixMovie.record.dontShowRecordingWarning", true ).toBool () );
    connect (
        hideWarn,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "PixMovie.record.dontShowRecordingWarning", on );
        }
    );
    rLay->addWidget ( makeRow ( "隐藏提醒", hideWarn ) );
    addDivider ( rLay );

    auto* pbFmt = new QComboBox;
    pbFmt->addItem ( "MP4", 0 );
    pbFmt->addItem ( "GIF", 1 );
    pbFmt->addItem ( "APNG", 2 );
    pbFmt->addItem ( "WebP", 3 );
    pbFmt->setCurrentIndex (
        qMax ( 0, pbFmt->findData ( PixProfile::value ( "PixMovie.playback.encodeFormat", 0 ).toInt () ) )
    );
    connect (
        pbFmt,
        &QComboBox::currentIndexChanged,
        this,
        [ pbFmt ]
        {
            PixProfile::setValue ( "PixMovie.playback.encodeFormat", pbFmt->currentData ().toInt () );
        }
    );
    rLay->addWidget ( makeRow ( "回放默认导出格式", pbFmt ) );
    addDivider ( rLay );

    auto* pbProgress = new SettingSwitch ( "回放导出默认显示底部进度条" );
    pbProgress->setChecked ( PixProfile::value ( "PixMovie.playback.progress.enable", true ).toBool () );
    connect (
        pbProgress,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "PixMovie.playback.progress.enable", on );
        }
    );
    rLay->addWidget ( makeRow ( "画面进度条", pbProgress ) );
    addDivider ( rLay );

    auto* sysMute = new SettingSwitch ( "回放默认静音系统声音" );
    sysMute->setChecked ( PixProfile::value ( "PixMovie.playback.audio.system.muted", true ).toBool () );
    connect (
        sysMute,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "PixMovie.playback.audio.system.muted", on );
        }
    );
    rLay->addWidget ( makeRow ( "系统音轨静音", sysMute ) );
    addDivider ( rLay );

    auto* sysGain = new QSpinBox;
    sysGain->setRange ( 0, 100 );
    sysGain->setSuffix ( " %" );
    sysGain->setValue ( PixProfile::value ( "PixMovie.playback.audio.system.gain", 90 ).toInt () );
    connect (
        sysGain,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            PixProfile::setValue ( "PixMovie.playback.audio.system.gain", v );
        }
    );
    rLay->addWidget ( makeRow ( "系统声音默认音量", sysGain ) );
    addDivider ( rLay );

    auto* micMute = new SettingSwitch ( "回放默认静音麦克风" );
    micMute->setChecked ( PixProfile::value ( "PixMovie.playback.audio.microphone.muted", true ).toBool () );
    connect (
        micMute,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "PixMovie.playback.audio.microphone.muted", on );
        }
    );
    rLay->addWidget ( makeRow ( "麦克风静音", micMute ) );
    addDivider ( rLay );

    auto* showKeys = new SettingSwitch ( "回放默认显示按键字幕" );
    showKeys->setChecked ( PixProfile::value ( "PixMovie.playback.keyboard.showKeyType", 15 ).toInt () != 0 );
    connect (
        showKeys,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "PixMovie.playback.keyboard.showKeyType", on ? 15 : 0 );
        }
    );
    rLay->addWidget ( makeRow ( "按键字幕", showKeys ) );

    col->addWidget ( recCard );
    return wrapPage ( "保存", wrap );
}

QWidget* SettingsCenter::buildAnnotationPage ()
{
    auto* wrap = new QWidget;
    auto* col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* card = makeCard ();
    auto* lay  = qobject_cast<QVBoxLayout*> ( card->layout () );

    QColor        commonColor ( "#f24b4e" );
    const QString hex = PixProfile::value ( "MarkBar.Common.Color" ).toString ();
    if ( hex.size () == 8 )
        commonColor = QColor ( "#" + hex );
    lay->addWidget ( makeRow (
        "公共标注颜色",
        colorSwatchButton (
            commonColor,
            [] ( const QColor& c )
            {
                PixProfile::setValue ( "MarkBar.Common.Color", c.name ( QColor::HexArgb ).mid ( 1 ) );
            }
        )
    ) );
    addDivider ( lay );

    auto* remShot = new SettingSwitch ( "截图时记住上次使用的工具" );
    remShot->setChecked ( PixProfile::value ( "Mark.rememberLastToolInScreenShot", false ).toBool () );
    connect (
        remShot,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Mark.rememberLastToolInScreenShot", on );
        }
    );
    lay->addWidget ( makeRow ( "记忆截图工具", remShot ) );
    addDivider ( lay );

    auto* remPin = new SettingSwitch ( "贴图标注时记住上次使用的工具" );
    remPin->setChecked ( PixProfile::value ( "Mark.rememberLastToolInPin", false ).toBool () );
    connect (
        remPin,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "Mark.rememberLastToolInPin", on );
        }
    );
    lay->addWidget ( makeRow ( "记忆贴图工具", remPin ) );
    addDivider ( lay );

    auto* maxPen = new QSpinBox;
    maxPen->setRange ( 10, 200 );
    maxPen->setSuffix ( " px" );
    maxPen->setValue ( PixProfile::value ( "Mark.MaxPenWidth", 75 ).toInt () );
    connect (
        maxPen,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            PixProfile::setValue ( "Mark.MaxPenWidth", v );
        }
    );
    lay->addWidget ( makeRow ( "最大笔刷 / 线宽上限", maxPen ) );
    col->addWidget ( card );

    col->addWidget ( label ( "工具默认参数", "section" ) );
    auto* presetCard = makeCard ();
    auto* pLay       = qobject_cast<QVBoxLayout*> ( presetCard->layout () );

    auto addPenSpin = [ this, pLay ] ( const QString& title, const QString& key, int fallback )
    {
        auto* spin = new QSpinBox;
        spin->setRange ( 1, 150 );
        spin->setSuffix ( " px" );
        spin->setValue ( PixProfile::value ( key, fallback ).toInt () );
        connect (
            spin,
            &QSpinBox::valueChanged,
            this,
            [ key ] ( int v )
            {
                PixProfile::setValue ( key, v );
            }
        );
        pLay->addWidget ( makeRow ( title, spin ) );
        addDivider ( pLay );
    };

    auto* shapeMode = new QComboBox;
    shapeMode->addItem ( "矩形", 2 );
    shapeMode->addItem ( "椭圆", 3 );
    shapeMode->setCurrentIndex (
        qMax ( 0, shapeMode->findData ( PixProfile::value ( "MarkBar.Geometry.PathMode", 2 ).toInt () ) )
    );
    connect (
        shapeMode,
        &QComboBox::currentIndexChanged,
        this,
        [ shapeMode ]
        {
            PixProfile::setValue ( "MarkBar.Geometry.PathMode", shapeMode->currentData ().toInt () );
        }
    );
    pLay->addWidget ( makeRow ( "默认几何图形", shapeMode ) );
    addDivider ( pLay );

    addPenSpin ( "几何图形线宽", "MarkBar.Geometry.PenWidth", 5 );
    auto* rectRad = new QSpinBox;
    rectRad->setRange ( 0, 100 );
    rectRad->setSuffix ( " px" );
    rectRad->setValue ( PixProfile::value ( "MarkBar.Geometry.RectRoundRadius", 2 ).toInt () );
    connect (
        rectRad,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            PixProfile::setValue ( "MarkBar.Geometry.RectRoundRadius", v );
        }
    );
    pLay->addWidget ( makeRow ( "矩形标注圆角", rectRad ) );
    addDivider ( pLay );

    auto* fillOn = new SettingSwitch ( "默认填充几何图形" );
    fillOn->setChecked ( PixProfile::value ( "MarkBar.Geometry.Filling", false ).toBool () );
    connect (
        fillOn,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "MarkBar.Geometry.Filling", on );
        }
    );
    pLay->addWidget ( makeRow ( "几何填充", fillOn ) );
    addDivider ( pLay );

    addPenSpin ( "折线 / 直线线宽", "MarkBar.BrokenLine.PenWidth", 10 );
    addPenSpin ( "箭头线宽", "MarkBar.Arrow.PenWidth", 5 );
    addPenSpin ( "序号笔宽", "MarkBar.Serial.PenWidth", 11 );
    addPenSpin ( "铅笔笔宽", "MarkBar.Pencil.PenWidth", 5 );
    addPenSpin ( "马赛克笔宽", "MarkBar.Mosaic.PenWidth", 25 );

    auto* mosaicStr = new QDoubleSpinBox;
    mosaicStr->setRange ( 1, 160 );
    mosaicStr->setDecimals ( 1 );
    mosaicStr->setValue ( PixProfile::value ( "MarkBar.Mosaic.MosaicStrength", 27.4 ).toDouble () );
    connect (
        mosaicStr,
        &QDoubleSpinBox::valueChanged,
        this,
        [] ( double v )
        {
            PixProfile::setValue ( "MarkBar.Mosaic.MosaicStrength", v );
        }
    );
    pLay->addWidget ( makeRow ( "马赛克强度", mosaicStr ) );
    addDivider ( pLay );

    auto* textSz = new QDoubleSpinBox;
    textSz->setRange ( 6, 200 );
    textSz->setDecimals ( 2 );
    textSz->setSuffix ( " pt" );
    textSz->setValue ( PixProfile::value ( "MarkBar.Text.Size", 15.73 ).toDouble () );
    connect (
        textSz,
        &QDoubleSpinBox::valueChanged,
        this,
        [] ( double v )
        {
            PixProfile::setValue ( "MarkBar.Text.Size", v );
        }
    );
    pLay->addWidget ( makeRow ( "文字默认字号", textSz ) );
    addDivider ( pLay );

    auto* textBg = new SettingSwitch ( "文字标注默认开启背景底色" );
    textBg->setChecked ( PixProfile::value ( "MarkBar.Text.Background", true ).toBool () );
    connect (
        textBg,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "MarkBar.Text.Background", on );
        }
    );
    pLay->addWidget ( makeRow ( "文字背景", textBg ) );
    addDivider ( pLay );

    auto* textOutline = new SettingSwitch ( "文字标注默认开启描边" );
    textOutline->setChecked ( PixProfile::value ( "MarkBar.Text.Outline", false ).toBool () );
    connect (
        textOutline,
        &QCheckBox::toggled,
        this,
        [] ( bool on )
        {
            PixProfile::setValue ( "MarkBar.Text.Outline", on );
        }
    );
    pLay->addWidget ( makeRow ( "文字描边", textOutline ) );

    col->addWidget ( presetCard );
    return wrapPage ( "标注", wrap );
}

QWidget* SettingsCenter::buildGlobalHotkeysPage ()
{
#ifndef Q_OS_WIN
    if ( !desktopKeys )
        desktopKeys = new GlobalKeys ( this );
    return wrapPage ( "全局快捷键", desktopKeys->settingsPanel () );
#else
    auto* wrap = new QWidget;
    auto* col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 12 );

    auto* topBar     = new QHBoxLayout;
    globalIssueLabel = label ( "按 Ctrl / Alt 加按键，或功能键（F12 除外）；留空即不注册。", "muted" );
    topBar->addWidget ( globalIssueLabel, 1 );
    auto* clearAll = button (
        "全部清空",
        Trash,
        "",
        [ this ]
        {
            if ( QMessageBox::question ( this, "清空全局快捷键", "解除全部 13 个全局动作的快捷键绑定？" )
                 == QMessageBox::Yes )
            {
                ShortcutRegistry::clearAllGlobal ();
                emit hotkeysChanged ();
                rebuildAllPages ();
            }
        }
    );
    globalIssueLabel->setWordWrap ( true );
    clearAll->setFixedHeight ( 32 );
    topBar->addWidget ( clearAll );
    col->addLayout ( topBar );

    auto*       card = makeCard ();
    auto*       lay  = qobject_cast<QVBoxLayout*> ( card->layout () );
    const auto& list = ShortcutRegistry::globalActions ();
    for ( int i = 0; i < list.size (); ++i )
    {
        const auto& def = list[ i ];
        auto*       row = new QWidget;
        auto*       h   = new QHBoxLayout ( row );
        h->setContentsMargins ( 0, 7, 0, 7 );
        h->setSpacing ( 10 );

        auto* iconLbl = new QLabel ( row );
        iconLbl->setPixmap (
            Icons::svg ( def.iconName, Theme::tokens ().textSecondary ).pixmap ( { 16, 16 }, devicePixelRatioF () )
        );
        h->addWidget ( iconLbl );

        auto* nameLbl = new QLabel ( def.title, row );
        nameLbl->setStyleSheet ( "font-size:13px;" );
        h->addWidget ( nameLbl, 1 );

        auto* edit = new KeyCaptureEdit ( ShortcutRegistry::globalKey ( def.id ), false, row );
        edit->setFixedWidth ( 190 );
        edit->findChild<QLineEdit*> ()->setAccessibleName ( def.title );
        connect (
            edit,
            &KeyCaptureEdit::sequenceChanged,
            this,
            [ this, id = def.id ] ( const QString& seq )
            {
                ShortcutRegistry::setGlobalKey ( id, seq );
                emit hotkeysChanged ();
            }
        );
        h->addWidget ( edit );

        auto* trayCheck = new QCheckBox ( "托盘菜单", row );
        trayCheck->setAccessibleName ( def.title + " · 托盘菜单" );
        trayCheck->setChecked ( ShortcutRegistry::globalShowOnTray ( def.id ) );
        connect (
            trayCheck,
            &QCheckBox::toggled,
            this,
            [ this, id = def.id ] ( bool on )
            {
                ShortcutRegistry::setGlobalShowOnTray ( id, on );
                emit hotkeysChanged ();
            }
        );
        h->addWidget ( trayCheck );

        lay->addWidget ( row );
        if ( i + 1 < list.size () )
            addDivider ( lay );
    }
    col->addWidget ( card );
    return wrapPage ( "快捷键 / 动作", wrap );
#endif
}

QWidget* SettingsCenter::buildLocalHotkeysPage ()
{
    auto* wrap = new QWidget;
    auto* col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 12 );

    auto* tabRow = new QGridLayout;
    tabRow->setHorizontalSpacing ( 5 );
    tabRow->setVerticalSpacing ( 4 );
    auto* stack = new QStackedWidget;
    auto* chips = new QButtonGroup ( stack );
    new PageFade ( stack, chips );

    const ShortcutCategory cats[] = {
        ShortcutCategory::Common,
        ShortcutCategory::Capture,
        ShortcutCategory::LongShot,
        ShortcutCategory::PinWindow,
        ShortcutCategory::ImagePin,
        ShortcutCategory::DynamicPin,
        ShortcutCategory::TextPin,
#ifdef Q_OS_WIN
        ShortcutCategory::WindowPin,
#endif
    };

    for ( int ci = 0; ci < int ( std::size ( cats ) ); ++ci )
    {
        const auto cat  = cats[ ci ];
        auto*      chip = button ( ShortcutRegistry::categoryTitle ( cat ) );
        chip->setObjectName ( "tabChip" );
        chip->setCheckable ( true );
        chip->setChecked ( ci == 0 );
        chip->setCursor ( Qt::PointingHandCursor );
        chip->setAutoDefault ( false );
        tabRow->addWidget ( chip, ci / 4, ci % 4 );
        chips->addButton ( chip, ci );

        auto*      card  = makeCard ();
        auto*      lay   = qobject_cast<QVBoxLayout*> ( card->layout () );
        auto items = ShortcutRegistry::localShortcutsIn ( cat );
#ifndef Q_OS_WIN
        items.removeIf ( [] ( const auto& action ) { return action.id == "capture.windowPin"; } );
        for ( auto& action : items )
            if ( action.id == "capture.detectMode" )
                action.title = "切换内外轮廓";
#endif
        for ( int i = 0; i < items.size (); ++i )
        {
            const auto& def  = items[ i ];
            auto*       edit = new KeyCaptureEdit ( ShortcutRegistry::localKey ( def.id ), true );
            edit->setFixedWidth ( 196 );
            connect (
                edit,
                &KeyCaptureEdit::sequenceChanged,
                this,
                [ id = def.id ] ( const QString& seq )
                {
                    ShortcutRegistry::setLocalKey ( id, seq );
                    if ( id == "common.translate" )
                        PixProfile::setValue (
                            "BIShortcut.pixpin.67#s.win",
                            seq.size () == 1 ? seq.toUpper () : QString ()
                        );
                }
            );
            lay->addWidget ( makeRow ( def.title, edit ) );
            if ( i + 1 < items.size () )
                addDivider ( lay );
        }
        stack->addWidget ( card );
    }
    col->addLayout ( tabRow );
    col->addWidget ( stack );
    return wrapPage ( "内置快捷键", wrap );
}

QWidget* SettingsCenter::buildMousePage ()
{
    auto* wrap = new QWidget;
    auto* col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* card = makeCard ();
    auto* lay  = qobject_cast<QVBoxLayout*> ( card->layout () );

    auto* trayClick = new QComboBox;
    trayClick->addItem ( "无动作", 0 );
    trayClick->addItem ( "开始截图", 1 );
    trayClick->addItem ( "剪贴板贴图", 2 );
    trayClick->addItem ( "打开截图历史", 3 );
    trayClick->addItem ( "打开配置中心（PixPin 默认）", 4 );
    trayClick->setCurrentIndex (
        qMax ( 0, trayClick->findData ( PixProfile::value ( "System.Taskbar Tray.SingleClickAction", 4 ).toInt () ) )
    );
    connect (
        trayClick,
        &QComboBox::currentIndexChanged,
        this,
        [ trayClick ]
        {
            PixProfile::setValue ( "System.Taskbar Tray.SingleClickAction", trayClick->currentData ().toInt () );
        }
    );
    lay->addWidget ( makeRow ( "单击托盘图标", trayClick ) );
    addDivider ( lay );

    auto* dblShot = new QComboBox;
    dblShot->addItem ( "复制选区图像", 0 );
    dblShot->addItem ( "贴图选区", 1 );
    dblShot->addItem ( "保存选区", 2 );
    dblShot->setCurrentIndex ( qBound ( 0, QSettings ().value ( "mouse/captureDoubleClick", 0 ).toInt (), 2 ) );
    connect (
        dblShot,
        &QComboBox::currentIndexChanged,
        this,
        [ dblShot ]
        {
            QSettings ().setValue ( "mouse/captureDoubleClick", dblShot->currentData ().toInt () );
        }
    );
    lay->addWidget ( makeRow ( "截图选区双击", dblShot ) );
    addDivider ( lay );

    auto* midPin = new QComboBox;
    midPin->addItem ( "还原缩放 / 恢复原大小", 0 );
    midPin->addItem ( "关闭贴图", 1 );
    midPin->addItem ( "切换鼠标穿透", 2 );
    midPin->setCurrentIndex ( qBound ( 0, QSettings ().value ( "mouse/pinMiddleClick", 0 ).toInt (), 2 ) );
    connect (
        midPin,
        &QComboBox::currentIndexChanged,
        this,
        [ midPin ]
        {
            QSettings ().setValue ( "mouse/pinMiddleClick", midPin->currentData ().toInt () );
        }
    );
    lay->addWidget ( makeRow ( "贴图鼠标中键", midPin ) );
    addDivider ( lay );

    auto* wheelStep = new QSpinBox;
    wheelStep->setRange ( 1, 25 );
    wheelStep->setSuffix ( " %" );
    wheelStep->setValue ( QSettings ().value ( "mouse/wheelZoomStep", 10 ).toInt () );
    connect (
        wheelStep,
        &QSpinBox::valueChanged,
        this,
        [] ( int v )
        {
            QSettings ().setValue ( "mouse/wheelZoomStep", v );
        }
    );
    lay->addWidget ( makeRow ( "贴图滚轮缩放步长", wheelStep ) );

    col->addWidget ( card );
    return wrapPage ( "鼠标", wrap );
}

QWidget* SettingsCenter::buildImportAboutPage ()
{
    auto* wrap = new QWidget;
    auto* col  = new QVBoxLayout ( wrap );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 14 );

    auto* card = makeCard ();
    auto* lay  = qobject_cast<QVBoxLayout*> ( card->layout () );

    const QString countText = PixProfile::values ().isEmpty ()
                                ? "尚未导入 PixPin 配置"
                                : QString ( "已加载 %1 项设置" ).arg ( PixProfile::values ().size () );
    profileBadge            = label ( countText, "muted" );
    profileBadge->setToolTip ( QDir::toNativeSeparators ( PixProfile::filePath () ) );
    lay->addWidget ( makeRow ( "本地配置", profileBadge, QFileInfo ( PixProfile::filePath () ).fileName () ) );
    addDivider ( lay );

    auto* ioRow = new QWidget;
    auto* ioH   = new QHBoxLayout ( ioRow );
    ioH->setContentsMargins ( 0, 0, 0, 0 );
    ioH->setSpacing ( 8 );
    ioH->addWidget ( button (
        "导入 PixPin 配置",
        Open,
        "primary",
        [ this ]
        {
            const auto p = QFileDialog::getOpenFileName ( this, "导入 PixPin 配置", {}, "JSON 配置 (*.json)" );
            if ( p.isEmpty () )
                return;
            QString err;
            if ( !PixProfile::importFile ( p, err ) )
            {
                QMessageBox::warning ( this, "导入失败", err );
                return;
            }
            emit profileImported ();
            emit themeChanged ();
            emit hotkeysChanged ();
            rebuildAllPages ();
        }
    ) );
    ioH->addWidget ( button (
        "导出配置备份",
        Save,
        "",
        [ this ]
        {
            const auto p =
                QFileDialog::getSaveFileName ( this, "导出配置", "AstraShot-config.json", "JSON 配置 (*.json)" );
            if ( p.isEmpty () )
                return;
            QString err;
            if ( !PixProfile::exportFile ( p, err ) )
                QMessageBox::warning ( this, "导出失败", err );
        }
    ) );
    ioH->addWidget ( button (
        "打开数据目录",
        FolderIcon,
        "",
        [ this ]
        {
            emit openDataFolderRequested ();
        }
    ) );
    lay->addWidget ( makeRow ( "导入 / 导出", ioRow ) );
    col->addWidget ( card );

    col->addWidget ( label ( "关于 AstraShot", "section" ) );
    auto* aboutCard = makeCard ();
    auto* aLay      = qobject_cast<QVBoxLayout*> ( aboutCard->layout () );
    auto* header    = new QHBoxLayout;
    header->setContentsMargins ( 0, 12, 0, 12 );
    header->setSpacing ( 12 );
    auto* logo = new QLabel;
    logo->setPixmap ( Icons::pixmap ( Logo, { 38, 38 }, devicePixelRatioF () ) );
    header->addWidget ( logo );
    auto* meta = new QVBoxLayout;
    meta->setSpacing ( 2 );
    meta->addWidget ( label ( "AstraShot  " + QCoreApplication::applicationVersion (), "section" ) );
    meta->addWidget ( label ( "截图、贴图、文字识别与录屏", "muted" ) );
    meta->addWidget ( label ( "自定义许可基于 AGPL-3.0+，禁止商用和 Rust 改写。详情见 LICENSE。", "hint" ) );
    header->addLayout ( meta, 1 );
    aLay->addLayout ( header );
    col->addWidget ( aboutCard );

    return wrapPage ( "导入 / 关于", wrap );
}
