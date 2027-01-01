#include "videoreplay.h"

#include "theme.h"
#include "ui.h"
#include "video.h"

#include <algorithm>
#include <array>
#include <QAudioOutput>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeySequence>
#include <QLineEdit>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QMenu>
#include <QPainter>
#include <QProcess>
#include <QProgressDialog>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVideoFrame>
#include <QVideoSink>

namespace
{
QString stamp ( qint64 ms )
{
    return QString ( "%1:%2.%3" )
        .arg ( ms / 60000, 2, 10, QChar ( '0' ) )
        .arg ( ms / 1000 % 60, 2, 10, QChar ( '0' ) )
        .arg ( ms / 10 % 100, 2, 10, QChar ( '0' ) );
}
int stripe ( QSize size )
{
    return qMin ( size.height (), 2 * qBound ( 1, size.height () / 360, 5 ) );
}
struct Caption
{
    QString text;
    int     group;
};
Caption parseCaption ( QString name )
{
    name = name.trimmed ();
    for ( const QString key : { "Ctrl", "Shift", "Alt", "Meta" } )
        if ( key.compare ( name, Qt::CaseInsensitive ) == 0 )
            return { key, 1 };
    auto combo = QKeySequence::fromString ( name, QKeySequence::PortableText );
    if ( combo.count () != 1 || combo[ 0 ].key () == Qt::Key_unknown )
        return {};
    const auto k     = combo[ 0 ].key ();
    const auto group = combo[ 0 ].keyboardModifiers () != Qt::NoModifier                            ? 2
                     : ( k >= Qt::Key_A && k <= Qt::Key_Z ) || ( k >= Qt::Key_0 && k <= Qt::Key_9 ) ? 0
                                                                                                    : 3;
    return { combo.toString ( QKeySequence::PortableText ), group };
}
QImage badge ( QSize size, QString text, QColor color )
{
    if ( size.isEmpty () || text.isEmpty () )
        return {};
    QFont font;
    font.setWeight ( QFont::DemiBold );
    const int em = qBound ( 14, size.height () / 23, 54 );
    font.setPixelSize ( em );
    const QFontMetrics metrics ( font );
    const int          width  = qMin ( metrics.horizontalAdvance ( text ) + 2 * em, size.width () );
    const int          height = qMin ( metrics.height () + em, size.height () );
    QImage             image ( width, height, QImage::Format_ARGB32_Premultiplied );
    image.fill ( Qt::transparent );
    QPainter p ( &image );
    p.setRenderHint ( QPainter::Antialiasing );
    p.setBrush ( QColor ( 11, 18, 29, 224 ) );
    p.setPen ( QColor ( 255, 255, 255, 45 ) );
    p.drawRoundedRect ( QRectF ( image.rect () ).adjusted ( 1, 1, -1, -1 ), em * .57, em * .57 );
    p.setPen ( color );
    p.setFont ( font );
    p.drawText ( image.rect (), Qt::AlignCenter, metrics.elidedText ( text, Qt::ElideRight, width - em ) );
    return image;
}
class ReplayDisplay final : public QWidget
{
public:
    QImage frame, overlay;
    double fraction = -1;
    explicit ReplayDisplay ( QWidget* parent )
        : QWidget ( parent )
    {
        setMinimumSize ( 260, 164 );
        setSizePolicy ( QSizePolicy::Expanding, QSizePolicy::Expanding );
    }
    void paintEvent ( QPaintEvent* ) override
    {
        QPainter p ( this );
        p.setRenderHint ( QPainter::Antialiasing );
        p.setBrush ( QColor ( "#111820" ) );
        p.setPen ( Qt::NoPen );
        p.drawRoundedRect ( rect (), 9, 9 );
        if ( frame.isNull () )
            return;
        auto dest = QRect ( QPoint (), frame.size ().scaled ( size (), Qt::KeepAspectRatio ) );
        dest.moveCenter ( rect ().center () );
        p.setRenderHint ( QPainter::SmoothPixmapTransform );
        p.setViewport ( dest );
        p.setWindow ( frame.rect () );
        p.drawImage ( 0, 0, frame );
        if ( !overlay.isNull () )
            p.drawImage (
                ( frame.width () - overlay.width () ) / 2,
                qMax ( 0, frame.height () - overlay.height () - frame.height () / 18 ),
                overlay
            );
        if ( fraction >= 0 )
        {
            const int h = stripe ( frame.size () );
            p.fillRect ( 0, frame.height () - h, frame.width (), h, QColor ( 255, 255, 255, 48 ) );
            p.fillRect ( 0, frame.height () - h, qRound ( fraction * frame.width () ), h, Theme::accentColor () );
        }
    }
};
struct Sound
{
    QSlider*   gain;
    QCheckBox* muted;
    QLabel *   level, *name;
    int        index = -1;
    int        percent () const
    {
        return index == -1 || muted->isChecked () ? 0 : gain->value ();
    }
};
} // namespace

