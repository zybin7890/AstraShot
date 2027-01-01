#include "scrollpage.h"

#include "capture.h"
#include "recorder.h"
#include "screencast.h"
#include "shortcut_registry.h"
#include "theme.h"
#include "ui.h"

#ifdef Q_OS_WIN
// clang-format off
#include <QtCore/qt_windows.h>
// clang-format on
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#endif

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QMessageBox>
#include <QPaintEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSpinBox>
#include <QStackedWidget>
#include <QWheelEvent>
#include <utility>

QVBoxLayout* stitchControls ( QHBoxLayout* layout, int width )
{
    class Controls final : public QScrollArea
    {
    public:
        QVBoxLayout* side = nullptr;
        void         resizeEvent ( QResizeEvent* e ) override
        {
            if ( side )
                side->setSpacing ( height () < 520 ? 4 : 9 );
            QScrollArea::resizeEvent ( e );
        }
    };
    auto controls  = new Controls;
    auto panel     = new QWidget;
    controls->side = new QVBoxLayout ( panel );
    controls->side->setContentsMargins ( 4, 4, 7, 4 );
    controls->setFixedWidth ( width );
    controls->setHorizontalScrollBarPolicy ( Qt::ScrollBarAlwaysOff );
    controls->setWidgetResizable ( true );
    controls->setWidget ( panel );
    panel->setAutoFillBackground ( false );
    layout->addWidget ( controls );
    return controls->side;
}

StitchDirection::StitchDirection ( const QString& id, std::function<void ( StitchAxis )> changed )
{
    auto layout = new QHBoxLayout ( this );
    layout->setContentsMargins ( 0, 0, 0, 0 );
    layout->setSpacing ( 4 );
    auto group = new QButtonGroup ( this );
    auto add   = [ & ] ( bool across )
    {
        auto b = button ( across ? "横向" : "纵向" );
        b->setObjectName ( id + ( across ? "Horizontal" : "Vertical" ) );
        b->setToolTip ( across ? "向右滚动，拼接同高画面" : "向下滚动，拼接同宽画面" );
        b->setCursor ( Qt::PointingHandCursor );
        b->setAutoDefault ( false );
        b->setCheckable ( true );
        b->setFixedSize ( 67, 32 );
        b->setStyleSheet ( QString (
            "QPushButton{border-radius:7px;outline:none;font-size:12px;padding:0;color:%1;background:%2;border:1px "
            "solid %3;}"
            "QPushButton:hover{background:%6;}"
            "QPushButton:checked{color:%4;background:%6;border-color:transparent;font-weight:600;}"
            "QPushButton:disabled:!checked{color:%5;}"
            "QPushButton:focus{border:1px solid %4;}"
        )
                .arg (
                    Theme::tokens ().textSecondary.name (),
                    Theme::tokens ().surfaceBg.name (),
                    Theme::tokens ().border.name ( QColor::HexArgb ),
                    Theme::tokens ().accentInk.name (),
                    Theme::tokens ().textMuted.name (),
                    Theme::tokens ().accentSoft.name ( QColor::HexArgb )
                ) );
        auto makeArrow = [ across ] ( const QColor& color )
        {
            QPixmap arrows ( 32, 32 );
            arrows.fill ( Qt::transparent );
            QPainter p ( &arrows );
            p.setRenderHint ( QPainter::Antialiasing );
            p.setPen ( QPen ( color, 3, Qt::SolidLine, Qt::RoundCap ) );
            p.translate ( 16, 16 );
            if ( !across )
                p.rotate ( 90 );
            p.drawLine ( -12, 0, 12, 0 );
            for ( int s : { -1, 1 } )
                for ( int t : { -1, 1 } )
                    p.drawLine ( s * 12, 0, s * 6, t * 6 );
            p.end ();
            arrows.setDevicePixelRatio ( 2 );
            return QIcon ( arrows );
        };
        const QIcon activeIcon = makeArrow ( Theme::tokens ().accentInk );
        const QIcon idleIcon   = makeArrow ( Theme::tokens ().textSecondary );
        b->setIcon ( idleIcon );
        b->setIconSize ( { 15, 15 } );
        connect (
            b,
            &QPushButton::toggled,
            b,
            [ b, activeIcon, idleIcon ] ( bool on )
            {
                b->setIcon ( on ? activeIcon : idleIcon );
            }
        );
        connect (
            b,
            &QPushButton::clicked,
            this,
            [ changed, across ]
            {
                changed ( { across ? Qt::Horizontal : Qt::Vertical } );
            }
        );
        group->addButton ( b );
        layout->addWidget ( b );
        return b;
    };
    vertical   = add ( false );
    horizontal = add ( true );
    vertical->setChecked ( true );
}
void StitchDirection::select ( StitchAxis axis )
{
    ( axis.horizontal () ? horizontal : vertical )->setChecked ( true );
}

