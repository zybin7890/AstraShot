#include "recorder.h"

#include "capture.h"
#include "screencast.h"
#include "ui.h"
#include "video.h"

#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QProgressBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QUrl>
#include <QWheelEvent>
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
#if defined( Q_OS_LINUX ) && defined( ASTRASHOT_HAVE_PULSE )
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
    p.setBrush ( QColor ( "#152e3a" ) );
    p.drawRoundedRect ( rect (), 15, 15 );
    if ( image.isNull () )
        return;
    auto r = viewport ();
    p.drawImage ( r, image );
    qreal        scale = r.width () / image.width ();
    QRectF       box ( r.topLeft () + QPointF ( selected.topLeft () ) * scale, QSizeF ( selected.size () ) * scale );
    QPainterPath mask;
    mask.addRect ( r );
    mask.addRect ( box );
    p.fillPath ( mask, QColor ( 6, 21, 32, 156 ) );
    p.setPen ( QPen ( QColor ( "#43efc7" ), 2 ) );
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
        setStyleSheet (
            "QComboBox{padding:7px 6px 7px 10px;border-radius:10px;}"
            "QComboBox::drop-down{border:none;width:20px;}"
            "QComboBox::down-arrow{image:none;}"
            "QComboBox:hover,QComboBox:focus{border-color:#37a99b;}"
            "QComboBox:disabled{color:#526b75;background:#edf2f5;border-color:#e8eef1;}"
        );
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
    void paintEvent ( QPaintEvent* e ) override
    {
        QComboBox::paintEvent ( e );
        if ( !isEnabled () )
            return;
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setPen ( QPen ( QColor ( "#486577" ), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin ) );
        const int x = width () - 16, y = height () / 2;
        p.drawPolyline ( QPolygon ( { { x - 4, y - 2 }, { x, y + 2 }, { x + 4, y - 2 } } ) );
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
    layout->setSpacing ( 11 );
    auto header = new QHBoxLayout;
    heading     = label ( "短录屏", "title" );
    badge       = label ( "仅画面", "badge" );
    header->addWidget ( heading );
    header->addStretch ();
    header->addWidget ( badge );
    header->addWidget ( actionButton (
        Minus,
        "最小化控制窗",
        [ this ]
        {
            showMinimized ();
        }
    ) );
    layout->addLayout ( header );

    intro = new QWidget;
    intro->setObjectName ( "strip" );
    intro->setAttribute ( Qt::WA_StyledBackground );
    auto card = new QVBoxLayout ( intro );
    card->setContentsMargins ( 16, 17, 16, 17 );
    auto icon = label ( "" );
    icon->setPixmap ( glyph ( Record, "#e35255" ).pixmap ( 42, 42 ) );
    card->addWidget ( icon, 0, Qt::AlignCenter );
    card->addWidget ( label ( "选好画面，再开始录制", "section" ), 0, Qt::AlignCenter );
    auto sourceHint = label (
        synthetic                ? "测试图像 · 不访问桌面"
        : Capture::usesPortal () ? "由 KDE 选择共享的屏幕或窗口"
                                 : "使用鼠标所在的 X11 屏幕",
        "muted"
    );
    card->addWidget ( sourceHint, 0, Qt::AlignCenter );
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
    settings->setSpacing ( 9 );
    auto first = new QHBoxLayout, secondRow = new QHBoxLayout;
    for ( auto row : { first, secondRow } )
    {
        row->setSpacing ( 10 );
        settings->addLayout ( row );
    }
    format = new Choice ( "videoFormat", "格式", first );
    format->addItem ( "MP4", QVariant::fromValue ( VideoEncoder::Format::Mp4 ) );
    format->addItem ( "GIF", QVariant::fromValue ( VideoEncoder::Format::Gif ) );
    format->addItem ( "WebP", QVariant::fromValue ( VideoEncoder::Format::WebP ) );
    rate   = new Choice ( "videoRate", "帧率", first );
    edge   = new Choice ( "videoEdge", "长边上限", first );
    length = new Choice ( "videoLength", "录制上限", secondRow );
    delay  = new Choice ( "videoDelay", "开始倒计时", secondRow );
    sound  = new Choice ( "videoAudio", "声音 · 仅本次", secondRow );
    sound->addItem ( "无声", int ( Source::Silent ) );
    sound->addItem ( "系统声音", int ( Source::System ) );
    sound->addItem ( "麦克风", int ( Source::Microphone ) );
    connect ( sound, &QComboBox::currentIndexChanged, this, &Recorder::updateInfo );
    soundTimer.setInterval ( 15 );
    soundTimer.setTimerType ( Qt::PreciseTimer );
    connect ( &soundTimer, &QTimer::timeout, this, &Recorder::pollInput );
    delay->addItem ( "3 秒", 3 );
    delay->addItem ( "5 秒", 5 );
    delay->addItem ( "立即", 0 );
    for ( int n : { 1, 2, 10 } )
        delay->addItem ( QString ( "%1 秒" ).arg ( n ), n );
    edge->setToolTip ( "按原图比例缩小，小画面保留原始尺寸" );
    rate->setToolTip ( "帧率越高，处理器负担越大。流畅度还取决于共享源和编码速度。" );
    connect ( format, &QComboBox::currentIndexChanged, this, &Recorder::configureFormat );
    for ( auto box : { rate, edge, length } )
        connect ( box, &QComboBox::currentIndexChanged, this, &Recorder::updateInfo );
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
    detail->setStyleSheet ( "color:#a23b30;" );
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
    controls->addStretch ();
    controls->addWidget ( secondary );
    controls->addWidget ( primary );
    layout->addLayout ( controls );
    connect ( &timer, &QTimer::timeout, this, &Recorder::process );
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
    configureFormat ();
    setStage ( Idle );
}
Recorder::~Recorder ()
{
    cleanup ();
}