struct VideoReplay::State
{
    VideoReplay*            w;
    ReplayDisplay*          display;
    QPushButton *           play, *add, *clear, *style, *role;
    QComboBox *             format, *rate, *edge;
    QSlider*                seek;
    QLabel *                clock, *message;
    QCheckBox*              progress;
    QLineEdit*              key;
    std::array<QAction*, 4> groups;
    std::array<Sound, 2>    sources;
    QMap<int, Caption>      captions;
    QColor                  ink;
    QMediaPlayer *          main = nullptr, *other = nullptr;
    QVideoSink*             sink;
    QString                 path;
    QSize                   content;
    Tracks                  kind;
    bool                    loaded   = false;
    bool                    swapped  = false;
    qint64                  duration = 0;
    explicit State ( VideoReplay* owner );
    ~State ();
    void detach ();
    void configure ();
    void route ();
    void showAt ( int ms );
    void playPause ();
    void seekTo ( int ms );
    bool enabled ( const Caption& caption ) const
    {
        return groups[ caption.group ]->isChecked ();
    }
    QStringList arguments ( const QString& folder, const QString& output, QString& error ) const;
};

VideoReplay::State::State ( VideoReplay* owner )
    : w ( owner )
{
    w->setStyleSheet ( QString (
        "QSlider:horizontal{min-height:18px;}"
        "QSlider::groove:horizontal{height:4px;border-radius:2px;background:%1;}"
        "QSlider::sub-page:horizontal{background:%2;border-radius:2px;}"
        "QSlider::handle:horizontal{width:12px;margin:-4px 0;background:#ffffff;border:1px solid %2;border-radius:6px;}"
        "QSlider::handle:horizontal:hover{background:%3;}"
    )
            .arg (
                Theme::tokens ().borderStrong.name ( QColor::HexArgb ),
                Theme::accentColor ().name (),
                Theme::tokens ().accentHover.name ()
            ) );
    auto col = new QVBoxLayout ( w );
    col->setContentsMargins ( 0, 0, 0, 0 );
    col->setSpacing ( 10 );
    display = new ReplayDisplay ( w );
    col->addWidget ( display, 1 );
    auto control = new QHBoxLayout;
    col->addLayout ( control );
    auto makeButton = [ this ] ( QString text, QString id, auto action )
    {
        auto b = button ( text, w );
        b->setObjectName ( id );
        b->setAutoDefault ( false );
        b->setStyleSheet ( "QPushButton{padding:6px 10px;}" );
        QObject::connect ( b, &QPushButton::clicked, w, action );
        return b;
    };
    play = makeButton (
        "播放",
        "replayPlay",
        [ this ]
        {
            playPause ();
        }
    );
    play->setIcon ( glyph ( Resume ) );
    control->addWidget ( play );
    seek = new QSlider ( Qt::Horizontal );
    seek->setObjectName ( "replayTime" );
    seek->setAccessibleName ( "回放位置" );
    control->addWidget ( seek, 1 );
    QObject::connect (
        seek,
        &QSlider::valueChanged,
        w,
        [ this ] ( int ms )
        {
            seekTo ( ms );
        }
    );
    clock = label ( "", "muted" );
    control->addWidget ( clock );
    progress = new QCheckBox ( "画面进度" );
    progress->setObjectName ( "replayProgress" );
    QObject::connect (
        progress,
        &QCheckBox::toggled,
        w,
        [ this ]
        {
            showAt ( seek->value () );
        }
    );
    control->addWidget ( progress );
    auto output = new QHBoxLayout;
    output->setSpacing ( 8 );
    auto choice = [ output ] ( QString id, QString title )
    {
        auto box  = new QComboBox;
        auto name = label ( title, "muted" );
        box->setObjectName ( id );
        box->setAccessibleName ( title );
        box->setCursor ( Qt::PointingHandCursor );
        name->setBuddy ( box );
        output->addWidget ( name );
        output->addWidget ( box, 1 );
        return box;
    };
    format = choice ( "replayFormat", "导出格式" );
    format->setAccessibleName ( "回放导出格式" );
    // PixMovie's persisted values do not match VideoEncoder::Format.
    format->addItem ( "MP4", 0 );
    format->addItem ( "GIF", 1 );
    format->addItem ( "APNG", 2 );
    format->addItem ( "WebP", 3 );
    format->setToolTip ( "导出格式，动图不保留声音" );
    rate = choice ( "replayRate", "帧率" );
    rate->addItem ( "原帧率", 0 );
    for ( int fps : { 5, 10, 12, 15, 16, 20, 24, 25, 30, 50, 60 } )
        rate->addItem ( QString ( "%1 fps" ).arg ( fps ), fps );
    rate->setToolTip ( "按原时长输出。高于采集帧率时会重复已有帧。" );
    edge = choice ( "replayEdge", "分辨率" );
    edge->addItem ( "原尺寸", 0 );
    for ( int pixels : { 320, 480, 640, 960, 1280, 1920, 2560, 3840 } )
        edge->addItem ( QString ( "%1 px" ).arg ( pixels ), pixels );
    edge->setToolTip ( "限制画面长边，按原比例缩小，不放大小画面。" );
    col->addLayout ( output );
    auto audio = new QHBoxLayout;
    for ( int i = 0; i < 2; ++i )
    {
        auto&         s  = sources[ i ];
        const QString id = i ? "microphone" : "system";
        s.name           = label ( "", "muted" );
        s.muted          = new QCheckBox ( "静音" );
        s.muted->setObjectName ( id + "Muted" );
        s.muted->setAccessibleName ( i ? "麦克风静音" : "系统声音静音" );
        s.gain = new QSlider ( Qt::Horizontal );
        s.gain->setObjectName ( id + "Gain" );
        s.gain->setAccessibleName ( i ? "麦克风音量" : "系统声音音量" );
        s.gain->setRange ( 0, 100 );
        s.gain->setMinimumWidth ( 54 );
        s.level = label ( "", "muted" );
        s.level->setMinimumWidth ( s.level->fontMetrics ().horizontalAdvance ( "100%" ) );
        audio->addWidget ( s.name );
        audio->addWidget ( s.gain, 1 );
        audio->addWidget ( s.level );
        audio->addWidget ( s.muted );
        if ( !i )
            audio->addSpacing ( 10 );
        QObject::connect (
            s.muted,
            &QCheckBox::toggled,
            w,
            [ this ]
            {
                route ();
            }
        );
        QObject::connect (
            s.gain,
            &QSlider::valueChanged,
            w,
            [ this ]
            {
                route ();
            }
        );
    }
    role = makeButton (
        "换轨",
        "swapTracks",
        [ this ]
        {
            swapped = !swapped;
            configure ();
        }
    );
    role->setToolTip ( "切换系统声音和麦克风对应的音轨" );
    audio->addWidget ( role );
    col->addLayout ( audio );
    auto keys = new QHBoxLayout;
    col->addLayout ( keys );
    key = new QLineEdit;
    key->setObjectName ( "captionKey" );
    key->setMaxLength ( 42 );
    key->setAccessibleName ( "按键标注" );
    key->setPlaceholderText ( "手动标注按键，如 Ctrl+S" );
    keys->addWidget ( key, 1 );
    add = makeButton (
        "添加按键",
        "captionAdd",
        [ this ]
        {
            auto value = parseCaption ( key->text () );
            if ( value.text.isEmpty () )
            {
                message->setText ( "请填写单个按键或组合键，如 F1、Shift 或 Ctrl+S。" );
                return;
            }
            captions.insert ( seek->value (), value );
            key->clear ();
            showAt ( seek->value () );
        }
    );
    add->setIcon ( glyph ( Plus ) );
    keys->addWidget ( add );
    QObject::connect ( key, &QLineEdit::returnPressed, add, &QPushButton::click );
    clear = makeButton (
        "移除",
        "captionRemove",
        [ this ]
        {
            auto it = captions.upperBound ( seek->value () );
            if ( it != captions.begin () )
                captions.erase ( --it );
            showAt ( seek->value () );
        }
    );
    clear->setToolTip ( "移除当前位置之前最近的一条按键标注" );
    clear->setIcon ( glyph ( Minus ) );
    keys->addWidget ( clear );
    style = makeButton (
        "显示样式",
        "captionStyle",
        []
        {
        }
    );
    style->setStyleSheet (
        "QPushButton{padding:6px 24px 6px 10px;}"
        "QPushButton::menu-indicator{image:url(:/chevron-down.svg);width:12px;height:8px;"
        "subcontrol-position:right center;right:8px;}"
    );
    keys->addWidget ( style );
    auto menu = new QMenu ( style );
    style->setMenu ( menu );
    const QStringList names{ "字符键", "修饰键", "组合键", "其他键" };
    for ( int i = 0; i < 4; ++i )
    {
        auto action = menu->addAction ( names[ i ] );
        action->setCheckable ( true );
        groups[ i ] = action;
        QObject::connect (
            action,
            &QAction::toggled,
            w,
            [ this ]
            {
                showAt ( seek->value () );
            }
        );
    }
    menu->addSeparator ();
    menu->addAction (
        "文字颜色…",
        w,
        [ this ]
        {
            auto color = QColorDialog::getColor ( ink, w, "按键文字颜色" );
            if ( color.isValid () )
            {
                ink = color;
                showAt ( seek->value () );
            }
        }
    );
    message = label ( "", "muted" );
    message->setWordWrap ( true );
    col->addWidget ( message );
    sink = new QVideoSink ( w );
    QObject::connect (
        sink,
        &QVideoSink::videoFrameChanged,
        w,
        [ this ] ( const QVideoFrame& frame )
        {
            if ( !frame.isValid () || !main )
                return;
            display->frame = frame.toImage ();
            showAt ( seek->value () );
        }
    );
}

