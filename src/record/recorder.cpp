#include "recorder.h"

#include "capture.h"
#include "profile.h"
#include "quickfile.h"
#include "screencast.h"
#include "theme.h"
#include "ui.h"
#include "video.h"
#include "videoreplay.h"

#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QProgressBar>
#include <QScreen>
#include <QShortcut>
#include <QStandardPaths>
#include <QUrl>
#include <QWheelEvent>
#ifdef Q_OS_WIN
#include "audio_win.h"

#include <dwmapi.h>
#include <qt_windows.h>
#endif
#if defined( Q_OS_LINUX ) && defined( ASTRASHOT_HAVE_PULSE )
#include <pulse/pulseaudio.h>
#include <QSysInfo>
#endif

namespace
{
#if defined( Q_OS_LINUX ) && defined( ASTRASHOT_HAVE_PULSE )
// Drive libpulse from the existing Qt timer without a worker, blocking read
// or long-lived connection. Only an explicit non-silent start connects.
class PulseInput final : public RecordingAudio
{
    pa_mainloop* loop    = nullptr;
    pa_context*  context = nullptr;
    pa_stream*   stream  = nullptr;
    Source       kind    = Source::Silent;
    QByteArray   device;
    uint32_t     index = PA_INVALID_INDEX;
    QString      failure;
    bool         querying   = false;
    qint64       lastPacket = 0;
    void         check ( pa_operation* op )
    {
        if ( op )
            pa_operation_unref ( op );
        else
            failure = "无法查询声音设备。";
    }
    static void sourceInfo ( pa_context* c, const pa_source_info* info, int end, void* ptr )
    {
        auto& self = *static_cast<PulseInput*> ( ptr );
        if ( end > 0 )
            return;
        if ( !info || !info->name || self.stream
             || ( ( info->monitor_of_sink != PA_INVALID_INDEX ) != ( self.kind == Source::System ) )
             || ( !self.device.isEmpty () && self.device != info->name ) )
        {
            self.failure = "所选声音来源不可用，未切换到其他设备。";
            return;
        }
        self.device = info->name;
        self.index  = info->index;
        const pa_sample_spec spec{ PA_SAMPLE_S16LE, 48000, 2 };
        self.stream = pa_stream_new ( c, "AstraShot recording", &spec, nullptr );
        // 20 ms packets, at most half a second queued by the server.
        const pa_buffer_attr attr{ 96000, UINT32_MAX, UINT32_MAX, UINT32_MAX, 3840 };
        const auto           flags = pa_stream_flags_t ( PA_STREAM_DONT_MOVE | PA_STREAM_ADJUST_LATENCY );
        if ( !self.stream || pa_stream_connect_record ( self.stream, self.device.constData (), &attr, flags ) < 0 )
            self.failure = "无法打开所选声音设备。";
    }
    static void sinkInfo ( pa_context* c, const pa_sink_info* info, int end, void* ptr )
    {
        auto& self = *static_cast<PulseInput*> ( ptr );
        if ( end > 0 )
            return;
        if ( !info || !info->monitor_source_name || !*info->monitor_source_name )
        {
            self.failure = "默认输出没有可用的监听源。";
            return;
        }
        self.check ( pa_context_get_source_info_by_name ( c, info->monitor_source_name, sourceInfo, ptr ) );
    }
    static void serverInfo ( pa_context* c, const pa_server_info* info, void* ptr )
    {
        auto& self = *static_cast<PulseInput*> ( ptr );
        if ( info && self.kind == Source::System && info->default_sink_name && *info->default_sink_name )
            self.check ( pa_context_get_sink_info_by_name ( c, info->default_sink_name, sinkInfo, ptr ) );
        else if ( info && self.kind == Source::Microphone && info->default_source_name && *info->default_source_name )
            self.check ( pa_context_get_source_info_by_name ( c, info->default_source_name, sourceInfo, ptr ) );
        else
            self.failure = "没有可用的默认声音设备。";
    }

public:
    ~PulseInput () override
    {
        stop ();
    }
    bool start ( Source source, QString& error ) override
    {
        const auto runtime = qgetenv ( "XDG_RUNTIME_DIR" );
        if ( source == Source::Silent || !runtime.startsWith ( '/' ) || runtime.contains ( ' ' ) )
        {
            error = "无法定位本地声音服务。";
            return false;
        }
        kind       = source;
        querying   = false;
        lastPacket = 0;
        failure.clear ();
        loop = pa_mainloop_new ();
        if ( loop )
            context = pa_context_new ( pa_mainloop_get_api ( loop ), "AstraShot" );
        const QByteArray server = "unix:" + runtime + "/pulse/native";
        if ( !context || pa_context_connect ( context, server.constData (), PA_CONTEXT_NOAUTOSPAWN, nullptr ) < 0 )
        {
            error = "无法连接本地 PipeWire Pulse 或 PulseAudio 服务。";
            stop ();
            return false;
        }
        return true;
    }
    bool awaitingSamples () const override
    {
        return lastPacket == 0;
    }
    QByteArray read ( qint64 segmentNs, QString& error ) override
    {
        QByteArray result;
        for ( int i = 0; i < 24; ++i )
        {
            const int n = pa_mainloop_iterate ( loop, 0, nullptr );
            if ( n < 0 )
                failure = "声音服务已断开。";
            if ( n <= 0 || !failure.isEmpty () )
                break;
        }
        if ( !PA_CONTEXT_IS_GOOD ( pa_context_get_state ( context ) ) )
            failure = "无法连接本地声音服务。";
        if ( !failure.isEmpty () )
        {
            error = failure;
            return {};
        }
        if ( !querying && pa_context_get_state ( context ) == PA_CONTEXT_READY )
        {
            querying = true;
            // Resume the same device, never a newly selected system default.
            if ( device.isEmpty () )
                check ( pa_context_get_server_info ( context, serverInfo, this ) );
            else
                check ( pa_context_get_source_info_by_name ( context, device.constData (), sourceInfo, this ) );
        }
        if ( stream && !PA_STREAM_IS_GOOD ( pa_stream_get_state ( stream ) ) )
            failure = "声音设备已断开。";
        if ( stream && pa_stream_get_state ( stream ) == PA_STREAM_READY )
        {
            if ( pa_stream_get_device_index ( stream ) != index )
            {
                error = "声音设备已变化，已停止采音。";
                return {};
            }
            // Peek may return a hole. Keep it silent without shifting later sound.
            while ( result.size () < 96000 )
            {
                const void* bytes = nullptr;
                size_t      size  = 0;
                if ( pa_stream_peek ( stream, &bytes, &size ) < 0 || size > 96000 )
                {
                    failure = "读取声音数据失败。";
                    break;
                }
                if ( !size )
                    break;
                if ( bytes )
                    result.append ( static_cast<const char*> ( bytes ), qsizetype ( size ) );
                else
                    result.append ( qsizetype ( size ), '\0' );
                if ( pa_stream_drop ( stream ) < 0 )
                {
                    failure = "声音流已中断。";
                    break;
                }
            }
        }
        if ( !result.isEmpty () )
            lastPacket = qMax<qint64> ( 1, segmentNs );
        if ( segmentNs - lastPacket > 4000000000LL && failure.isEmpty () )
            failure = "未收到声音数据，请检查默认设备和权限。";
        error = failure;
        return result;
    }
    void stop () override
    {
        if ( stream )
        {
            pa_stream_disconnect ( stream );
            pa_stream_unref ( stream );
            stream = nullptr;
        }
        if ( context )
        {
            pa_context_disconnect ( context );
            pa_context_unref ( context );
            context = nullptr;
        }
        if ( loop )
        {
            pa_mainloop_free ( loop );
            loop = nullptr;
        }
    }
};
#endif
bool nativeSoundAvailable ()
{
#if defined( Q_OS_WIN )
    return QGuiApplication::platformName () == "windows";
#elif defined( Q_OS_LINUX ) && defined( ASTRASHOT_HAVE_PULSE )
    const auto platform = QGuiApplication::platformName ();
    const auto desktop  = qEnvironmentVariable ( "XDG_CURRENT_DESKTOP" ).split ( ':' );
    return QSysInfo::productType () == "debian" && QSysInfo::productVersion ().section ( '.', 0, 0 ) == "13"
        && ( desktop.contains ( "KDE", Qt::CaseInsensitive ) || qgetenv ( "KDE_FULL_SESSION" ) == "true" )
        && ( platform == "xcb" || platform.startsWith ( "wayland" ) );
#else
    return false;
#endif
}
} // namespace