StitchPreview::StitchPreview ( QScrollArea* area, const QList<StitchBand>& content, bool live )
    : area ( area )
    , content ( content )
    , live ( live )
{
    area->setObjectName ( live ? "scrollPreview" : "manualPreview" );
    area->setAlignment ( Qt::AlignCenter );
    area->setStyleSheet ( QString (
        "QScrollArea{background:%1;border:1px solid %2;border-radius:10px;}"
        "QScrollBar:horizontal{background:transparent;height:8px;}"
        "QScrollBar::handle:horizontal{background:%3;min-width:26px;border-radius:4px;}"
        "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal{width:0;}"
    )
            .arg (
                Theme::tokens ().sidebarBg.name (),
                Theme::tokens ().border.name ( QColor::HexArgb ),
                Theme::tokens ().borderStrong.name ( QColor::HexArgb )
            ) );
    area->setWidget ( this );
    setAutoFillBackground ( false );
    area->viewport ()->installEventFilter ( this );
    follow.setSingleShot ( true );
    connect (
        &follow,
        &QTimer::timeout,
        this,
        [ this ]
        {
            if ( canvas.isEmpty () || this->content.isEmpty () )
                return;
            auto      bar  = axis.horizontal () ? this->area->horizontalScrollBar () : this->area->verticalScrollBar ();
            const int seam = axis.length ( canvas ) - this->content.constLast ().length ( axis );
            const int focus = qRound ( seam * double ( axis.length ( size () ) ) / axis.length ( canvas ) );
            bar->setValue ( this->live ? bar->maximum () : focus - bar->pageStep () / 2 );
        }
    );
}
void StitchPreview::display ( QSize pixels, StitchAxis mode )
{
    axis   = mode;
    canvas = pixels;
    fit ();
    update ();
}
void StitchPreview::fit ()
{
    const auto viewport = area->viewport ()->size ();
    if ( canvas.isEmpty () )
    {
        resize ( viewport );
        return;
    }
    const int  room  = qMax ( 30, axis.span ( viewport ) - 20 );
    const auto scale = qMin ( 1., double ( room ) / axis.span ( canvas ) );
    resize ( qMax ( 1, qRound ( canvas.width () * scale ) ), qMax ( 1, qRound ( canvas.height () * scale ) ) );
    follow.start ( 0 );
}
bool StitchPreview::eventFilter ( QObject* object, QEvent* event )
{
    if ( event->type () == QEvent::Resize )
        fit ();
    else if ( event->type () == QEvent::Wheel && axis.horizontal () )
    {
        auto wheel = static_cast<QWheelEvent*> ( event );
        auto bar   = area->horizontalScrollBar ();
        if ( bar->maximum () && !wheel->angleDelta ().x () && !wheel->pixelDelta ().x () )
        {
            int amount = wheel->pixelDelta ().y ();
            if ( !amount )
                amount = wheel->angleDelta ().y ();
            bar->setValue ( bar->value () - amount );
            return true;
        }
    }
    return QWidget::eventFilter ( object, event );
}
void StitchPreview::paintEvent ( QPaintEvent* event )
{
    QPainter p ( this );
    if ( canvas.isEmpty () || content.isEmpty () )
    {
        p.setPen ( QColor ( "#536b7b" ) );
        p.drawText ( rect (), Qt::AlignCenter, live ? "等待画面稳定…" : "添加图像后可预览接缝" );
        return;
    }
    const auto dirty  = event->rect ();
    const auto factor = double ( axis.length ( size () ) ) / axis.length ( canvas );
    const int  start  = axis.horizontal () ? dirty.x () : dirty.y ();
    const int  begin  = qMax ( 0, qFloor ( start / factor ) - 1 );
    const int  end = qMin ( axis.length ( canvas ), qCeil ( ( start + axis.length ( dirty.size () ) ) / factor ) + 1 );
    p.save ();
    p.setRenderHint ( QPainter::SmoothPixmapTransform );
    p.scale ( double ( width () ) / canvas.width (), double ( height () ) / canvas.height () );
    paintStitch ( p, content, axis, canvas, begin, end );
    p.restore ();
    // Decorations belong only to this widget, never to the exported pixels.
    if ( live )
    {
        const int  span = qRound ( axis.length ( content.last ().source.size () ) * factor );
        const auto active =
            axis.band ( axis.length ( size () ) - span, span, axis.span ( size () ) ).adjusted ( 1, 1, -1, -1 );
        p.setPen ( QPen ( Theme::accentColor (), 2 ) );
        p.drawRect ( active );
    }
    if ( content.size () < 2 )
        return;
    int        pos = qRound ( ( axis.length ( canvas ) - content.last ().length ( axis ) ) * factor );
    const auto a   = axis.offset ( pos ),
               b   = a + ( axis.horizontal () ? QPoint ( 0, height () ) : QPoint ( width (), 0 ) );
    p.setPen ( QPen ( QColor ( 250, 255, 255, 185 ), 2 ) );
    p.drawLine ( a, b );
    p.setPen ( QPen ( Theme::accentColor (), 1, Qt::DashLine ) );
    p.drawLine ( a, b );
}