VideoReplay::State::~State ()
{
    detach ();
    QObject::disconnect ( sink, nullptr, w, nullptr );
}
void VideoReplay::State::detach ()
{
    loaded = false;
    if ( main )
    {
        main->disconnect ( w );
        main->setVideoSink ( nullptr );
        delete main;
        main = nullptr;
    }
    delete other;
    other = nullptr;
}

void VideoReplay::State::configure ()
{
    const auto count   = qMin ( 2, int ( main->audioTracks ().size () ) );
    sources[ 0 ].index = sources[ 1 ].index = -1;
    if ( count > 0 && kind != Tracks::Silent )
    {
        int first              = kind == Tracks::Microphone || swapped ? 1 : 0;
        sources[ first ].index = 0;
        if ( count == 2 )
            sources[ !first ].index = 1;
    }
    for ( int i = 0; i < 2; ++i )
    {
        const auto&   s       = sources[ i ];
        const bool    enabled = s.index >= 0;
        const QString title   = i ? "麦克风" : "系统";
        s.name->setText (
            kind == Tracks::LocalFile && enabled ? QString ( "%1 · %2" ).arg ( title ).arg ( s.index + 1 ) : title
        );
        s.muted->setEnabled ( enabled );
        s.gain->setEnabled ( enabled );
        for ( QWidget* widget : std::array<QWidget*, 4>{ s.muted, s.gain, s.name, s.level } )
            widget->setVisible ( enabled );
    }
    role->setVisible ( count && kind == Tracks::LocalFile );
    route ();
}
void VideoReplay::State::route ()
{
    for ( const auto& s : sources )
    {
        s.level->setText ( QString::number ( s.gain->value () ) + "%" );
        if ( s.index < 0 )
            continue;
        auto player = s.index ? other : main;
        if ( player && player->audioOutput () )
        {
            player->audioOutput ()->setVolume ( s.gain->value () * .01f );
            player->audioOutput ()->setMuted ( s.muted->isChecked () );
        }
    }
}
void VideoReplay::State::playPause ()
{
    if ( !loaded )
        return;
    if ( main->isPlaying () )
        return w->pause ();
    if ( main->mediaStatus () == QMediaPlayer::EndOfMedia || seek->value () >= duration )
        seekTo ( 0 );
    if ( QGuiApplication::platformName () != "offscreen" )
        for ( const auto& s : sources )
        {
            if ( s.index < 0 )
                continue;
            auto player = s.index ? other : main;
            if ( player && !player->audioOutput () )
            {
                auto output = new QAudioOutput ( player );
                output->setMuted ( true );
                player->setAudioOutput ( output );
            }
        }
    route ();
    if ( other )
    {
        other->setPosition ( main->position () );
        other->play ();
    }
    main->play ();
}
void VideoReplay::State::seekTo ( int ms )
{
    if ( !loaded )
        return;
    main->setPosition ( ms );
    if ( other )
        other->setPosition ( ms );
    showAt ( ms );
}
void VideoReplay::State::showAt ( int ms )
{
    if ( !loaded )
        return;
    const QSignalBlocker block ( seek );
    seek->setValue ( ms );
    clock->setText ( stamp ( ms ) + " / " + stamp ( duration ) );
    auto it = captions.upperBound ( ms );
    clear->setEnabled ( it != captions.begin () );
    QString active;
    if ( it != captions.begin () )
    {
        --it;
        if ( ms - it.key () < 1500 && enabled ( it.value () ) )
            active = it.value ().text;
    }
    display->overlay  = badge ( display->frame.size (), active, ink );
    display->fraction = progress->isChecked () ? double ( ms ) / qMax<qint64> ( duration, 1 ) : -1;
    display->update ();
    const auto hint =
        captions.isEmpty ()
            ? QString ( "按键提示仅使用手动标注，显示 1.5 秒。" )
            : QString ( "共 %1 条标注%2" ).arg ( captions.size () ).arg ( active.isEmpty () ? "" : "  ·  " + active );
    if ( message->text () != hint )
        message->setText ( hint );
}