RegionPreview::RegionPreview ( QWidget* parent )
    : QWidget ( parent )
{
    setMinimumSize ( 290, 148 );
    setCursor ( Qt::CrossCursor );
    setAccessibleName ( "在预览画面上拖动框选录制区域" );
}
void RegionPreview::reset ( QImage frame, QRect region )
{
    image    = std::move ( frame );
    selected = ( !region.isEmpty () && image.rect ().contains ( region ) ) ? region : image.rect ();
    dragging = false;
    update ();
    emit changed ( selected );
}
QRectF RegionPreview::viewport () const
{
    if ( image.isNull () )
        return {};
    const auto size = QSizeF ( image.size () ).scaled ( QSizeF ( width () - 12, height () - 12 ), Qt::KeepAspectRatio );
    return { ( width () - size.width () ) / 2, ( height () - size.height () ) / 2, size.width (), size.height () };
}
QPoint RegionPreview::mapPosition ( QPointF pos ) const
{
    auto r = viewport ();
    return {
        qBound ( 0, qFloor ( ( pos.x () - r.left () ) * image.width () / r.width () ), image.width () - 1 ),
        qBound ( 0, qFloor ( ( pos.y () - r.top () ) * image.height () / r.height () ), image.height () - 1 )
    };
}
void RegionPreview::mousePressEvent ( QMouseEvent* e )
{
    if ( image.isNull () )
        return;
    if ( e->button () == Qt::RightButton )
    {
        reset ( image );
        return;
    }
    if ( e->button () != Qt::LeftButton || !viewport ().contains ( e->position () ) )
        return;
    dragging = true;
    anchor   = mapPosition ( e->position () );
    mouseMoveEvent ( e );
}
void RegionPreview::mouseMoveEvent ( QMouseEvent* e )
{
    if ( !dragging )
        return;
    auto p   = mapPosition ( e->position () );
    selected = QRect (
        QPoint ( qMin ( p.x (), anchor.x () ), qMin ( p.y (), anchor.y () ) ),
        QPoint ( qMax ( p.x (), anchor.x () ), qMax ( p.y (), anchor.y () ) )
    );
    update ();
    emit changed ( selected );
}
void RegionPreview::mouseReleaseEvent ( QMouseEvent* e )
{
    if ( !dragging )
        return;
    mouseMoveEvent ( e );
    dragging = false;
    if ( selected.width () < 2 || selected.height () < 2 )
        reset ( image );
}
void RegionPreview::paintEvent ( QPaintEvent* )
{
    QPainter p ( this );
    p.setRenderHints ( QPainter::Antialiasing | QPainter::SmoothPixmapTransform );
    p.setPen ( Qt::NoPen );
    p.setBrush ( QColor ( "#121417" ) );
    p.drawRoundedRect ( rect (), 10, 10 );
    if ( image.isNull () )
        return;
    auto r = viewport ();
    p.drawImage ( r, image );
    qreal        scale = r.width () / image.width ();
    QRectF       box ( r.topLeft () + QPointF ( selected.topLeft () ) * scale, QSizeF ( selected.size () ) * scale );
    QPainterPath mask;
    mask.addRect ( r );
    mask.addRect ( box );
    p.fillPath ( mask, Theme::maskColor () );
    p.setPen ( QPen ( Theme::accentColor (), 2 ) );
    p.setBrush ( Qt::NoBrush );
    p.drawRect ( box );
    p.setBrush ( Qt::white );
    for ( auto pos : { box.topLeft (), box.topRight (), box.bottomLeft (), box.bottomRight () } )
        p.drawEllipse ( pos, 3.5, 3.5 );
}