void Recorder::configureFormat ()
{
    const auto type = format->currentData ().value<VideoEncoder::Format> ();
    const bool mp4  = type == VideoEncoder::Format::Mp4;
    if ( rate->isEnabled () && rate->count () )
    {
        mp4Rate    = rate->currentData ().toInt ();
        mp4Edge    = edge->currentData ().toInt ();
        mp4Seconds = length->currentData ().toInt ();
    }
    QSignalBlocker a ( rate ), b ( edge ), c ( length ), d ( sound );
    sound->setCurrentIndex ( 0 );
    sound->setEnabled ( mp4 && ( synthetic ? bool ( input ) : nativeSoundAvailable () ) );
    sound->setToolTip (
        !mp4                  ? "动图不录制声音。"
        : sound->isEnabled () ? "只录指定来源。每段录制结束后恢复无声。"
                              : "录音需要 Debian 13 上的 KDE 桌面和本机声音服务。"
    );
    rate->clear ();
    edge->clear ();
    length->clear ();
    for ( auto box : { rate, edge, length } )
        box->setEnabled ( mp4 );
    if ( mp4 )
    {
        for ( int n : { 5, 16, 20, 24, 30, 60 } )
            rate->addItem ( QString ( "%1 fps" ).arg ( n ), n );
        for ( int n : { 960, 1280, 1920, 2560 } )
            edge->addItem ( QString ( "%1 px" ).arg ( n ), n );
        for ( int n : { 1, 3, 5, 15, 30 } )
            length->addItem ( QString ( "%1 分钟" ).arg ( n ), 60 * n );
        rate->setCurrentIndex ( rate->findData ( mp4Rate ) );
        edge->setCurrentIndex ( edge->findData ( mp4Edge ) );
        length->setCurrentIndex ( length->findData ( mp4Seconds ) );
    }
    else
    {
        const int fps = type == VideoEncoder::Format::Gif ? 12 : 20;
        rate->addItem ( QString ( "%1 fps" ).arg ( fps ), fps );
        edge->addItem ( "960 px", 960 );
        length->addItem ( "1 分钟", 60 );
    }
    updateInfo ();
}
void Recorder::updateInfo ()
{
    const bool mp4 = format->currentData ().value<VideoEncoder::Format> () == VideoEncoder::Format::Mp4;
    if ( !region.isEmpty () )
    {
        auto out = VideoEncoder::scaledSize ( region.size (), edge->currentData ().toInt () );
        if ( mp4 )
            out += QSize ( out.width () % 2, out.height () % 2 );
        QString text = QString ( "%1  %2×%3" )
                           .arg ( region.size () == frameSize ? "全画面" : "选区" )
                           .arg ( region.width () )
                           .arg ( region.height () );
        if ( out != region.size () )
            text += QString ( "   →   %1×%2" ).arg ( out.width () ).arg ( out.height () );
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
            explanation->setText ( "拖动框选，右键恢复全画面。请将控制窗移出选区，或在倒计时内最小化。" );
            return;
        }
    }
    if ( stage == Idle )
        explanation->setText (
            mp4 ? ( rate->currentData ().toInt () == 60 ? "60 fps 对设备要求较高。若画面卡顿，可降低帧率或长边上限。"
                                                        : "按原比例输出，小画面不放大。暂停时间不计入录制上限。" )
                : "动图使用固定帧率和尺寸上限。需要录制更长时间时，请选 MP4。"
        );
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
    options->setVisible ( s == Idle || s == Preview );
    sizeText->setVisible ( s == Preview || active );
    progress->setVisible ( active );
    pauseKey->setEnabled ( active );
    cancel->setVisible ( s != Finishing );
    all->setVisible ( s == Preview );
    detail->setText ( warning );
    detail->setVisible ( !warning.isEmpty () );
    secondary->setVisible ( s == Preview || active || s == Saved );
    secondary->setIcon ( glyph ( s == Paused ? Resume : s == Recording ? Pause : s == Preview ? Rotate : Record ) );
    secondary->setText ( s == Paused ? "继续" : s == Recording ? "暂停" : s == Preview ? "重新选择" : "再录一段" );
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
        explanation->setText ( "正在连接视频源。请在系统授权窗口中选择要共享的画面。" );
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
            "QProgressBar{background:#dfe9eb;border:none;border-radius:2px;}"
            "QProgressBar::chunk{background:%1;border-radius:2px;}"
        )
                .arg ( s == Paused ? "#e1a02c" : "#008a7b" ) );
        progress->setValue ( int ( elapsed * 1000 / limit ) );
        badge->setStyleSheet (
            s == Paused ? "background:#fff0cc;color:#875609;" : "background:#ffe4e3;color:#bb353c;"
        );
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
        heading->setText ( s == Ready ? "录制完成" : "文件已保存" );
        badge->setText (
            video->suffix ().toUpper () + "  ·  " + duration ( 1000LL * video->count () / video->rate (), true )
        );
        explanation->setText (
            s == Saved ? QDir::toNativeSeparators ( saved )
                       : QString ( "%1 × %2 px   ·   %3 fps   ·   %4 帧   ·   %5\n请选择保存位置。" )
                             .arg ( video->size ().width () )
                             .arg ( video->size ().height () )
                             .arg ( video->rate () )
                             .arg ( video->count () )
                             .arg ( video->hasAudio () ? soundLabel () : QString ( "无音频" ) )
        );
        if ( s == Ready )
            accept ( "保存文件", Save );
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
    const int width = s == Preview ? 620 : compact ? 416 : 488;
    const int height =
        layout ()->hasHeightForWidth () ? layout ()->totalHeightForWidth ( width ) : layout ()->sizeHint ().height ();
    resize ( width, s == Preview ? qMax ( 580, height ) : height );
}