ScrollPage::ScrollPage ( QWidget* parent, Source provider )
    : QWidget ( parent )
    , simulated ( std::move ( provider ) )
{
    auto layout = new QHBoxLayout ( this );
    layout->setContentsMargins ( 20, 20, 20, 20 );
    layout->setSpacing ( 18 );
    view      = new QStackedWidget;
    auto wait = label ( "等待共享画面…", "muted" );
    wait->setAlignment ( Qt::AlignCenter );
    wait->setStyleSheet ( QString ( "background:%1;border:1px solid %2;border-radius:10px;" )
            .arg ( Theme::tokens ().sidebarBg.name (), Theme::tokens ().border.name ( QColor::HexArgb ) ) );
    view->addWidget ( wait );
    picker = new RegionPreview;
    picker->setAccessibleName ( "拖动框选滚动拼接区域" );
    view->addWidget ( picker );
    scroll = new QScrollArea;
    image  = new StitchPreview ( scroll, join.content (), true );
    view->addWidget ( scroll );
    layout->addWidget ( view, 1 );
    auto side = stitchControls ( layout, 279 );
    auto top  = new QHBoxLayout;
    title     = label ( "滚动拼接", "title" );
    badge     = label ( "", "badge" );
    top->addWidget ( title );
    top->addStretch ();
    top->addWidget ( badge, 0, Qt::AlignVCenter );
    side->addLayout ( top );
    summary = label ( "", "section" );
    side->addWidget ( summary );
    directionBox = new QWidget;
    auto mode    = new QHBoxLayout ( directionBox );
    mode->setContentsMargins ( 0, 0, 0, 0 );
    mode->addWidget ( label ( "拼接方向", "muted" ) );
    mode->addStretch ();
    direction = new StitchDirection (
        "scroll",
        [ this ] ( StitchAxis axis )
        {
            chosen = axis;
            changeCrop ( crop );
        }
    );
    mode->addWidget ( direction );
    side->addWidget ( directionBox );
    help = label ( "", "muted" );
    help->setWordWrap ( true );
    side->addWidget ( help );
    geometryBox = new QWidget;
    auto fields = new QGridLayout ( geometryBox );
    fields->setContentsMargins ( 0, 0, 0, 0 );
    fields->setSpacing ( 5 );
    auto entry = [ & ] ( const QString& caption, int row, int col )
    {
        auto spin = new QSpinBox;
        spin->setObjectName ( "crop" + caption );
        spin->setButtonSymbols ( QAbstractSpinBox::NoButtons );
        spin->setKeyboardTracking ( false );
        spin->setAlignment ( Qt::AlignCenter );
        fields->addWidget ( label ( caption, "muted" ), row, col );
        fields->addWidget ( spin, row, col + 1 );
        return spin;
    };
    x = entry ( "X", 0, 0 );
    y = entry ( "Y", 0, 2 );
    w = entry ( "宽", 1, 0 );
    h = entry ( "高", 1, 2 );
    fields->addWidget (
        button (
            "使用全画面",
            Focus,
            "",
            [ this ]
            {
                picker->selectAll ();
            }
        ),
        2,
        0,
        1,
        4
    );
    connect ( picker, &RegionPreview::changed, this, &ScrollPage::changeCrop );
    for ( auto spin : { x, y, w, h } )
        connect (
            spin,
            &QSpinBox::valueChanged,
            this,
            [ this ]
            {
                QRect changed ( x->value (), y->value (), w->value (), h->value () );
                picker->reset ( first, changed.intersected ( first.rect () ) );
            }
        );
    side->addWidget ( geometryBox );
    minimize = new QCheckBox ( "开始后最小化，返回时暂停" );
    minimize->setObjectName ( "scrollMinimize" );
    minimize->setChecked ( true );
    side->addWidget ( minimize );
#ifdef Q_OS_WIN
    autoWheel = new QCheckBox ( "鼠标在选区内时自动滚动" );
    autoWheel->setObjectName ( "scrollWheel" );
    autoWheel->setShortcut ( QKeySequence ( "A" ) );
    autoWheel->setToolTip ( "选中后，将鼠标移至前台窗口的选区。移出暂停，切换窗口或不再匹配时停止。" );
    side->addWidget ( autoWheel );
#endif
    autoCrop = new QCheckBox ( "回滚时自动裁剪" );
    autoCrop->setObjectName ( "scrollAutoCrop" );
    autoCrop->setToolTip ( "只裁剪能在最近记录中核对的位置，无法确认时保留原图。" );
    side->addWidget ( autoCrop );
    message = label ( "", "muted" );
    message->setWordWrap ( true );
    message->setMinimumHeight ( 34 );
    side->addWidget ( message );
    primary = button (
        "开始拼接",
        Check,
        "primary",
        [ this ]
        {
            if ( state == Selecting || state == Paused )
                start ();
            else if ( state == Live )
                pause ();
        }
    );
    const QString toggleKey = ShortcutRegistry::localKey ( "long.toggle" );
    auto          cycle     = new QShortcut (
        QKeySequence::fromString ( toggleKey.isEmpty () ? "L" : toggleKey, QKeySequence::PortableText ),
        this,
        [ this ]
        {
            if ( state == Selecting )
                return primary->click ();
            if ( !inProgress () )
                return;
            const bool resume = running ();
            pause ();
            auto prompt = new QMessageBox (
                QMessageBox::Question,
                "停止长截图",
                "清除当前长图，重新调整截图范围？",
                QMessageBox::NoButton,
                this
            );
            prompt->setAttribute ( Qt::WA_DeleteOnClose );
            prompt->setObjectName ( "scrollRestartPrompt" );
            auto reset  = prompt->addButton ( "清除并调整范围", QMessageBox::DestructiveRole );
            auto cancel = prompt->addButton ( "取消", QMessageBox::RejectRole );
            prompt->setDefaultButton ( cancel );
            prompt->setEscapeButton ( cancel );
            connect (
                prompt,
                &QDialog::finished,
                this,
                [ this, prompt, reset, resume ]
                {
                    if ( state != Paused )
                        return;
                    if ( prompt->clickedButton () != reset )
                    {
                        if ( resume )
                            start ();
                        return;
                    }
                    previous        = crop;
                    original        = frameSize;
                    join            = ScrollJoin ( chosen, autoCrop->isChecked () );
                    completed       = false;
                    reverseViewport = {};
                    scrollWarning.clear ();
                    image->display ( {}, chosen );
                    request ();
                }
            );
            prompt->open ();
        }
    );
    cycle->setAutoRepeat ( false );
    secondary = button (
        "停止并预览",
        Stop,
        "",
        [ this ]
        {
            stop ();
        }
    );
    undo = button (
        "撤销上次拼接",
        Undo,
        "",
        [ this ]
        {
            if ( running () )
                pause ();
            if ( !join.undo () )
                return;
            scrollWarning.clear ();
            refreshPreview ();
            message->setText ( "已撤销。继续前请把页面滚回匹配位置。" );
        }
    );
    side->addWidget ( primary );
    side->addWidget ( secondary );
    side->addWidget ( undo );
    side->addStretch ();
    commands    = new QWidget;
    auto output = new QGridLayout ( commands );
    output->setContentsMargins ( 0, 0, 0, 0 );
    output->addWidget (
        button (
            "复制",
            Copy,
            "",
            [ this ]
            {
                this->output ( &ScrollPage::copy );
            }
        ),
        0,
        0
    );
    output->addWidget (
        button (
            "保存",
            Save,
            "",
            [ this ]
            {
                this->output ( &ScrollPage::save );
            }
        ),
        0,
        1
    );
    auto annotate = button (
        "继续标注",
        Pen,
        "primary",
        [ this ]
        {
            this->output ( &ScrollPage::edit );
        }
    );
    const QString editKey = ShortcutRegistry::localKey ( "long.edit" );
    annotate->setShortcut (
        QKeySequence::fromString ( editKey.isEmpty () ? "E" : editKey, QKeySequence::PortableText )
    );
    output->addWidget ( annotate, 1, 0, 1, 2 );
    side->addWidget ( commands );
    restart = button (
        "重新选择画面",
        Rotate,
        "",
        [ this ]
        {
            request ();
        }
    );
    side->addWidget ( restart );
    manual = button (
        "返回手动模式",
        Back,
        "",
        [ this ]
        {
            returnToManual ();
        }
    );
    side->addWidget ( manual );
    timer.setTimerType ( Qt::PreciseTimer );
    connect ( &timer, &QTimer::timeout, this, &ScrollPage::sample );
    connect ( qApp, &QCoreApplication::aboutToQuit, this, &ScrollPage::leave );
}
ScrollPage::~ScrollPage ()
{
    release ();
}
bool ScrollPage::running () const
{
    return state == Live;
}
bool ScrollPage::inProgress () const
{
    return state == Live || state == Paused;
}
QImage ScrollPage::result () const
{
    return join.image ();
}
void ScrollPage::output ( void ( ScrollPage::*operation ) ( QImage ) )
{
    stop ();
    auto pixels = result ();
    if ( pixels.isNull () )
    {
        message->setText ( "内存不足，请撤销末段后再试。" );
        return;
    }
    ( this->*operation ) ( pixels );
}