namespace
{
constexpr qint64 second = 1000000000LL;
QString          duration ( qint64 ms, bool precise = false )
{
    auto text =
        QString ( "%1:%2" ).arg ( ms / 60000, 2, 10, QChar ( '0' ) ).arg ( ( ms / 1000 ) % 60, 2, 10, QChar ( '0' ) );
    if ( precise )
        text += QString ( ".%1" ).arg ( ( ms % 1000 ) / 10, 2, 10, QChar ( '0' ) );
    return text;
}
class Choice final : public QComboBox
{
public:
    Choice ( QString id, QString title, QHBoxLayout* row )
    {
        setObjectName ( id );
        setAccessibleName ( title );
        auto cell = new QVBoxLayout;
        cell->setSpacing ( 4 );
        auto name = label ( title, "muted" );
        name->setBuddy ( this );
        cell->addWidget ( name );
        cell->addWidget ( this );
        row->addLayout ( cell, 1 );
        setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Fixed );
        setSizeAdjustPolicy ( QComboBox::AdjustToMinimumContentsLengthWithIcon );
        setMinimumContentsLength ( 4 );
        setMinimumWidth ( 98 );
        setCursor ( Qt::PointingHandCursor );
        setStyleSheet ( QString (
            "QComboBox:hover,QComboBox:focus{border-color:%1;}"
            "QComboBox:disabled{color:%2;background:%3;border-color:%4;}"
        )
                .arg (
                    Theme::accentColor ().name (),
                    Theme::tokens ().textMuted.name (),
                    Theme::tokens ().surfaceBg.name (),
                    Theme::tokens ().border.name ( QColor::HexArgb )
                ) );
    }

protected:
    void wheelEvent ( QWheelEvent* e ) override
    {
        // Scrolling over a closed selector must not opt anyone into audio.
        if ( objectName () == "videoAudio" )
        {
            e->ignore ();
            return;
        }
        QComboBox::wheelEvent ( e );
    }
};
} // namespace
Recorder::Recorder ( QRect crop, QSize source, FrameSource provider, std::unique_ptr<RecordingAudio> simulated )
    : input ( provider ? std::move ( simulated ) : nullptr )
    , synthetic ( std::move ( provider ) )
    , initial ( crop )
    , original ( source )
{
    setAttribute ( Qt::WA_DeleteOnClose );
    setWindowTitle ( "AstraShot · 录屏" );
    setWindowFlag ( Qt::WindowMinimizeButtonHint );
    auto layout = new QVBoxLayout ( this );
    layout->setContentsMargins ( 18, 16, 18, 16 );
    layout->setSpacing ( 13 );
    auto header = new QHBoxLayout;
    heading     = label ( "录屏", "title" );
    badge       = label ( "仅画面", "badge" );
    header->addWidget ( heading );
    header->addStretch ();
    header->addWidget ( badge, 0, Qt::AlignVCenter );
    header->addWidget ( actionButton (
        Minus,
        "最小化控制窗",
        [ this ]
        {
            showMinimized ();
        }
    ) );
    layout->addLayout ( header );

    intro = new QFrame;
    intro->setObjectName ( "recordIntro" );
    auto card = new QHBoxLayout ( intro );
    card->setContentsMargins ( 16, 18, 14, 18 );
    card->setSpacing ( 12 );
    auto icon = label ( "", "recordSymbol" );
    icon->setFixedSize ( 44, 44 );
    icon->setAlignment ( Qt::AlignCenter );
    icon->setPixmap ( Icons::pixmap ( Record, { 27, 27 }, devicePixelRatioF (), Theme::tokens ().danger ) );
    card->addWidget ( icon );
    auto info = new QVBoxLayout;
    info->setSpacing ( 4 );
    info->addWidget ( label ( "选好画面，再开始录制", "section" ) );
    auto sourceHint = label (
        synthetic                ? "测试图像 · 不访问桌面"
        : Capture::usesPortal () ? "由 KDE 选择共享的屏幕或窗口"
                                 : "使用鼠标所在的屏幕",
        "muted"
    );
    info->addWidget ( sourceHint );
    card->addLayout ( info, 1 );
    auto open = button (
        "打开本地录屏",
        Open,
        "",
        [ this ]
        {
            VideoReplay::openLocal ( this, PixProfile::values () );
        }
    );
    open->setAutoDefault ( false );
    open->setObjectName ( "recordOpen" );
    open->setIcon ( glyph ( Open, Theme::tokens ().accentInk ) );
    card->addWidget ( open );
    layout->addWidget ( intro );

    preview = new RegionPreview;
    layout->addWidget ( preview, 1 );
    connect (
        preview,
        &RegionPreview::changed,
        this,
        [ this ] ( QRect area )
        {
            region = area;
            updateInfo ();
        }
    );
    auto summary = new QHBoxLayout;
    sizeText     = label ( "", "muted" );
    sizeText->setWordWrap ( true );
    summary->addWidget ( sizeText, 1 );
    sourceInfo = button ( "无声" );
    sourceInfo->setAutoDefault ( false );
    sourceInfo->setObjectName ( "recordingAudioInfo" );
    sourceInfo->setCursor ( Qt::PointingHandCursor );
    sourceInfo->setToolTip ( "选择后才开始采音。切回无声会断开音源，保留已经录下的声音。" );
    sourceInfo->setStyleSheet ( "QPushButton{padding:5px 18px 5px 10px;}" );
    all = button (
        "全画面",
        Focus,
        "",
        [ this ]
        {
            preview->selectAll ();
        }
    );
    all->setStyleSheet ( "QPushButton{padding:5px 10px;}" );
    summary->addWidget ( all );
    layout->addLayout ( summary );
    options       = new QWidget;
    auto settings = new QVBoxLayout ( options );
    settings->setContentsMargins ( 0, 0, 0, 0 );
    settings->setSpacing ( 12 );
    auto secondRow = new QHBoxLayout, last = new QHBoxLayout;
    for ( auto row : { secondRow, last } )
    {
        row->setSpacing ( 10 );
        settings->addLayout ( row );
    }
    length = new Choice ( "videoLength", "录制上限", secondRow );
    for ( int n : { 1, 3, 5, 15, 30 } )
        length->addItem ( QString ( "%1 分钟" ).arg ( n ), 60 * n );
    delay = new Choice ( "videoDelay", "开始倒计时", secondRow );
    sound = new Choice ( "videoAudio", "声音 · 仅本次", secondRow );
    sound->addItem ( "无声", int ( Source::Silent ) );
    sound->addItem ( "系统声音", int ( Source::System ) );
    sound->addItem ( "麦克风", int ( Source::Microphone ) );
    sound->setEnabled ( synthetic ? bool ( input ) : nativeSoundAvailable () );
    sound->setToolTip ( sound->isEnabled () ? "每次录制结束后恢复无声。" : "当前环境仅支持无声录制。" );
    auto sourceMenu = new QMenu ( sourceInfo );
    sourceInfo->setMenu ( sourceMenu );
    for ( int i = 0; i < sound->count (); ++i )
    {
        const auto source = Source ( sound->itemData ( i ).toInt () );
        auto       item   = sourceMenu->addAction ( sound->itemText ( i ) );
        item->setCheckable ( true );
        connect (
            sourceMenu,
            &QMenu::aboutToShow,
            item,
            [ this, item, source ]
            {
                item->setChecked ( selected == source );
                item->setEnabled ( source == Source::Silent || recorded == Source::Silent || source == recorded );
            }
        );
        connect (
            item,
            &QAction::triggered,
            this,
            [ this, source ]
            {
                setAudioSource ( source );
            }
        );
    }
    mode = new Choice ( "recordMode", "录制模式", last );
    mode->addItems ( { "普通 · 录完回放", "快速 · 直接保存" } );
    mode->setCurrentIndex ( PixProfile::values ().value ( "Save.QuickRecording.enable" ).toBool () ? 1 : 0 );
    mode->setToolTip ( "普通模式可以回放 MP4、调节音轨和添加按键提示。快速模式直接保存原片。" );
    toolbar = new Choice ( "recordToolbar", "录制时的控制窗", last );
    toolbar->addItem ( "重叠时询问", "ask" );
    toolbar->addItem ( "始终显示", "show" );
    toolbar->addItem ( "从录屏中隐藏", "hide" );
    const auto display = PixProfile::values ()
                             .value ( "Screenshot.Dynamic Screenshot.PixMovie.record.recordToolbarDisplayType" )
                             .toInt ();
    toolbar->setCurrentIndex ( toolbar->findData ( display == 2 ? "hide" : display == 1 ? "show" : "ask" ) );
    toolbar->setToolTip ( "隐藏时尽量让控制窗保持可见，并从录屏中排除。系统不支持时将自动最小化。" );
    connect ( sound, &QComboBox::currentIndexChanged, this, &Recorder::updateInfo );
    soundTimer.setInterval ( 15 );
    soundTimer.setTimerType ( Qt::PreciseTimer );
    connect ( &soundTimer, &QTimer::timeout, this, &Recorder::pollInput );
    delay->addItem ( "3 秒", 3 );
    delay->addItem ( "5 秒", 5 );
    delay->addItem ( "立即", 0 );
    for ( int n : { 1, 2, 10 } )
        delay->addItem ( QString ( "%1 秒" ).arg ( n ), n );
    layout->addWidget ( options );
    progress = new QProgressBar;
    progress->setRange ( 0, 1000 );
    progress->setTextVisible ( false );
    progress->setFixedHeight ( 5 );
    layout->addWidget ( progress );
    explanation = label ( "", "hint" );
    explanation->setWordWrap ( true );
    layout->addWidget ( explanation );
    detail = label ( "", "muted" );
    detail->setWordWrap ( true );
    detail->setStyleSheet ( QString ( "color:%1;" ).arg ( Theme::tokens ().danger.name () ) );
    layout->addWidget ( detail );
    auto controls = new QHBoxLayout;
    cancel        = button (
        "取消",
        Close,
        "",
        [ this ]
        {
            reject ();
        }
    );
    cancel->setObjectName ( "cancelRecord" );
    secondary = button (
        "暂停",
        Pause,
        "",
        [ this ]
        {
            if ( stage == Recording || stage == Paused )
                pause ();
            else if ( stage == Preview )
            {
                reset ();
                choose ();
            }
            else if ( stage == Saved )
                reset ();
            else if ( stage == Ready && directSelection && quick )
                saveOriginal ();
        }
    );
    primary = button (
        "",
        Record,
        "primary",
        [ this ]
        {
            action ();
        }
    );
    primary->setMinimumWidth ( 112 );
    controls->setSpacing ( 8 );
    controls->addWidget ( cancel );
    controls->addWidget ( sourceInfo );
    controls->addStretch ();
    controls->addWidget ( secondary );
    controls->addWidget ( primary );
    layout->addLayout ( controls );
    connect (
        &timer,
        &QTimer::timeout,
        this,
        [ this ]
        {
            process ();
        }
    );
    timer.setTimerType ( Qt::PreciseTimer );
    new QShortcut (
        QKeySequence ( "Ctrl+Return" ),
        this,
        [ this ]
        {
            if ( isRecording () )
                stop ();
        }
    );
    pauseKey = new QShortcut (
        QKeySequence ( Qt::Key_Space ),
        this,
        [ this ]
        {
            pause ();
        }
    );
    pauseKey->setAutoRepeat ( false );
    captureFps = PixProfile::value ( "PixMovie.record.fps", captureFps ).toInt ( captureFps );
    directSelection =
        initial.width () >= 2 && initial.height () >= 2 && QRect ( QPoint (), original ).contains ( initial );
    setStage ( directSelection ? Waiting : Idle );
}
Recorder::~Recorder ()
{
    cleanup ();
}