VideoReplay::VideoReplay ( QWidget* parent )
    : QWidget ( parent )
    , d ( std::make_unique<State> ( this ) )
{
}
VideoReplay::~VideoReplay () = default;
void VideoReplay::pause ()
{
    if ( d->other )
        d->other->pause ();
    if ( d->main )
        d->main->pause ();
}
void VideoReplay::open ( const QString& file, Tracks source, const QJsonObject& preferences, QSize content )
{
    d->detach ();
    d->path     = QFileInfo ( file ).absoluteFilePath ();
    d->kind     = source;
    d->content  = content;
    d->duration = 0;
    d->swapped  = false;
    d->captions.clear ();
    d->display->frame = {};
    d->display->update ();
    d->message->setText ( "正在载入录屏…" );
    setEnabled ( false );
    const auto format = preferences.value ( "PixMovie.playback.encodeFormat" ).toInt ();
    d->format->setCurrentIndex ( qMax ( 0, d->format->findData ( format ) ) );
    d->rate->setCurrentIndex ( 0 );
    d->edge->setCurrentIndex ( 0 );
    for ( int i = 0; i < 2; ++i )
    {
        auto& s           = d->sources[ i ];
        s.index           = -1;
        const auto prefix = QString ( "PixMovie.playback.audio.%1." ).arg ( i ? "microphone" : "system" );
        s.gain->setValue ( preferences.value ( prefix + "gain" ).toInt ( 100 ) );
        s.muted->setChecked ( preferences.value ( prefix + "muted" ).toBool () );
    }
    d->progress->setChecked ( preferences.value ( "PixMovie.playback.progress.enable" ).toBool () );
    d->ink = QColor ( "#" + preferences.value ( "PixMovie.playback.keyboard.fontColor" ).toString () );
    if ( !d->ink.isValid () )
        d->ink = Qt::white;
    // Only the all/none masks are unambiguous. No assumed bit ordering for partial masks.
    const auto mask = preferences.value ( "PixMovie.playback.keyboard.showKeyType" ).toInt ( 15 );
    for ( auto group : d->groups )
        group->setChecked ( mask != 0 );
    auto player = d->main = new QMediaPlayer ( this );
    player->setVideoSink ( d->sink );
    connect (
        player,
        &QMediaPlayer::errorOccurred,
        this,
        [ this ] ( QMediaPlayer::Error, const QString& )
        {
            d->loaded = false;
            d->message->setText ( "无法回放，请检查 MP4 文件和本地解码组件。" );
            setEnabled ( false );
            emit availabilityChanged ( false );
        }
    );
    connect (
        player,
        &QMediaPlayer::playingChanged,
        this,
        [ this ] ( bool playing )
        {
            d->play->setText ( playing ? "暂停" : "播放" );
            d->play->setIcon ( glyph ( playing ? Pause : Resume ) );
        }
    );
    connect (
        player,
        &QMediaPlayer::positionChanged,
        this,
        [ this ] ( qint64 ms )
        {
            if ( d->other && d->other->isPlaying () && qAbs ( d->other->position () - ms ) > 125 )
                d->other->setPosition ( ms );
            if ( !d->seek->isSliderDown () )
                d->showAt ( int ( ms ) );
        }
    );
    connect (
        player,
        &QMediaPlayer::mediaStatusChanged,
        this,
        [ this, player ] ( QMediaPlayer::MediaStatus status )
        {
            if ( status == QMediaPlayer::EndOfMedia && d->other )
                d->other->pause ();
            if ( status != QMediaPlayer::LoadedMedia || d->loaded )
                return;
            if ( !player->hasVideo () || player->duration () <= 0 || player->duration () > INT_MAX
                 || player->audioTracks ().size () > 2 )
            {
                d->message->setText ( "需要带画面的 MP4 文件，最多支持两条音轨。" );
                emit availabilityChanged ( false );
                return;
            }
            d->duration = player->duration ();
            d->seek->setRange ( 0, int ( d->duration ) );
            player->setActiveAudioTrack ( player->hasAudio () ? 0 : -1 );
            if ( player->audioTracks ().size () == 2 )
            {
                auto other = d->other = new QMediaPlayer ( this );
                connect (
                    other,
                    &QMediaPlayer::mediaStatusChanged,
                    other,
                    [ other ] ( auto phase )
                    {
                        if ( phase == QMediaPlayer::LoadedMedia )
                        {
                            other->setActiveVideoTrack ( -1 );
                            other->setActiveAudioTrack ( 1 );
                        }
                    }
                );
                other->setSource ( player->source () );
            }
            d->configure ();
            d->loaded = true;
            setEnabled ( true );
            d->showAt ( 0 );
            player->pause ();
            emit availabilityChanged ( true );
        }
    );
    player->setSource ( QUrl::fromLocalFile ( d->path ) );
}
bool VideoReplay::ready () const
{
    return d->loaded;
}
QString VideoReplay::suffix () const
{
    return d->format->currentText ().toLower ();
}
bool VideoReplay::needsExport () const
{
    if ( !ready () )
        return false;
    if ( d->progress->isChecked () || suffix () != "mp4" || d->other || d->rate->currentIndex () > 0
         || d->edge->currentIndex () > 0 )
        return true;
    for ( const auto& s : d->sources )
        if ( s.index >= 0 && s.percent () != 100 )
            return true;
    for ( const auto& caption : std::as_const ( d->captions ) )
        if ( d->enabled ( caption ) )
            return true;
    return false;
}