void ScrollPage::enter ( QRect rect, QSize full, StitchAxis axis, bool cropReverse, QImage selection )
{
    frozen   = std::move ( selection );
    quick    = !frozen.isNull ();
    previous = rect;
    original = full;
    chosen   = axis;
    direction->select ( axis );
    autoCrop->setChecked ( cropReverse );
    if ( completed )
    {
        updateState ( Review );
        refreshPreview ();
    }
    else
        request ();
}
void ScrollPage::request ()
{
    release ();
    quick = !frozen.isNull ();
    updateState ( Requesting );
    if ( simulated )
    {
        prepare ( simulated () );
        return;
    }
    auto stream = new ScreenStream ( this );
    source      = stream;
    connect ( stream, &ScreenStream::ready, this, &ScrollPage::prepare );
    connect ( stream, &ScreenStream::interrupted, this, &ScrollPage::interrupted );
    const bool direct = Capture::directScreen ();
    if ( direct )
        window ()->hide ();
    else
        window ()->showMinimized ();
    QTimer::singleShot (
        quick && direct ? 0 : 200,
        stream,
        [ this, stream, direct ]
        {
            if ( source != stream || state != Requesting )
                return;
            if ( quick && direct && stream->beginSelected ( original ) )
            {
                // The selected pixels are already frozen. Start sampling just
                // the crop once the screenshot overlay has left the compositor.
                frameSize = original;
                crop      = previous;
                updateState ( Selecting );
                start ();
                return;
            }
            stream->begin ( false, original );
            if ( direct && !quick )
                window ()->show ();
        }
    );
}
void ScrollPage::prepare ( QImage frame )
{
    if ( state != Requesting )
        return;
    if ( !quick && window ()->isMinimized () )
        window ()->showNormal ();
    if ( frame.isNull () || qMin ( frame.width (), frame.height () ) < 24
         || qMax ( frame.width (), frame.height () ) < 48 )
        return interrupted ( "画面不可用或尺寸过小。" );
    frame.setDevicePixelRatio ( 1 );
    frameSize = frame.size ();
    if ( quick && original == frameSize && frame.rect ().contains ( previous ) )
    {
        crop = previous;
        updateState ( Selecting );
        start ();
        // Preserve the first live viewport as well. A fast first scroll can
        // otherwise skip past the overlap with the frozen selection.
        if ( running () )
            first = !simulated && source->capturedScreen () ? frame.copy ( crop ) : std::move ( frame );
        return;
    }
    quick  = false;
    frozen = {};
    first  = frame;
    window ()->showNormal ();
    updateState ( Selecting );
    picker->reset ( frame, original == frameSize ? previous : QRect () );
    if ( !previous.isEmpty () && original != frameSize )
        message->setText ( "共享画面尺寸已改变，请重新框选正文。" );
}
void ScrollPage::changeCrop ( QRect area )
{
    if ( state != Selecting || area.isEmpty () )
        return;
    crop = area;
    QSignalBlocker bx ( x ), by ( y ), bw ( w ), bh ( h );
    x->setRange ( 0, frameSize.width () - 1 );
    y->setRange ( 0, frameSize.height () - 1 );
    w->setRange ( 1, frameSize.width () - area.x () );
    h->setRange ( 1, frameSize.height () - area.y () );
    x->setValue ( area.x () );
    y->setValue ( area.y () );
    w->setValue ( area.width () );
    h->setValue ( area.height () );
    summary->setText ( QString ( "%1 × %2 px" ).arg ( area.width () ).arg ( area.height () ) );
    bool ok =
        chosen.span ( area.size () ) >= 24 && chosen.length ( area.size () ) >= 48 && chosen.fits ( area.size () );
    primary->setEnabled ( ok );
    message->setText (
        !ok                    ? ( chosen.horizontal () ? "横向选区至少为 48 × 24 px，且不能超过长图上限。"
                                                        : "纵向选区至少为 24 × 48 px，且不能超过长图上限。" )
        : completed            ? "开始新拼接会替换上一次自动拼接的结果。"
        : chosen.horizontal () ? "向右滚动时，请避开底部滚动条。"
                               : "按原图像素输出，可输入坐标和尺寸微调。"
    );
}
void ScrollPage::release ()
{
    timer.stop ();
    if ( ribbon )
        ribbon->hide ();
    if ( source )
    {
        source->disconnect ( this );
        source->stop ();
        source->deleteLater ();
        source = nullptr;
    }
    if ( !first.isNull () )
    {
        picker->reset ( {} );
        first = {};
    }
    join.clearPending ();
}
void ScrollPage::leave ()
{
    release ();
    frozen = {};
    quick  = false;
    state  = Dormant;
}
void ScrollPage::returnToManual ()
{
    release ();
    revealReview ();
    if ( completed && state != Review )
    {
        updateState ( Review );
        refreshPreview ();
        return;
    }
    state = Dormant;
    emit back ();
}
void ScrollPage::interrupted ( QString reason )
{
    if ( state == Requesting )
        revealReview ();
    if ( inProgress () && join.sections () )
    {
        stop ();
        message->setText ( reason.isEmpty () ? "共享已结束，已保留拼接结果。" : reason );
        return;
    }
    release ();
    if ( completed )
    {
        updateState ( Review );
        refreshPreview ();
    }
    else if ( reason.isEmpty () )
    {
        returnToManual ();
        return;
    }
    else
        updateState ( Dormant );
    if ( window ()->isMinimized () )
        window ()->showNormal ();
    message->setText ( reason );
}
void ScrollPage::revealReview ()
{
    if ( ribbon )
        ribbon->hide ();
    if ( !window ()->isVisible () || window ()->isMinimized () )
        window ()->showNormal ();
}