void Recorder::showEvent ( QShowEvent* event )
{
    QDialog::showEvent ( event );
    if ( directSelection && stage == Waiting && !stream )
        QTimer::singleShot (
            0,
            this,
            [ this ]
            {
                if ( isVisible () && stage == Waiting && !stream )
                    choose ();
            }
        );
}
void Recorder::startSelection ()
{
    if ( stage == Idle )
    {
        show ();
        return;
    }
    if ( !directSelection || stage != Waiting || stream )
        return;
    setAttribute ( Qt::WA_ShowWithoutActivating );
    choose ();
}
void Recorder::updateInfo ()
{
    if ( !region.isEmpty () )
    {
        QString text = QString ( "%1  %2×%3" )
                           .arg ( region.size () == frameSize ? "全画面" : "选区" )
                           .arg ( region.width () )
                           .arg ( region.height () );
        sizeText->setText ( text + " px" );
    }
    if ( stage == Idle || stage == Preview )
    {
        const auto choice = Source ( sound->currentData ().toInt () );
        if ( stage == Idle )
            badge->setText ( choice == Source::Silent ? "仅画面" : "仅本次 · " + sound->currentText () );
        if ( choice != Source::Silent )
        {
            explanation->setText (
                choice == Source::System ? "开始后将录制默认输出的全部声音，包括其他应用和通知。"
                                         : "开始后将录制默认输入设备的声音。暂停时会断开麦克风。"
            );
            return;
        }
        if ( stage == Preview )
        {
            explanation->setText ( "拖动框选，右键恢复全画面。可在下方设置控制窗是否出现在视频中。" );
            return;
        }
    }
    if ( stage == Idle )
        explanation->setText ( "录完后可选择导出格式、帧率和分辨率。" );
}
bool Recorder::isRecording () const
{
    return stage == Recording || stage == Paused || ( stage == Connecting && elapsed > 0 );
}
void Recorder::setStage ( Stage s )
{
    stage              = s;
    const bool active  = s == Recording || s == Paused;
    const bool compact = active || s == Connecting || s == Countdown || s == Finishing;
    intro->setVisible ( s == Idle );
    preview->setVisible ( s == Preview );
    if ( replay )
        replay->setVisible ( s == Ready );
    options->setVisible ( s == Idle || s == Preview );
    sizeText->setVisible ( s == Preview || ( active && !directSelection ) );
    sourceInfo->setVisible ( active && sound->isEnabled () );
    sourceInfo->setEnabled ( s == Recording );
    sourceInfo->setText ( soundLabel () );
    explanation->setVisible ( !directSelection || !active );
    progress->setVisible ( active );
    pauseKey->setEnabled ( active );
    cancel->setVisible ( s != Finishing );
    all->setVisible ( s == Preview );
    detail->setText ( warning );
    detail->setVisible ( !warning.isEmpty () );
    secondary->setVisible ( s == Preview || active || s == Saved || ( s == Ready && directSelection && quick ) );
    secondary->setIcon ( glyph ( s == Paused ? Resume : s == Recording ? Pause : s == Preview ? Rotate : Record ) );
    secondary->setText ( s == Paused ? "继续" : s == Recording ? "暂停" : s == Preview ? "重新选择" : "再录一段" );
    if ( s == Ready && directSelection && quick )
    {
        secondary->setText ( "快速保存原片" );
        secondary->setIcon ( glyph ( Save ) );
    }
    cancel->setText ( s == Ready ? "丢弃" : s == Saved ? "关闭" : "取消" );
    primary->setVisible ( s != Waiting && s != Finishing && s != Countdown && ( s != Connecting || elapsed > 0 ) );
    heading->setText ( "录屏" );
    badge->setStyleSheet ( {} );
    auto accept = [ & ] ( QString title, Icon shape )
    {
        primary->setText ( title );
        primary->setIcon ( glyph ( shape, Qt::white ) );
    };
    switch ( s )
    {
    case Idle:
        badge->setText ( "仅画面" );
        updateInfo ();
        accept ( "选择画面", Focus );
        break;
    case Waiting:
        badge->setText ( "等待画面" );
        explanation->setText (
            directSelection && !Capture::usesPortal () ? "正在准备选区…"
                                                       : "正在连接视频源。请在系统授权窗口中选择要共享的画面。"
        );
        break;
    case Preview:
        badge->setText ( "预览中 · 未录制" );
        updateInfo ();
        accept ( "开始录制", Record );
        break;
    case Countdown:
        heading->setText ( "准备录制" );
        badge->setText ( QString::number ( delay->currentData ().toInt () ) + " 秒" );
        explanation->setText ( soundLabel () + "   ·   倒计时结束后开始录制。" );
        break;
    case Connecting:
        heading->setText ( "正在连接" );
        badge->setText ( soundLabel () );
        explanation->setText ( "声音就绪后开始计时。" );
        accept ( "停止录制", Stop );
        break;
    case Recording:
    case Paused:
        heading->setText ( s == Paused ? "已暂停" : "正在录制" );
        badge->setText ( duration ( elapsed / 1000000, s == Paused ) + " / " + duration ( limit / 1000000 ) );
        sizeText->setText ( QString ( "%1   ·   %2 × %3 px   ·   %4 fps   ·   %5" )
                .arg ( video->suffix ().toUpper () )
                .arg ( video->size ().width () )
                .arg ( video->size ().height () )
                .arg ( video->rate () )
                .arg ( soundLabel () ) );
        progress->setStyleSheet ( QString (
            "QProgressBar{background:%1;border:none;border-radius:2px;}"
            "QProgressBar::chunk{background:%2;border-radius:2px;}"
        )
                .arg (
                    Theme::tokens ().pressedBg.name (),
                    s == Paused ? Theme::tokens ().warning.name () : Theme::tokens ().accent.name ()
                ) );
        progress->setValue ( int ( elapsed * 1000 / limit ) );
        badge->setStyleSheet ( QString ( "background:%1;color:%2;font-weight:600;" )
                .arg ( s == Paused ? QStringLiteral ( "rgba(221,151,35,32)" )
                                   : Theme::tokens ().dangerSoft.name ( QColor::HexArgb ),
                       s == Paused ? Theme::tokens ().warning.name () : Theme::tokens ().danger.name () ) );
        explanation->setText (
            s == Paused ? ( selected == Source::Silent ? "共享仍连接，暂停期间不采样。按空格继续录制。"
                                                       : "已断开采音，屏幕共享仍连接。按空格继续录制。" )
                        : "空格 暂停   ·   Ctrl+Enter 停止   ·   Esc 取消"
        );
        accept ( "停止录制", Stop );
        break;
    case Finishing:
        heading->setText ( "正在生成文件" );
        badge->setText ( "已停止" );
        explanation->setText ( "共享已结束，正在完成本地编码。" );
        break;
    case Ready:
    case Saved:
        heading->setText ( s == Ready ? ( replay ? "录屏回放" : "录制完成" ) : "文件已保存" );
        badge->setText (
            ( s == Saved ? QFileInfo ( saved ).suffix () : video->suffix () ).toUpper () + "  ·  "
            + duration ( 1000LL * video->count () / video->rate (), true )
        );
        explanation->setText (
            s == Saved ? QDir::toNativeSeparators ( saved )
                       : QString ( "%1 × %2 px   ·   %3 fps   ·   %4 帧   ·   %5" )
                             .arg ( video->size ().width () )
                             .arg ( video->size ().height () )
                             .arg ( video->rate () )
                             .arg ( video->count () )
                             .arg (
                                 video->hasAudio () ? sound->itemText ( sound->findData ( int ( recorded ) ) )
                                                    : QString ( "无音频" )
                             )
        );
        if ( s == Ready )
            accept ( replay ? "导出录屏" : "保存文件", Save );
        else
            accept ( "打开文件", Open );
        break;
    }
    setWindowTitle ( heading->text () + "   " + badge->text () + " · AstraShot" );
    emit statusChanged (
        heading->text () + "  " + badge->text ()
        + ( active && selected != Source::Silent ? "  " + soundLabel () : QString () )
    );
    layout ()->activate ();
    const int width = s == Ready && replay                           ? 748
                    : s == Preview                                   ? 620
                    : compact || ( directSelection && s == Waiting ) ? 396
                                                                     : 514;
    const int height =
        layout ()->hasHeightForWidth () ? layout ()->totalHeightForWidth ( width ) : layout ()->sizeHint ().height ();
    resize ( width, ( s == Ready && replay ) || s == Preview ? qMax ( 580, height ) : height );
}