QStringList VideoReplay::State::arguments ( const QString& folder, const QString& output, QString& error ) const
{
    QStringList args{ "-nostdin", "-v", "error", "-progress", "pipe:1", "-protocol_whitelist", "file", "-i", path };
    QStringList filters;
    const auto  size = !display->frame.isNull () ? display->frame.size ()
                                                 : main->metaData ().value ( QMediaMetaData::Resolution ).toSize ();
    if ( size.isEmpty () )
    {
        error = "无法取得视频尺寸。";
        return {};
    }
    QString video = "[0:v:0]";
    if ( progress->isChecked () )
    {
        const int h = stripe ( size );
        filters
            << video + QString ( "drawbox=y=ih-%1:w=iw:h=%1:color=0x273749:t=fill[track]" ).arg ( h )
            << QString ( "color=0x18cfb4:s=%1x%2[bar]" ).arg ( size.width () ).arg ( h )
            << QString ( "[track][bar]overlay=x='-w+w*min(1,t*1000/%1)':y=H-h:shortest=1[progress]" ).arg ( duration );
        video = "[progress]";
    }
    // A short timeline of transparent and labelled sprites avoids decoding the
    // entire recording into memory. All manifest entries use generated names.
    QMap<int, QString> events;
    for ( auto it = captions.cbegin (); it != captions.cend (); ++it )
    {
        if ( it.key () >= duration )
            continue;
        if ( !events.isEmpty () && events.lastKey () > it.key () )
            events.remove ( events.lastKey () );
        events[ it.key () ] = enabled ( it.value () ) ? it.value ().text : QString ();
        events[ qMin<qint64> ( it.key () + 1500LL, duration ) ] = {};
    }
    if ( std::any_of (
             events.cbegin (),
             events.cend (),
             [] ( const QString& value )
             {
                 return !value.isEmpty ();
             }
         ) )
    {
        events[ 0 ];
        events[ int ( duration ) ] = {};
        QDir  temp ( folder );
        QFile manifest ( temp.filePath ( "cues.ffconcat" ) );
        if ( !manifest.open ( QIODevice::WriteOnly ) )
        {
            error = manifest.errorString ();
            return {};
        }
        QByteArray list   = "ffconcat version 1.0\n";
        int        index  = 0;
        const int  height = badge ( size, "A", ink ).height ();
        for ( auto it = events.cbegin (); it != events.cend (); ++it )
        {
            const auto caption = badge ( size, it.value (), ink );
            QImage     sprite ( size.width (), height, QImage::Format_ARGB32 );
            sprite.fill ( Qt::transparent );
            if ( !caption.isNull () )
            {
                QPainter p ( &sprite );
                p.drawImage ( ( size.width () - caption.width () ) / 2, 0, caption );
            }
            const auto file = "cue" + QString::number ( index++ ) + ".png";
            if ( !sprite.save ( temp.filePath ( file ) ) )
            {
                error = "无法准备按键标注，请检查临时文件夹。";
                return {};
            }
            list += "file " + file.toUtf8 () + "\noption framerate 1000\n";
            auto next = std::next ( it );
            if ( next != events.cend () )
                list += "duration " + QByteArray::number ( ( next.key () - it.key () ) / 1000., 'f', 3 ) + "\n";
        }
        if ( manifest.write ( list ) != list.size () || !manifest.flush () )
        {
            error = manifest.errorString ();
            return {};
        }
        manifest.close ();
        args << "-f" << "concat" << "-safe" << "0" << "-protocol_whitelist" << "file" << "-i" << manifest.fileName ();
        filters
            << video
                   + QString ( "[1:v]overlay=x=0:y=max(0\\,H-h-%1):eof_action=pass[keys]" ).arg ( size.height () / 18 );
        video = "[keys]";
    }
    const auto  type = w->suffix ();
    const int   fps  = rate->currentData ().toInt ();
    const int   cap  = edge->currentData ().toInt ();
    QStringList transforms;
    auto        original = size;
    // MP4 pads an odd crop to even pixels. Preserve the actual selection
    // when exporting an animation, including a single odd edge.
    if ( type != "mp4" && !content.isEmpty () && content != size && content.boundedTo ( size ) == content )
    {
        transforms << QString ( "crop=%1:%2:0:0:exact=1" ).arg ( content.width () ).arg ( content.height () );
        original = content;
    }
    if ( fps > 0 )
        transforms << QString ( "fps=%1:round=near:eof_action=pass" ).arg ( fps );
    if ( cap > 0 && qMax ( original.width (), original.height () ) > cap )
    {
        auto target = VideoEncoder::scaledSize ( original, cap );
        if ( type == "mp4" )
            target = QSize ( target.width () & ~1, target.height () & ~1 );
        transforms << QString ( "scale=%1:%2:flags=lanczos" ).arg ( target.width () ).arg ( target.height () )
                   << "setsar=1";
    }
    if ( !transforms.isEmpty () )
    {
        filters << video + transforms.join ( "," ) + "[resampled]";
        video = "[resampled]";
    }
    if ( type == "gif" )
    {
        filters << video + "split[image][palette]" << "[palette]palettegen=stats_mode=single:max_colors=192[colors]"
                << "[image][colors]paletteuse=new=1:dither=bayer:bayer_scale=3[gif]";
        video = "[gif]";
    }
    QStringList tracks;
    if ( type == "mp4" )
    {
        for ( const auto& s : sources )
        {
            if ( s.percent () <= 0 )
                continue;
            const auto id = QString ( "[sound%1]" ).arg ( s.index );
            filters << QString ( "[0:a:%1]volume=%2" ).arg ( s.index ).arg ( s.percent () / 100., 0, 'f', 2 ) + id;
            tracks << id;
        }
        if ( tracks.size () == 2 )
            filters << tracks.join ( "" ) + "amix=inputs=2:normalize=0:duration=longest[mix]";
    }
    if ( !filters.isEmpty () )
        args << "-filter_complex_threads" << "2" << "-filter_complex" << filters.join ( ";" );
    const bool copy = video == "[0:v:0]";
    args << "-map" << ( copy ? QString ( "0:v:0" ) : video ) << "-map_metadata" << "-1" << "-sn" << "-dn";
    if ( tracks.isEmpty () )
        args << "-an";
    else
        args << "-map" << ( tracks.size () == 1 ? tracks.first () : QString ( "[mix]" ) ) << "-c:a" << "aac" << "-b:a"
             << "160k";
    if ( type == "gif" )
        args << "-c:v" << "gif" << "-loop" << "0";
    else if ( type == "apng" )
        args << "-c:v" << "apng" << "-pix_fmt" << "rgb24" << "-plays" << "0" << "-f" << "apng";
    else if ( type == "webp" )
        args << "-c:v" << "libwebp" << "-compression_level" << "2" << "-quality" << "84" << "-loop" << "0" << "-f"
             << "webp";
    else
    {
        if ( copy )
            args << "-c:v" << "copy";
        else
            args << "-c:v" << "libx264" << "-preset" << "veryfast" << "-threads" << "4" << "-crf" << "19" << "-pix_fmt"
                 << "yuv420p";
        args << "-movflags" << "+faststart";
        if ( !copy )
            args << "-movie_timescale" << "24000" << "-video_track_timescale" << "24000";
    }
    return args << output;
}
bool VideoReplay::exportTo ( const QString& destination, QString& error )
{
    error.clear ();
    const QFileInfo target ( destination );
    if ( !ready () || QFileInfo ( d->path ) == target || target.suffix ().toLower () != suffix () )
    {
        error = "请选择与源文件不同的位置，并检查导出格式。";
        return false;
    }
    pause ();
    if ( !target.absoluteDir ().exists () )
    {
        error = "保存目录不存在。";
        return false;
    }
    QTemporaryDir temp ( target.absoluteDir ().filePath ( ".astrashot-XXXXXX" ) );
    if ( !temp.isValid () )
    {
        error = "无法创建导出文件，请检查保存目录。";
        return false;
    }
    const auto output = temp.filePath ( "export." + suffix () );
    const auto args   = d->arguments ( temp.path (), output, error );
    if ( args.isEmpty () )
        return false;
    QProgressDialog progress ( "正在导出录屏…", "取消", 0, 100, this );
    progress.setWindowModality ( Qt::WindowModal );
    progress.setAutoClose ( false );
    progress.setMinimumDuration ( 400 );
    progress.setValue ( 0 );
    QProcess   encoder;
    QEventLoop loop;
    connect ( &encoder, &QProcess::finished, &loop, &QEventLoop::quit );
    connect ( &encoder, &QProcess::errorOccurred, &loop, &QEventLoop::quit );
    connect ( &progress, &QProgressDialog::canceled, &encoder, &QProcess::kill );
    connect (
        &encoder,
        &QProcess::readyReadStandardOutput,
        &progress,
        [ & ]
        {
            while ( encoder.canReadLine () )
            {
                const auto line = encoder.readLine ();
                if ( line.startsWith ( "out_time_us=" ) )
                    progress.setValue (
                        qBound ( 0, int ( line.mid ( 12 ).trimmed ().toLongLong () / ( d->duration * 10 ) ), 99 )
                    );
            }
        }
    );
    const auto program = VideoEncoder::executable ();
    if ( program.isEmpty () )
    {
        error = "未找到 FFmpeg。";
        return false;
    }
    encoder.start ( program, args, QIODevice::ReadOnly );
    if ( encoder.state () != QProcess::NotRunning )
        loop.exec ();
    if ( progress.wasCanceled () )
    {
        error = "已取消导出。";
        return false;
    }
    if ( encoder.exitStatus () != QProcess::NormalExit || encoder.exitCode () != 0 || QFileInfo ( output ).size () < 1 )
    {
        error = "导出失败。" + QString::fromUtf8 ( encoder.readAllStandardError () ).right ( 480 );
        return false;
    }
    if ( !target.exists () && QFile::rename ( output, destination ) )
        return true;
    QSaveFile out ( destination );
    QFile     source ( output );
    if ( !source.open ( QIODevice::ReadOnly ) || !out.open ( QIODevice::WriteOnly ) )
    {
        error = source.isOpen () ? out.errorString () : source.errorString ();
        return false;
    }
    while ( !source.atEnd () )
    {
        const auto block = source.read ( 1024 * 1024 );
        if ( block.isEmpty () || out.write ( block ) != block.size () )
        {
            error = block.isEmpty () ? source.errorString () : out.errorString ();
            return false;
        }
    }
    if ( out.commit () )
        return true;
    error = out.errorString ();
    return false;
}