void ScrollPage::showRibbon ()
{
    if ( !ribbon )
    {
        // Not owned by the hidden preview window: Windows hides owned tools
        // when the owner minimizes. Never move focus away from the document.
        ribbon = std::make_unique<QWidget> (
            nullptr,
            Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus
        );
        ribbon->setObjectName ( "scrollRibbon" );
        ribbon->setAttribute ( Qt::WA_ShowWithoutActivating );
        ribbon->setAttribute ( Qt::WA_TranslucentBackground );
        auto outer = new QHBoxLayout ( ribbon.get () );
        outer->setContentsMargins ( 0, 0, 0, 0 );
        auto surface = new QWidget;
        surface->setObjectName ( "strip" );
        outer->addWidget ( surface );
        auto row = new QHBoxLayout ( surface );
        row->setContentsMargins ( 12, 6, 6, 6 );
        row->setSpacing ( 6 );
        row->addWidget ( label ( "向下滚动" ) );
        ribbonStatus = label ( "" );
        ribbonStatus->setMinimumWidth ( ribbonStatus->fontMetrics ().horizontalAdvance ( "88888 × 88888" ) );
        ribbonStatus->setAlignment ( Qt::AlignCenter );
        row->addWidget ( ribbonStatus );
        auto add = [ row ] ( QPushButton* item, int width )
        {
            item->setFixedSize ( width, 30 );
            item->setFocusPolicy ( Qt::NoFocus );
            row->addWidget ( item );
        };
#ifdef Q_OS_WIN
        if ( !simulated && source && source->capturedScreen () )
        {
            auto toggle = button ( "自动滚动", surface );
            toggle->setCheckable ( true );
            toggle->setChecked ( autoWheel->isChecked () );
            toggle->setToolTip ( "移入选区开始自动滚动，移出暂停" );
            connect ( autoWheel, &QCheckBox::toggled, toggle, &QPushButton::setChecked );
            connect (
                toggle,
                &QPushButton::clicked,
                this,
                [ this ] ( bool checked )
                {
                    autoWheel->setChecked ( checked );
                    driving = checked;
                    wheel.reset ();
                    wheelClock.restart ();
                }
            );
            add ( toggle, 72 );
        }
#endif
        add (
            button (
                "暂停",
                Pause,
                "",
                [ this ]
                {
                    pause ();
                }
            ),
            60
        );
        add (
            button (
                "完成",
                Check,
                "primary",
                [ this ]
                {
                    stop ();
                }
            ),
            64
        );
    }
    ribbonStatus->setText ( QString ( "%1 × %2" ).arg ( join.width () ).arg ( join.height () ) );
    ribbon->adjustSize ();
    QScreen* screen = source ? source->capturedScreen () : nullptr;
    if ( !screen )
        screen = window ()->screen ();
    if ( !screen )
        return;
    QRect local ( QPoint (), frameSize );
#ifdef Q_OS_WIN
    if ( !simulated && source && source->capturedScreen () )
    {
        auto desktop = DesktopCapture::matching ( screen, frameSize );
        for ( const auto& part : desktop.parts )
            if ( part.screen && desktop.local ( part.screen ).contains ( crop.center () ) )
            {
                screen = part.screen;
                break;
            }
        local = desktop.local ( screen );
    }
#endif
    const auto  scale = screen->devicePixelRatio ();
    const QRect focus (
        screen->geometry ().topLeft () + ( crop.topLeft () - local.topLeft () ) / scale,
        crop.size () / scale
    );
    const auto space = screen->availableGeometry ().adjusted ( 8, 8, -8, -8 );
    const int  width = ribbon->width (), height = ribbon->height ();
    const int  x =
        qBound ( space.left (), focus.right () - width + 1, qMax ( space.left (), space.right () - width + 1 ) );
    QPoint position ( x, space.bottom () - height + 1 );
    for (
        QPoint candidate :
        { QPoint ( x, focus.bottom () + 10 ),
            QPoint ( x, focus.top () - height - 10 ),
            QPoint ( focus.right () + 10, space.top () ),
            QPoint ( focus.left () - width - 10, space.top () ) }
    )
        if ( space.contains ( QRect ( candidate, ribbon->size () ) ) )
        {
            position = candidate;
            break;
        }
    ribbon->move ( position );
    bool excluded = simulated != nullptr;
#ifdef Q_OS_WIN
    if ( !simulated )
        excluded = SetWindowDisplayAffinity ( reinterpret_cast<HWND> ( ribbon->winId () ), WDA_EXCLUDEFROMCAPTURE );
#endif
    if ( excluded || !focus.intersects ( QRect ( position, ribbon->size () ) ) )
        ribbon->show ();
    else
        window ()->showMinimized ();
}

