#include "scrollpage.h"

#include "capture.h"
#include "recorder.h"
#include "screencast.h"
#include "ui.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QPaintEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStackedWidget>
#include <QWheelEvent>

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
        auto b = new QPushButton ( across ? "横向" : "纵向" );
        b->setObjectName ( id + ( across ? "Horizontal" : "Vertical" ) );
        b->setToolTip ( across ? "向右滚动，拼接同高画面" : "向下滚动，拼接同宽画面" );
        b->setCursor ( Qt::PointingHandCursor );
        b->setAutoDefault ( false );
        b->setCheckable ( true );
        b->setFixedSize ( 67, 32 );
        b->setStyleSheet (
            "QPushButton {border-radius:10px;outline:none;font-size:13px;padding:0;color:#4c6674;}"
            "QPushButton:checked{color:#006458;background:#d8f4ec;border-color:#71cabb;font-weight:600;}"
            "QPushButton:disabled:!checked{color:#92a2aa;}"
            "QPushButton:focus{border:2px solid #0c9386;}"
        );
        QPixmap arrows ( 32, 32 );
        arrows.fill ( Qt::transparent );
        QPainter p ( &arrows );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setPen ( QPen ( QColor ( "#08766b" ), 3, Qt::SolidLine, Qt::RoundCap ) );
        p.translate ( 16, 16 );
        if ( !across )
            p.rotate ( 90 );
        p.drawLine ( -12, 0, 12, 0 );
        for ( int s : { -1, 1 } )
            for ( int t : { -1, 1 } )
                p.drawLine ( s * 12, 0, s * 6, t * 6 );
        p.end ();
        arrows.setDevicePixelRatio ( 2 );
        b->setIcon ( QIcon ( arrows ) );
        b->setIconSize ( { 15, 15 } );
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
    area->setStyleSheet (
        "QScrollArea{background:#e0e8ee;border-radius:14px;}"
        "QScrollBar:horizontal{background:transparent;height:10px;}"
        "QScrollBar::handle:horizontal{background:#95adb6;min-width:26px;border-radius:5px;}"
        "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal{width:0;}"
    );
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
        p.setPen ( QPen ( QColor ( "#12c49c" ), 2 ) );
        p.drawRect ( active );
    }
    if ( content.size () < 2 )
        return;
    int        pos = qRound ( ( axis.length ( canvas ) - content.last ().length ( axis ) ) * factor );
    const auto a   = axis.offset ( pos ),
               b   = a + ( axis.horizontal () ? QPoint ( 0, height () ) : QPoint ( width (), 0 ) );
    p.setPen ( QPen ( QColor ( 250, 255, 255, 185 ), 2 ) );
    p.drawLine ( a, b );
    p.setPen ( QPen ( QColor ( "#007f75" ), 1, Qt::DashLine ) );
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
    wait->setStyleSheet ( "background:#e2ecf0;border-radius:15px;" );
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
    top->addWidget ( badge );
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
    output->addWidget (
        button (
            "继续标注",
            Pen,
            "primary",
            [ this ]
            {
                this->output ( &ScrollPage::edit );
            }
        ),
        1,
        0,
        1,
        2
    );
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

void ScrollPage::enter ( QRect rect, QSize full, StitchAxis axis, bool cropReverse )
{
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
        200,
        stream,
        [ this, stream, direct ]
        {
            if ( source != stream || state != Requesting )
                return;
            stream->begin ( false );
            if ( direct )
                window ()->show ();
        }
    );
}
void ScrollPage::prepare ( QImage frame )
{
    if ( state != Requesting )
        return;
    if ( window ()->isMinimized () )
        window ()->showNormal ();
    if ( frame.isNull () || qMin ( frame.width (), frame.height () ) < 24
         || qMax ( frame.width (), frame.height () ) < 48 )
        return interrupted ( "画面不可用或尺寸过小。" );
    frame.setDevicePixelRatio ( 1 );
    first     = frame;
    frameSize = frame.size ();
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
    state = Dormant;
}
void ScrollPage::returnToManual ()
{
    release ();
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
    if ( state == Requesting && window ()->isMinimized () )
        window ()->showNormal ();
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
void ScrollPage::start ()
{
    if ( state == Selecting )
    {
        join      = ScrollJoin ( chosen, autoCrop->isChecked () );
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
    if ( minimize->isChecked () )
        window ()->showMinimized ();
    idleFrames = 0;
#ifdef Q_OS_WIN
    wheel.reset ();
    wheelClock.start ();
    driving = autoWheel->isChecked () && !simulated && source && source->capturedScreen ();
    if ( driving )
        help->setText ( "把鼠标放在要滚动的窗口选区内，移出暂停。切换窗口时停止自动滚动。" );
#endif
    timer.start ( minimize->isChecked () ? 230 : 40 );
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
    if ( window ()->isMinimized () )
        window ()->showNormal ();
}
#ifdef Q_OS_WIN
void ScrollPage::drive ( ScrollJoin::Result match )
{
    if ( !driving || !running () || !source || !join.sections () )
        return;
    if ( wheel.tick ( source->capturedScreen (), frameSize, crop, join.orientation ().horizontal (),
             match, join.lastDelta (), wheelClock.elapsed () ) )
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
    QString error;
    const bool direct = !simulated && source->capturedScreen ();
    auto frame = simulated ? simulated () : direct ? source->nextRegion ( crop, frameSize, error ) : source->next ( error );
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
    const auto match = join.observe ( selected );
    idleFrames = match == ScrollJoin::Duplicate ? qMin ( 5, idleFrames + 1 ) : 0;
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
        badge->setStyleSheet ( "background:#fff0cc;color:#875609;" );
        primary->setText ( "继续拼接" );
        primary->setIcon ( glyph ( Resume, Qt::white ) );
        help->setText ( "暂停时不拼接新画面，共享仍连接。停止或导出将结束共享。" );
        break;
    case Review:
        badge->setText ( "共享已结束" );
        if ( !scrollWarning.isEmpty () )
            message->setText ( "最后一屏未匹配，结果仅保留到上一次可靠的接缝。" );
        help->setText ( "滚动预览完整长图，可撤销末次拼接，再保存或标注。" );
        break;
    case Dormant:
        badge->setText ( "未连接" );
        help->setText ( "可以重新选择共享画面，或返回手动模式。" );
        break;
    }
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
    image->display ( join.size (), join.orientation () );
}