void Recorder::action ()
{
    if ( stage == Idle )
        choose ();
    else if ( stage == Preview )
    {
        if ( region.width () < 2 || region.height () < 2 )
            return;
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

void Recorder::choose ()
{
    warning.clear ();
    if ( QStandardPaths::findExecutable ( "ffmpeg" ).isEmpty () )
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
    bool x11 = !Capture::usesPortal () && QGuiApplication::platformName () == "xcb";
    if ( x11 )
        hide ();
    QTimer::singleShot (
        175,
        source,
        [ this, source, x11 ]
        {
            if ( stage != Waiting || stream != source )
                return;
            source->begin ();
            if ( x11 )
                show ();
        }
    );
}
void Recorder::received ( QImage image )
{
    if ( stage != Waiting )
        return;
    if ( image.isNull () )
        return reset ( "视频源没有返回有效画面。" );
    image.setDevicePixelRatio ( 1 );
    frameSize = image.size ();
    if ( !initial.isEmpty () && original != frameSize )
        warning = "新画面的尺寸不同，请在预览中重新框选。";
    preview->reset ( image, original == frameSize ? initial : QRect () );
    setStage ( Preview );
}
void Recorder::releaseSource ()
{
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
    stopInput ();
    if ( !synthetic )
        input.reset ();
    selected = Source::Silent;
    sound->setCurrentIndex ( 0 );
    releaseSource ();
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
    saved.clear ();
    warning = message;
    preview->reset ( {} );
    setStage ( Idle );
    if ( isMinimized () )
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
            setStage ( Ready );
            if ( isMinimized () )
                showNormal ();
            emit fileReady ();
        },
        Qt::QueuedConnection
    );
    QString error;
    if ( !video->start (
             region,
             format->currentData ().value<VideoEncoder::Format> (),
             error,
             rate->currentData ().toInt (),
             edge->currentData ().toInt ()
         ) )
        return reset ( error );
    elapsed = 0;
    limit   = second * length->currentData ().toInt ();
    if ( selected != Source::Silent && ( !video->enableAudio ( error ) || !startInput ( error ) ) )
        return reset ( error );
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
    clock.start ();
    process ();
}
QString Recorder::soundLabel () const
{
    if ( selected == Source::Microphone )
        return "麦克风";
    if ( selected == Source::System )
        return "系统声音";
    return "无声";
}
bool Recorder::startInput ( QString& error )
{
    if ( selected == Source::Silent )
        return true;
#if defined( Q_OS_LINUX ) && defined( ASTRASHOT_HAVE_PULSE )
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
void Recorder::process ()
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
    if ( due > video->count () )
    {
        if ( !video->writable () )
            video->holdUntil ( due );
        else
        {
            QString error;
            auto    frame = synthetic ? synthetic () : stream->next ( error );
            if ( !error.isEmpty () || frame.size () != frameSize )
            {
                warning = error.isEmpty () ? "画面尺寸发生变化，已结束本段。" : error;
                if ( video->count () )
                    stop ();
                else
                    reset ( warning );
                return;
            }
            if ( !video->pushAt ( frame, due, error ) )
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
    video->holdUntil ( qMin ( target, ceiling ) );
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
bool Recorder::saveTo ( const QString& path, QString& error )
{
    if ( stage != Ready || !video )
    {
        error = "录制尚未完成。";
        return false;
    }
    if ( !video->save ( path, error ) )
        return false;
    saved = path;
    warning.clear ();
    setStage ( Saved );
    return true;
}
void Recorder::save ()
{
    auto ext    = video->suffix ();
    auto folder = QStandardPaths::writableLocation ( QStandardPaths::MoviesLocation );
    if ( !QDir ( folder ).exists () )
        folder = QStandardPaths::writableLocation ( QStandardPaths::PicturesLocation );
    QFileDialog dialog (
        this,
        "保存录屏",
        QDir ( folder ).filePath (
            "AstraShot_" + QDateTime::currentDateTime ().toString ( "yyyyMMdd_HHmmss" ) + "." + ext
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
}