void ScrollPage::start ()
{
    reverseViewport = {};
    if ( state == Selecting )
    {
        join = ScrollJoin ( chosen, autoCrop->isChecked () );
        if ( !frozen.isNull () && !join.seed ( std::exchange ( frozen, {} ) ) )
            return interrupted ( "首屏尺寸无效，已保留原截图。" );
        completed = false;
        scrollWarning.clear ();
        picker->reset ( {} );
        first = {};
        image->display ( {}, chosen );
    }
    join.clearPending ();
    previousKey = 0;
    repeated    = false;
    updateState ( Live );
    if ( quick )
    {
        window ()->hide ();
        refreshPreview ();
        showRibbon ();
        message->setText ( "首屏已保存，请向下滚动。" );
    }
    else if ( minimize->isChecked () )
        window ()->showMinimized ();
    idleFrames = 0;
#ifdef Q_OS_WIN
    wheel.reset ();
    wheelClock.start ();
    driving = autoWheel->isChecked () && !simulated && source && source->capturedScreen ();
    if ( driving )
        help->setText ( "把鼠标放在要滚动的窗口选区内，移出暂停。切换窗口时停止自动滚动。" );
#endif
    timer.start ( quick ? 32 : minimize->isChecked () ? 230 : 40 );
}
void ScrollPage::finishMotion ()
{
    const auto tail = join.finishPending ();
    if ( tail == ScrollJoin::Appended || tail == ScrollJoin::Cropped )
        scrollWarning.clear ();
    else if ( tail == ScrollJoin::Uncertain )
        scrollWarning = "最后一屏重叠不足，已保留上一次匹配结果。";
}
void ScrollPage::pause ()
{
    if ( !running () )
        return;
    timer.stop ();
    finishMotion ();
    join.clearPending ();
    updateState ( Paused );
    refreshPreview ();
    if ( quick )
        revealReview ();
}
void ScrollPage::stop ()
{
    if ( !inProgress () )
        return;
    if ( running () )
        finishMotion ();
    release ();
    if ( !join.sections () )
    {
        returnToManual ();
        if ( window ()->isMinimized () )
            window ()->showNormal ();
        return;
    }
    completed = true;
    updateState ( Review );
    refreshPreview ();
    revealReview ();
}
#ifdef Q_OS_WIN
void ScrollPage::drive ( ScrollJoin::Result match )
{
    if ( !driving || !running () || !source || !join.sections () )
        return;
    if ( wheel.tick (
             source->capturedScreen (),
             frameSize,
             crop,
             join.orientation ().horizontal (),
             match,
             join.lastDelta (),
             wheelClock.elapsed ()
         ) )
        return;
    driving = false;
    autoWheel->setChecked ( false );
    pause ();
    if ( scrollWarning.isEmpty () )
        message->setText ( "已暂停自动滚动。可预览结果或继续手动滚动。" );
    if ( window ()->isMinimized () )
        emit statusChanged ( "自动滚动已暂停 · 返回查看长图" );
}
#endif
void ScrollPage::sample ()
{
    if ( !running () )
        return;
    if ( timer.interval () > 80 )
        timer.setInterval ( 40 );
    QString    error;
    const bool direct = !simulated && source->capturedScreen ();
    auto       frame  = !first.isNull () ? std::exchange ( first, {} )
                      : simulated        ? simulated ()
                      : direct           ? source->nextRegion ( crop, frameSize, error )
                                         : source->next ( error );
    if ( !error.isEmpty () )
        return interrupted ( error );
    if ( frame.isNull () || ( direct ? crop.size () : frameSize ) != frame.size () )
        return interrupted ( "共享画面尺寸变化，已结束本次拼接。" );
    // ScreenStream returns the same image when the compositor omits a
    // frame. Observe it twice for stability, then avoid further copies.
    if ( repeated && previousKey == frame.cacheKey () )
    {
        if ( idleFrames < 5 && ++idleFrames == 5 )
            timer.setInterval ( 80 );
#ifdef Q_OS_WIN
        drive ( ScrollJoin::Duplicate );
#endif
        return;
    }
    repeated            = previousKey == frame.cacheKey ();
    previousKey         = frame.cacheKey ();
    auto       selected = direct || crop == frame.rect () ? frame : frame.copy ( crop );
    const bool across   = join.orientation ().horizontal ();
    const auto match    = join.observe ( selected );
    if ( match == ScrollJoin::Reverse )
        reverseViewport = selected;
    else if ( match != ScrollJoin::Duplicate )
        reverseViewport = {};
    idleFrames         = match == ScrollJoin::Duplicate ? qMin ( 5, idleFrames + 1 ) : 0;
    const int interval = idleFrames >= 5 ? 80 : 40;
    if ( timer.interval () != interval )
        timer.setInterval ( interval );
    switch ( match )
    {
    case ScrollJoin::Waiting:
    case ScrollJoin::Duplicate:
        break;
    case ScrollJoin::First:
        message->setText ( across ? "首屏已就绪，可以开始向右滚动。" : "首屏已就绪，可以开始向下滚动。" );
        refreshPreview ();
        break;
    case ScrollJoin::Appended:
        scrollWarning.clear ();
        message->setText ( QString ( across ? "已接上 %1 列，继续向右滚动。" : "已接上 %1 行，继续向下滚动。" )
                .arg ( join.lastDelta () ) );
        refreshPreview ();
        break;
    case ScrollJoin::Uncertain:
        if ( ribbonStatus )
            ribbonStatus->setText ( "请稍向上回滚" );
        scrollWarning = across ? "未接上最后一屏。重叠不足或内容重复，请向左回滚一些再停住。"
                               : "未接上最后一屏。重叠不足或内容重复，请向上回滚一些再停住。";
        message->setText ( scrollWarning );
        emit statusChanged ( across ? "未接上最后一屏 · 请向左回滚" : "未接上最后一屏 · 请向上回滚" );
        break;
    case ScrollJoin::Reverse:
        scrollWarning.clear ();
        message->setText (
            across ? "正在回滚，已保留原图。请继续向右滚动。" : "正在回滚，已保留原图。请继续向下滚动。"
        );
        break;
    case ScrollJoin::Cropped:
        scrollWarning.clear ();
        message->setText (
            across ? "已回滚到当前位置，右侧多余内容已裁剪。" : "已回滚到当前位置，下方多余内容已裁剪。"
        );
        refreshPreview ();
        break;
    case ScrollJoin::Limit:
        interrupted ( "接近长图上限，已保留当前结果。" );
        break;
    case ScrollJoin::Resized:
        interrupted ( "选区尺寸变化，已停止共享。" );
        break;
    }
#ifdef Q_OS_WIN
    drive ( match );
#endif
}
void ScrollPage::trimAtViewport ( bool before )
{
    if ( state != Paused && state != Live && state != Review )
        return;
    if ( running () )
        pause ();
    if ( !scrollWarning.isEmpty () || !join.trimAtViewport ( before, reverseViewport ) )
    {
        message->setText ( "当前位置没有可确认的裁剪范围，已保留长图。" );
        return;
    }
    reverseViewport = {};
    refreshPreview ();
    message->setText ( before ? "已裁掉当前画面前的内容。" : "已裁掉当前画面后的内容。" );
}
void ScrollPage::updateState ( State next )
{
    state          = next;
    bool selecting = state == Selecting;
    view->setCurrentIndex ( selecting ? 1 : inProgress () || state == Review ? 2 : 0 );
    geometryBox->setVisible ( selecting );
    directionBox->setVisible ( selecting );
    autoCrop->setVisible ( selecting );
    minimize->setVisible ( selecting || state == Paused );
#ifdef Q_OS_WIN
    autoWheel->setVisible ( selecting || state == Paused );
#endif
    primary->setVisible ( selecting || inProgress () );
    primary->setEnabled ( true );
    secondary->setVisible ( inProgress () );
    undo->setVisible ( inProgress () || state == Review );
    undo->setEnabled ( join.canUndo () );
    manual->setVisible ( !inProgress () );
    manual->setText ( state == Review || state == Dormant ? "返回手动模式" : "取消选择" );
    restart->setVisible ( state == Review || state == Dormant );
    commands->setVisible ( state == Review || ( state == Paused && join.sections () > 0 ) );
    message->clear ();
    summary->clear ();
    badge->setStyleSheet ( {} );
    switch ( state )
    {
    case Requesting:
        badge->setText ( "等待授权" );
        help->setText ( "请选择要共享的窗口或屏幕。仅用于当前长截图。" );
        break;
    case Selecting:
        badge->setText ( "框选区域" );
        primary->setText ( "开始拼接" );
        primary->setIcon ( glyph ( Check, Qt::white ) );
        help->setText ( "拖动框选正文，右键恢复全画面。尽量避开滚动条、动画和悬浮控件。" );
        break;
    case Live:
#ifdef Q_OS_WIN
        if ( auto* win = window () )
            SetWindowDisplayAffinity ( reinterpret_cast<HWND> ( win->winId () ), WDA_EXCLUDEFROMCAPTURE );
#endif
        badge->setText ( "拼接中" );
        primary->setText ( "暂停拼接" );
        primary->setIcon ( glyph ( Pause, Qt::white ) );
        help->setText (
            join.orientation ().horizontal () ? "向右连续滚动，保留至少三分之一重叠。遇到重复内容时放慢。"
                                              : "向下连续滚动，保留至少三分之一重叠。避免用窗口遮住选区。"
        );
        message->setText ( "正在读取首屏…" );
        break;
    case Paused:
        badge->setText ( "已暂停" );
        message->setText ( scrollWarning );
        badge->setStyleSheet ( QString ( "background:rgba(221,151,35,32);color:%1;" ).arg ( Theme::tokens ().warning.name () ) );
        primary->setText ( "继续拼接" );
        primary->setIcon ( glyph ( Resume, Qt::white ) );
        help->setText ( "暂停时不拼接新画面，共享仍连接。停止或导出将结束共享。" );
        break;
    case Review:
#ifdef Q_OS_WIN
        if ( auto* win = window () )
            SetWindowDisplayAffinity ( reinterpret_cast<HWND> ( win->winId () ), WDA_NONE );
#endif
        badge->setText ( "拼接完成" );
        if ( !scrollWarning.isEmpty () )
            message->setText ( "最后一屏未匹配，结果仅保留到上一次可靠的接缝。" );
        help->setText ( "滚动查看长图，确认后保存或标注。" );
        break;
    case Dormant:
        badge->setText ( "未连接" );
        help->setText ( "可以重新选择共享画面，或返回手动模式。" );
        break;
    }
    primary->setToolTip ( selecting ? "开始长截图  L" : "暂停或继续会保留长图，按 L 可清除后重新框选" );
    if ( inProgress () && join.sections () )
        summary->setText (
            QString ( "%1 段   ·   %2 × %3 px" ).arg ( join.sections () ).arg ( join.width () ).arg ( join.height () )
        );
    emit statusChanged ( badge->text () + "  " + summary->text () );
}
void ScrollPage::refreshPreview ()
{
    undo->setEnabled ( join.canUndo () );
    if ( !join.sections () )
        return;
    summary->setText (
        QString ( "%1 段   ·   %2 × %3 px" ).arg ( join.sections () ).arg ( join.width () ).arg ( join.height () )
    );
    emit statusChanged ( badge->text () + "  " + summary->text () );
    if ( ribbonStatus )
        ribbonStatus->setText ( QString ( "%1 × %2" ).arg ( join.width () ).arg ( join.height () ) );
    image->display ( join.size (), join.orientation () );
}