void Recorder::action ()
{
    if ( stage == Idle )
        choose ();
    else if ( stage == Preview )
    {
        if ( region.width () < 2 || region.height () < 2 )
            return;
        if ( !chooseToolbar () )
            return;
        quick    = mode->isEnabled () && mode->currentIndex () == 1;
        selected = sound->isEnabled () ? Source ( sound->currentData ().toInt () ) : Source::Silent;
        if ( delay->currentData ().toInt () == 0 )
            begin ();
        else
        {
            setStage ( Countdown );
            clock.start ();
            timer.start ( 50 );
        }
    }
    else if ( isRecording () )
        stop ();
    else if ( stage == Ready )
        save ();
    else if ( stage == Saved && !QDesktopServices::openUrl ( QUrl::fromLocalFile ( saved ) ) )
    {
        warning = "无法调用播放器，请在文件管理器中打开文件。";
        setStage ( Saved );
    }
}

bool Recorder::chooseToolbar ()
{
    if ( synthetic || ( !directSelection && toolbar->currentData () == "show" ) )
        return true;
    if ( !directSelection && toolbar->currentData () == "ask" )
    {
        if ( auto monitor = stream ? stream->capturedScreen () : nullptr )
        {
#ifdef Q_OS_WIN
            // Both Win32 window bounds and the recorded source are native
            // pixels. Scaling an entire mixed-DPI desktop by one DPR is wrong.
            const auto desktop = DesktopCapture::matching ( monitor, frameSize );
            RECT       control{};
            if ( desktop.bounds.size () == frameSize && QGuiApplication::platformName () == "windows"
                 && GetWindowRect ( reinterpret_cast<HWND> ( winId () ), &control )
                 && !region.translated ( desktop.bounds.topLeft () )
                     .intersects (
                         QRect ( control.left, control.top, control.right - control.left, control.bottom - control.top )
                     ) )
                return true;
#else
            const auto   bounds = monitor->geometry ();
            const double sx     = double ( bounds.width () ) / frameSize.width ();
            const double sy     = double ( bounds.height () ) / frameSize.height ();
            const QRectF area (
                bounds.x () + region.x () * sx,
                bounds.y () + region.y () * sy,
                region.width () * sx,
                region.height () * sy
            );
            if ( !area.intersects ( frameGeometry () ) )
                return true;
#endif
        }
        QMessageBox
             question ( QMessageBox::Question, "录制控制窗", "控制窗可能出现在选区内。", QMessageBox::Cancel, this );
        auto hide = question.addButton ( "从录屏中隐藏", QMessageBox::AcceptRole );
        auto show = question.addButton ( "保留在录屏中", QMessageBox::ActionRole );
        question.setDefaultButton ( hide );
        question.exec ();
        if ( question.clickedButton () != hide )
            return question.clickedButton () == show;
    }
#ifdef Q_OS_WIN
    // Only our own top-level controls are excluded. Restore their normal state
    // on every stop, cancellation, failed encoder start and stream interruption.
    if ( QGuiApplication::platformName () == "windows"
         && SetWindowDisplayAffinity ( reinterpret_cast<HWND> ( winId () ), WDA_EXCLUDEFROMCAPTURE ) )
    {
        excluded = true;
        return true;
    }
#endif
    if ( !directSelection )
        showMinimized ();
    return true;
}
void Recorder::placeToolbar ()
{
    auto* monitor = stream ? stream->capturedScreen () : synthetic ? screen () : nullptr;
    QRect visible = region;
    QSize pixels  = frameSize;
#ifdef Q_OS_WIN
    if ( monitor && !synthetic )
    {
        const auto desk = DesktopCapture::matching ( monitor, frameSize );
        const auto part = desk.local ( monitor );
        visible         = region.intersected ( part ).translated ( -part.topLeft () );
        pixels          = part.size ();
    }
#endif
    if ( monitor && !pixels.isEmpty () )
    {
        const QRect area = monitor->availableGeometry ();
        const QRect full = monitor->geometry ();
        const qreal sx   = qreal ( full.width () ) / pixels.width ();
        const qreal sy   = qreal ( full.height () ) / pixels.height ();
        const auto  rect = QRectF (
            full.x () + visible.x () * sx,
            full.y () + visible.y () * sy,
            visible.width () * sx,
            visible.height () * sy
        )
                              .toAlignedRect ();
        const auto size = frameGeometry ().size ();
        const int  x    = rect.center ().x () - size.width () / 2;
        const int  y    = rect.center ().y () - size.height () / 2;
        for (
            const QPoint& at :
            { QPoint ( x, rect.bottom () + 12 ),
                QPoint ( x, rect.top () - size.height () - 12 ),
                QPoint ( rect.right () + 12, y ),
                QPoint ( rect.left () - size.width () - 12, y ) }
        )
        {
            if ( size.width () > area.width () || size.height () > area.height () )
                break;
            const QPoint pos (
                qBound ( area.left (), at.x (), area.right () - size.width () + 1 ),
                qBound ( area.top (), at.y (), area.bottom () - size.height () + 1 )
            );
            if ( !QRect ( pos, size ).intersects ( rect ) )
            {
                move ( pos );
                return;
            }
        }
    }
    // Full-screen or portal sources leave no known safe strip. Keep the
    // controller available from the taskbar without covering the content.
    if ( !excluded || toolbar->currentData () != "show" )
        showMinimized ();
}
void Recorder::restoreToolbar ()
{
#ifdef Q_OS_WIN
    if ( excluded )
    {
        SetWindowDisplayAffinity ( reinterpret_cast<HWND> ( winId () ), WDA_NONE );
        excluded = false;
    }
#endif
}
void Recorder::openReplay ()
{
    replay = new VideoReplay ( this );
    replay->hide ();
    static_cast<QVBoxLayout*> ( layout () )->insertWidget ( 2, replay, 1 );
    auto finish = [ this ]
    {
        if ( stage != Finishing || !replay )
            return;
        if ( !replay->ready () )
        {
            replay->deleteLater ();
            replay = nullptr;
            if ( !warning.isEmpty () )
                warning += "\n";
            warning += "无法预览，保存文件将保留原始画面和音轨。";
        }
        setStage ( Ready );
        setAttribute ( Qt::WA_ShowWithoutActivating, false );
        if ( isMinimized () )
            showNormal ();
        if ( directSelection && screen () )
            move (
                screen ()->availableGeometry ().center () - QRect ( QPoint (), frameGeometry ().size () ).center ()
            );
        emit fileReady ();
    };
    connect ( replay, &VideoReplay::availabilityChanged, this, finish, Qt::SingleShotConnection );
    QTimer::singleShot ( 10000, replay, finish );
    using Tracks     = VideoReplay::Tracks;
    const auto track = !video->hasAudio ()            ? Tracks::Silent
                     : recorded == Source::Microphone ? Tracks::Microphone
                                                      : Tracks::System;
    replay->open ( video->playbackFile (), track, PixProfile::values (), video->contentSize () );
}
QString Recorder::exportSuffix () const
{
    return replay ? replay->suffix () : video->suffix ();
}
void Recorder::choose ()
{
    warning.clear ();
    if ( VideoEncoder::executable ().isEmpty () )
        return reset ( "缺少系统 FFmpeg，请安装 ffmpeg。" );
    setStage ( Waiting );
    if ( synthetic )
    {
        received ( synthetic () );
        return;
    }
    auto source = new ScreenStream ( this );
    stream      = source;
    connect ( source, &ScreenStream::ready, this, &Recorder::received );
    connect (
        source,
        &ScreenStream::interrupted,
        this,
        [ this ] ( QString reason )
        {
            if ( isRecording () && video && video->count () )
            {
                warning = reason;
                stop ();
            }
            else
                reset ( reason );
        }
    );
    const bool direct = Capture::directScreen ();
    if ( direct )
        hide ();
    QTimer::singleShot (
        directSelection ? 0 : 175,
        source,
        [ this, source, direct ]
        {
            if ( stage != Waiting || stream != source )
                return;
        // Canvas closes in the calling event. Wait for its final compositor
        // update, then acquire the crop directly without a full preview read.
#ifdef Q_OS_WIN
            if ( directSelection && direct && QGuiApplication::platformName () == "windows" )
                DwmFlush ();
#endif
            if ( directSelection && source->beginSelected ( original ) )
            {
                frameSize = original;
                beginSelection ();
                return;
            }
            source->begin ( true, original );
            if ( direct && !isMinimized () )
                show ();
        }
    );
}
void Recorder::beginSelection ()
{
    region   = initial;
    quick    = mode->currentIndex () == 1;
    selected = sound->isEnabled () ? Source ( sound->currentData ().toInt () ) : Source::Silent;
    chooseToolbar ();
    begin ();
    if ( !isMinimized () && !isVisible () )
        show ();
}
void Recorder::received ( QImage image )
{
    if ( stage != Waiting )
        return;
    if ( image.isNull () )
        return reset ( "视频源没有返回有效画面。" );
    image.setDevicePixelRatio ( 1 );
    frameSize = image.size ();
    if ( directSelection && original == frameSize && image.rect ().contains ( initial ) )
        return beginSelection ();
    directSelection = false;
    if ( !initial.isEmpty () && original != frameSize )
        warning = "新画面的尺寸不同，请在预览中重新框选。";
    preview->reset ( image, original == frameSize ? initial : QRect () );
    setStage ( Preview );
    if ( !isVisible () )
        show ();
}
void Recorder::releaseSource ()
{
    restoreToolbar ();
    if ( stream )
    {
        stream->disconnect ( this );
        stream->stop ();
        stream->deleteLater ();
        stream = nullptr;
    }
}
void Recorder::cleanup ()
{
    timer.stop ();
    resumeFrame = {};
    stopInput ();
    if ( !synthetic )
        input.reset ();
    selected = recorded = Source::Silent;
    sound->setCurrentIndex ( 0 );
    releaseSource ();
    delete replay;
    replay = nullptr;
    if ( video )
    {
        video->disconnect ( this );
        video->discard ();
        video->deleteLater ();
        video = nullptr;
    }
}
void Recorder::reset ( QString message )
{
    cleanup ();
    directSelection = false;
    initial         = {};
    saved.clear ();
    warning = message;
    preview->reset ( {} );
    setStage ( Idle );
    setAttribute ( Qt::WA_ShowWithoutActivating, false );
    if ( isMinimized () || !isVisible () )
        showNormal ();
}
void Recorder::reject ()
{
    if ( stage == Finishing )
        return;
    cleanup ();
    setStage ( Idle );
    QDialog::reject ();
}
void Recorder::begin ()
{
    timer.stop ();
    warning.clear ();
    video = new VideoEncoder ( this );
    connect (
        video,
        &VideoEncoder::complete,
        this,
        [ this, owner = QPointer<VideoEncoder> ( video ) ] ( QString error )
        {
            if ( !owner || owner != video )
                return;
            if ( !error.isEmpty () )
                return reset ( error );
            if ( !video->audioWarning ().isEmpty () )
            {
                if ( !warning.isEmpty () )
                    warning += "\n";
                warning += video->audioWarning ();
            }
            if ( directSelection || !quick )
            {
                openReplay ();
                return;
            }
            setStage ( Ready );
            if ( isMinimized () )
                showNormal ();
            emit fileReady ();
            if ( owner && owner == video && stage == Ready && warning.isEmpty () && quick )
            {
                saveOriginal ();
            }
        },
        Qt::QueuedConnection
    );
    QString error;
    // Direct sources can read just the crop. The encoder then starts at 0,0.
    captureRegion = stream && stream->capturedScreen () && region.size () != frameSize;
    if ( !video->start (
             captureRegion ? QRect ( QPoint (), region.size () ) : region,
             VideoEncoder::Format::Mp4,
             error,
             captureFps,
             3840
         ) )
        return reset ( error );
    elapsed = 0;
    limit   = second * ( directSelection ? 1800 : length->currentData ().toInt () );
    if ( selected != Source::Silent && ( !video->enableAudio ( error ) || !startInput ( error ) ) )
        return reset ( error );
    recorded = selected;
    startSegment ();
}
void Recorder::startSegment ()
{
    if ( listening && input->awaitingSamples () )
    {
        setStage ( Connecting );
        clock.start ();
        soundTimer.start ( 4 );
        return;
    }
    if ( listening )
        soundTimer.start ( 15 );
    setStage ( Recording );
    if ( directSelection && !elapsed )
        placeToolbar ();
    clock.start ();
    process ( elapsed > 0 );
}
QString Recorder::soundLabel () const
{
    if ( selected == Source::Microphone )
        return "麦克风";
    if ( selected == Source::System )
        return "系统声音";
    return "无声";
}
void Recorder::setAudioSource ( Source source )
{
    if ( !sound->isEnabled () || sound->findData ( int ( source ) ) < 0 )
        return;
    if ( stage == Waiting || stage == Idle || stage == Preview )
    {
        sound->setCurrentIndex ( sound->findData ( int ( source ) ) );
        return;
    }
    // The clip has a single named track. It can be muted and resumed, but
    // don't silently mix the system output into a microphone track or vice versa.
    if ( stage != Recording || selected == source
         || ( source != Source::Silent && recorded != Source::Silent && source != recorded ) )
        return;
    freeze ();
    if ( !warning.isEmpty () || elapsed >= limit )
    {
        setStage ( Paused );
        return stop ();
    }
    selected = source;
    QString error;
    if ( source != Source::Silent )
    {
        if ( !startInput ( error ) || ( recorded == Source::Silent && !video->enableAudio ( error ) ) )
        {
            stopInput ();
            selected = Source::Silent;
        }
        else
        {
            recorded = source;
            if ( !video->alignAudio ( elapsed, error ) )
            {
                stopInput ();
                selected = Source::Silent;
            }
        }
    }
    startSegment ();
    if ( !error.isEmpty () )
    {
        detail->setText ( "继续无声录制。 " + error );
        detail->show ();
    }
}
bool Recorder::startInput ( QString& error )
{
    if ( selected == Source::Silent )
        return true;
#if defined( Q_OS_WIN )
    if ( !input && !synthetic && nativeSoundAvailable () )
        input = windowsRecordingAudio ();
#elif defined( Q_OS_LINUX ) && defined( ASTRASHOT_HAVE_PULSE )
    if ( !input && !synthetic && nativeSoundAvailable () )
        input = std::make_unique<PulseInput> ();
#endif
    if ( !input )
    {
        error = "当前会话不支持录音。";
        return false;
    }
    if ( !input->start ( selected, error ) )
    {
        input->stop ();
        return false;
    }
    inputLeadInNs = 0;
    listening     = true;
    return true;
}
void Recorder::stopInput ()
{
    soundTimer.stop ();
    if ( listening )
    {
        listening = false;
        input->stop ();
    }
}
void Recorder::pollInput ()
{
    if ( !listening || !video || ( stage != Recording && stage != Connecting ) )
        return;
    const qint64 segment = clock.nsecsElapsed ();
    if ( stage == Connecting )
    {
        // Wait for the first packet without putting the connection delay into the recording.
        QString error;
        input->read ( segment, error );
        if ( !error.isEmpty () )
        {
            if ( !video->count () )
                return reset ( error );
            warning = error;
            return stop ();
        }
        if ( !input->awaitingSamples () )
        {
            // startSegment restarts the clip clock. Keep the input clock
            // monotonic for the device's packet timeout and the final read.
            inputLeadInNs = segment;
            startSegment ();
        }
        return;
    }
    if ( elapsed + segment >= limit )
        return stop ();
    QString    error;
    const auto data = input->read ( inputLeadInNs + segment, error );
    if ( !error.isEmpty () || !video->appendAudio ( data, elapsed + segment, error ) )
    {
        warning = error;
        stop ();
    }
}
void Recorder::displayTime ( qint64 ns )
{
    progress->setValue ( int ( ns * 1000 / limit ) );
    const auto stamp = duration ( ns / 1000000 ) + " / " + duration ( limit / 1000000 );
    if ( badge->text () == stamp )
        return;
    badge->setText ( stamp );
    setWindowTitle ( "正在录制   " + stamp + " · AstraShot" );
    emit statusChanged ( "正在录制  " + stamp + "  " + soundLabel () );
}
bool Recorder::submitResumeFrame ( int through, QString& error )
{
    if ( resumeFrame.isNull () || through <= video->count () )
        return true;
    const auto first = std::move ( resumeFrame );
    return video->pushResume ( first, error );
}
void Recorder::process ( bool resuming )
{
    if ( stage == Countdown )
    {
        const int remaining = delay->currentData ().toInt () - int ( clock.elapsed () / 1000 );
        if ( remaining <= 0 )
        {
            begin ();
            return;
        }
        badge->setText ( QString::number ( remaining ) + " 秒" );
        return;
    }
    if ( stage != Recording || !video )
        return;
    const qint64 now = elapsed + clock.nsecsElapsed ();
    if ( now >= limit )
        return stop ();
    displayTime ( now );
    const int fps = video->rate ();
    const int due = int ( now * fps / second ) + 1;
    if ( due - video->count () + video->backlog () > 2 * fps )
    {
        warning = "编码速度不足，已提前结束并保留当前片段。可降低帧率或长边上限。";
        return stop ();
    }
    QString error;
    if ( !submitResumeFrame ( due, error ) )
        return reset ( error );
    if ( due > video->count () || resuming )
    {
        if ( !resuming && !video->writable () )
            video->holdUntil ( due );
        else
        {
            auto frame = synthetic     ? synthetic ()
                       : captureRegion ? stream->nextRegion ( region, frameSize, error )
                                       : stream->next ( error );
            if ( !error.isEmpty () || frame.size () != ( captureRegion ? region.size () : frameSize ) )
            {
                warning = error.isEmpty () ? "画面尺寸发生变化，已结束本段。" : error;
                if ( video->count () )
                    stop ();
                else
                    reset ( warning );
                return;
            }
            // A partial interval was already written by freeze(). Sample now so a late
            // timer cannot carry the pre-pause image into the next interval. Repeated
            // pause/resume within one slot must not extend the video or its audio.
            if ( resuming )
            {
                resumeFrame = std::move ( frame );
                if ( !submitResumeFrame ( due, error ) )
                    return reset ( error );
            }
            else if ( !video->pushAt ( frame, due, error ) )
                return reset ( error );
        }
    }
    // Absolute deadlines avoid accumulating the rounding error of a 16/17 ms
    // periodic timer. Include capture and conversion time in this calculation.
    const qint64 next = ( second * video->count () + fps - 1 ) / fps;
    const qint64 wait = next - elapsed - clock.nsecsElapsed ();
    timer.start ( qMax ( 1, int ( ( wait + 999999 ) / 1000000 ) ) );
}
void Recorder::freeze ()
{
    timer.stop ();
    const auto segment = qMin ( limit - elapsed, clock.nsecsElapsed () );
    elapsed += segment;
    if ( listening && warning.isEmpty () )
    {
        QString    error;
        const auto tail = input->read ( inputLeadInNs + segment, error );
        if ( !error.isEmpty () || !video->appendAudio ( tail, elapsed, error ) )
            warning = error;
    }
    stopInput ();
    if ( selected != Source::Silent )
    {
        QString error;
        if ( !video->alignAudio ( elapsed, error ) )
            warning = error;
    }
    const int fps = video->rate ();
    // Preserve the final partial interval and any slots missed while the UI
    // was busy. Never acquire another image after a pause or stop request.
    const int target  = int ( ( elapsed * fps + second - 1 ) / second );
    const int ceiling = video->count () + qMax ( 0, 2 * fps - video->backlog () );
    if ( target > ceiling && warning.isEmpty () )
        warning = "录制中断时间过长，已保留中断前的片段。";
    const int end = qMin ( target, ceiling );
    QString   error;
    if ( !submitResumeFrame ( end, error ) && warning.isEmpty () )
        warning = error;
    resumeFrame = {};
    video->holdUntil ( end );
}
void Recorder::pause ()
{
    if ( stage == Recording )
    {
        freeze ();
        setStage ( Paused );
        if ( elapsed == limit || !warning.isEmpty () )
            stop ();
    }
    else if ( stage == Paused )
    {
        QString error;
        if ( !startInput ( error ) )
        {
            warning = error;
            return stop ();
        }
        startSegment ();
    }
}
void Recorder::stop ()
{
    if ( !isRecording () )
        return;
    if ( stage == Recording )
        freeze ();
    if ( stage == Connecting )
        stopInput ();
    sound->setCurrentIndex ( 0 );
    releaseSource ();
    if ( warning.isEmpty () && video->repeats () >= video->rate () && video->repeats () * 10 > video->count () )
        warning = "部分画面未及时采集，已用上一帧补齐时长。下次可降低帧率或长边上限。";
    setStage ( Finishing );
    video->finalize ();
}
void Recorder::saveOriginal ()
{
    if ( stage != Ready || !video )
        return;
    if ( replay )
        replay->pause ();
    QString    error;
    QDir       dir ( QStandardPaths::writableLocation ( QStandardPaths::MoviesLocation ) );
    const auto base = "AstraShot_" + QDateTime::currentDateTime ().toString ( "yyyy-MM-dd_HH-mm-ss" );
    if ( dir.isAbsolute () )
    {
        saved = SaveOptions::quickWrite (
            dir.filePath ( base + "." + video->suffix () ),
            false,
            [ & ] ( const QString& path )
            {
                return video->save ( path, error );
            },
            error
        );
        if ( !saved.isEmpty () )
        {
            warning.clear ();
            setStage ( Saved );
            if ( PixProfile::values ().value ( "PixMovie.encode.exitRecordAfterEncode" ).toBool () )
                accept ();
            return;
        }
    }
    warning = "未能快速保存，请手动选择位置。" + error;
    setStage ( Ready );
}
bool Recorder::saveTo ( const QString& path, QString& error )
{
    if ( stage != Ready || !video )
    {
        error = "录制尚未完成。";
        return false;
    }
    if ( replay && !replay->ready () )
    {
        error = "回放中断，无法确认编辑结果。";
        return false;
    }
    if ( replay )
        replay->pause ();
    const bool edited = replay && replay->needsExport ();
    if ( !( edited ? replay->exportTo ( path, error ) : video->save ( path, error ) ) )
        return false;
    saved = path;
    warning.clear ();
    setStage ( Saved );
    return true;
}
void Recorder::save ()
{
    if ( replay )
        replay->pause ();
    auto ext    = exportSuffix ();
    auto folder = QStandardPaths::writableLocation ( QStandardPaths::MoviesLocation );
    if ( !QDir ( folder ).exists () )
        folder = QStandardPaths::writableLocation ( QStandardPaths::PicturesLocation );
    QFileDialog dialog (
        this,
        "保存录屏",
        QDir ( folder ).filePath (
            "AstraShot_" + QDateTime::currentDateTime ().toString ( "yyyy-MM-dd_HH-mm-ss" ) + "." + ext
        ),
        ext.toUpper () + " (*." + ext + ")"
    );
    dialog.setAcceptMode ( QFileDialog::AcceptSave );
    dialog.setDefaultSuffix ( ext );
    if ( dialog.exec () != QDialog::Accepted || dialog.selectedFiles ().isEmpty () )
        return;
    const QString file = dialog.selectedFiles ().first ();
    if ( QFileInfo ( file ).suffix ().toLower () != ext )
    {
        warning = "扩展名应为 ." + ext;
        setStage ( Ready );
        return;
    }
    QString error;
    if ( !saveTo ( file, error ) )
    {
        warning = "未能保存。" + error;
        setStage ( Ready );
    }
    else if ( PixProfile::values ().value ( "PixMovie.encode.exitRecordAfterEncode" ).toBool () )
        accept ();
}