void VideoReplay::openLocal ( QWidget* parent, const QJsonObject& preferences )
{
    const auto file = QFileDialog::getOpenFileName (
        parent,
        "打开本地录屏",
        QStandardPaths::writableLocation ( QStandardPaths::MoviesLocation ),
        "MP4 (*.mp4)"
    );
    if ( file.isEmpty () )
        return;
    QDialog dialog ( parent );
    dialog.setWindowTitle ( "录屏回放 · AstraShot" );
    dialog.resize ( 684, 540 );
    auto layout = new QVBoxLayout ( &dialog );
    auto panel  = new VideoReplay ( &dialog );
    layout->addWidget ( panel, 1 );
    auto row  = new QHBoxLayout;
    auto note = label ( "按音轨编号分配系统和麦克风，可点击换轨。", "muted" );
    note->setWordWrap ( true );
    row->addWidget ( note, 1 );
    auto save = button (
        "导出",
        Save,
        "primary",
        [ & ]
        {
            panel->pause ();
            const auto      ext = panel->suffix ();
            const QFileInfo input ( file );
            const auto      output = input.absoluteDir ().filePath ( input.completeBaseName () + "_edited." + ext );
            auto            path =
                QFileDialog::getSaveFileName ( &dialog, "导出录屏", output, ext.toUpper () + " (*." + ext + ")" );
            if ( path.isEmpty () )
                return;
            if ( QFileInfo ( path ).suffix ().isEmpty () )
                path += "." + ext;
            QString error;
            if ( panel->exportTo ( path, error ) )
                note->setText ( "已保存到 " + QDir::toNativeSeparators ( path ) );
            else
                note->setText ( error );
        }
    );
    save->setEnabled ( false );
    connect ( panel, &VideoReplay::availabilityChanged, save, &QPushButton::setEnabled );
    row->addWidget ( save );
    layout->addLayout ( row );
    panel->open ( file, Tracks::LocalFile, preferences );
    dialog.exec ();
}
