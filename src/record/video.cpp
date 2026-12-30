#include "video.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

QString VideoEncoder::executable ()
{
#ifdef Q_OS_WIN
    const QFileInfo bundled ( QCoreApplication::applicationDirPath () + "/Tools/FFmpeg/ffmpeg.exe" );
    if ( bundled.isFile () && bundled.isExecutable () )
        return bundled.absoluteFilePath ();
#endif
    return QStandardPaths::findExecutable ( "ffmpeg" );
}

VideoEncoder::VideoEncoder ( QObject* parent )
    : QObject ( parent )
{
    timeout.setSingleShot ( true );
    connect (
        &timeout,
        &QTimer::timeout,
        this,
        [ this ]
        {
            if ( muxing )
                keepVideo ();
            else
                finish ( "写入视频超时，请检查磁盘空间和 FFmpeg。" );
        }
    );
    connect (
        &mux,
        &QProcess::errorOccurred,
        this,
        [ this ] ( auto reason )
        {
            if ( !finished && reason == QProcess::FailedToStart )
                keepVideo ();
        }
    );
    connect (
        &mux,
        &QProcess::finished,
        this,
        [ this ] ( int code, QProcess::ExitStatus status )
        {
            if ( finished )
                return;
            if ( code || status != QProcess::NormalExit || QFileInfo ( combined ).size () <= 0 )
                return keepVideo ();
            QFile::remove ( file );
            file  = combined;
            muxed = true;
            finish ( {} );
        }
    );
    connect (
        &encoder,
        &QProcess::bytesWritten,
        this,
        [ this ] ( qint64 )
        {
            if ( !queue.isEmpty () && encoder.bytesToWrite () + frameBytes <= pipeBudget )
                drain ();
        }
    );
    connect (
        &encoder,
        &QProcess::readyReadStandardError,
        this,
        [ this ]
        {
            diagnostic = ( diagnostic + encoder.readAllStandardError () ).right ( 1400 );
        }
    );
    connect (
        &encoder,
        &QProcess::errorOccurred,
        this,
        [ this ] ( auto reason )
        {
            if ( reason == QProcess::FailedToStart )
                finish ( "无法启动 FFmpeg。" + encoder.errorString () );
            else if ( reason == QProcess::WriteError )
                finish ( "无法写入编码器。" + QString::fromUtf8 ( diagnostic ) );
        }
    );
    connect (
        &encoder,
        &QProcess::finished,
        this,
        [ this ] ( int code, QProcess::ExitStatus status )
        {
            if ( finished )
                return;
            diagnostic += encoder.readAllStandardError ();
            if ( !stopped || written != frames || code != 0 || status != QProcess::NormalExit || !frames
                 || QFileInfo ( file ).size () <= 0 )
                finish (
                    "录制文件未生成，请检查 FFmpeg 编码器和磁盘空间。\n" + QString::fromUtf8 ( diagnostic ).trimmed ()
                );
            else if ( pcm.isOpen () )
                multiplex ();
            else
                finish ( {} );
        }
    );
}
VideoEncoder::~VideoEncoder ()
{
    discard ();
}
void VideoEncoder::finish ( QString error )
{
    if ( finished )
        return;
    finished = true;
    valid    = error.isEmpty ();
    timeout.stop ();
    if ( encoder.state () != QProcess::NotRunning )
        encoder.kill ();
    if ( mux.state () != QProcess::NotRunning )
        mux.kill ();
    if ( !pcm.fileName ().isEmpty () )
        pcm.remove ();
    emit complete ( error );
}
void VideoEncoder::discard ()
{
    finished = true;
    timeout.stop ();
    for ( auto process : { &encoder, &mux } )
        if ( process->state () != QProcess::NotRunning )
        {
            process->kill ();
            process->waitForFinished ( 1500 );
        }
    if ( !pcm.fileName ().isEmpty () && pcm.exists () )
        pcm.remove ();
}
QSize VideoEncoder::scaledSize ( QSize size, int longestEdge )
{
    if ( qMax ( size.width (), size.height () ) > longestEdge )
        size.scale ( longestEdge, longestEdge, Qt::KeepAspectRatio );
    return size.expandedTo ( QSize ( 2, 2 ) );
}
bool VideoEncoder::start ( QRect source, Format type, QString& error )
{
    return start ( source, type, error, 20, 1920 );
}
bool VideoEncoder::start ( QRect source, Format type, QString& error, int frameRate, int longestEdge )
{
    const auto program = executable ();
    if ( program.isEmpty () )
    {
        error = "缺少系统 FFmpeg，请安装 ffmpeg。";
        return false;
    }
    if ( source.width () < 2 || source.height () < 2 )
    {
        error = "录制范围太小，请重新框选。";
        return false;
    }
    if ( !folder.isValid () )
    {
        error = "无法创建临时视频目录。";
        return false;
    }
    crop            = source;
    const bool gif  = type == Format::Gif;
    const bool webp = type == Format::WebP;
    fps             = gif ? 12 : webp ? 20 : qBound ( 5, frameRate, 60 );
    output          = scaledSize ( crop.size (), gif || webp ? 960 : qBound ( 640, longestEdge, 3840 ) );
    frameBytes      = qint64 ( output.width () ) * output.height () * 4;
    // Bound both the pipe and the separate sample queue. Missed intervals
    // reference the last good frame, never a copy per missing time slot.
    pipeBudget       = qMax ( 2 * frameBytes, qMin ( qint64 ( 12 * 1024 * 1024 ), frameBytes * fps / 4 ) );
    maxQueue         = qBound ( 2, int ( 48 * 1024 * 1024 / frameBytes ), fps );
    extension        = gif ? "gif" : webp ? "webp" : "mp4";
    file             = folder.filePath ( "clip." + extension );
    QStringList args = {
        "-hide_banner",
        "-loglevel",
        "error",
        "-nostdin",
        "-f",
        "rawvideo",
        "-pixel_format",
        "bgr0",
        "-video_size",
        QString ( "%1x%2" ).arg ( output.width () ).arg ( output.height () ),
        "-framerate",
        QString::number ( fps ),
        "-i",
        "pipe:0",
        "-map",
        "0:v:0",
        "-an",
        "-sn",
        "-dn",
        "-map_metadata",
        "-1"
    };
    if ( gif )
    {
        // Per-frame palettes keep memory bounded for changing desktop content.
        args << "-filter_threads" << "2" << "-vf"
             << "split[a][b];[a]palettegen=stats_mode=single:max_colors=192[p];[b][p]paletteuse=new=1:dither=bayer:"
                "bayer_scale=3"
             << "-c:v" << "gif" << "-loop" << "0";
    }
    else if ( webp )
    {
        // Use the frame encoder and streaming WebP muxer, without retaining
        // the full animation in the encoder's optimisation buffer.
        args << "-c:v" << "libwebp" << "-compression_level" << "2" << "-quality" << "84"
             << "-pix_fmt" << "yuv420p" << "-loop" << "0" << "-f" << "webp";
    }
    else
    {
        // Both MP4 clocks use a multiple of every selectable frame rate.
        // A millisecond edit list can otherwise round off the last frame.
        const auto preset = fps > 30 || qMax ( output.width (), output.height () ) > 1920 ? "superfast" : "veryfast";
        args << "-vf" << "pad=ceil(iw/2)*2:ceil(ih/2)*2" << "-c:v" << "libx264" << "-preset" << preset << "-threads"
             << "4" << "-crf" << "19" << "-pix_fmt" << "yuv420p" << "-movflags" << "+faststart"
             << "-movie_timescale" << "24000" << "-video_track_timescale" << "24000";
    }
    args << file;
    encoder.start ( program, args, QIODevice::ReadWrite );
    return true;
}
bool VideoEncoder::writable () const
{
    return !finished && !stopped && queue.size () < maxQueue;
}
void VideoEncoder::drain ()
{
    if ( finished || channelClosed )
        return;
    while ( !queue.isEmpty () && encoder.bytesToWrite () + frameBytes <= pipeBudget )
    {
        auto& run = queue.head ();
        if ( encoder.write ( reinterpret_cast<const char*> ( run.image.constBits () ), frameBytes ) != frameBytes )
            return finish ( "向 FFmpeg 传送画面失败。" );
        if ( ++written == run.through )
            queue.dequeue ();
    }
    // QProcess closes stdin after its buffered writes finish. Our own runs
    // must all be handed to QProcess before requesting that close.
    if ( stopped && queue.isEmpty () )
    {
        channelClosed = true;
        encoder.closeWriteChannel ();
    }
}
void VideoEncoder::holdUntil ( int target )
{
    if ( target <= frames || stopped || finished || previous.isNull () )
        return;
    if ( queue.isEmpty () )
        queue.enqueue ( { previous, target } );
    else
        queue.back ().through = target;
    repeated += target - frames;
    frames = target;
    drain ();
}
bool VideoEncoder::push ( const QImage& frame, QString& error )
{
    return pushAt ( frame, frames + 1, error );
}
bool VideoEncoder::pushResume ( const QImage& frame, QString& error )
{
    // A busy encoder must not carry the old picture across a resume. Keep the
    // queue bounded by merging the shortest unwritten interior run into its
    // predecessor. The head may be partly written. Preserve the tail if possible.
    if ( !finished && !stopped && queue.size () >= maxQueue && queue.size () >= 2 && frame.rect ().contains ( crop ) )
    {
        auto span = [ this ] ( int i )
        {
            return queue.at ( i ).through - queue.at ( i - 1 ).through;
        };
        int merge = 1;
        for ( int i = 2; i + 1 < queue.size (); ++i )
            if ( span ( i ) < span ( merge ) )
                merge = i;
        queue[ merge - 1 ].through = queue.at ( merge ).through;
        queue.removeAt ( merge );
        previous = queue.constLast ().image;
        ++repeated;
    }
    return push ( frame, error );
}
bool VideoEncoder::pushAt ( const QImage& frame, int target, QString& error )
{
    if ( !writable () || target <= frames )
    {
        error = "编码器暂时无法接收画面。";
        return false;
    }
    if ( !frame.rect ().contains ( crop ) )
    {
        error = "共享画面的大小已变化。";
        return false;
    }
    auto picture = frame.rect () == crop ? frame : frame.copy ( crop );
    if ( picture.size () != output )
        picture = picture.scaled ( output, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
    if ( picture.format () != QImage::Format_RGB32 )
        picture = picture.convertToFormat ( QImage::Format_RGB32 );
    if ( picture.isNull () || picture.sizeInBytes () != frameBytes )
    {
        error = "无法准备录制画面。";
        return false;
    }
    // Fill holes with the previous sample, not with an image from the future.
    holdUntil ( target - 1 );
    if ( finished )
        return false;
    queue.enqueue ( { picture, target } );
    previous = picture;
    frames   = target;
    drain ();
    return !finished;
}
namespace
{
constexpr qint64 samplesPerSecond = 48000, bytesPerSample = 4;
qint64           audioBytes ( qint64 ns )
{
    return ns * samplesPerSecond / 1000000000LL * bytesPerSample;
}
} // namespace
bool VideoEncoder::enableAudio ( QString& error )
{
    if ( extension != "mp4" || stopped || finished || pcm.isOpen () )
    {
        error = "录制已结束或音轨已经打开。";
        return false;
    }
    pcm.setFileName ( folder.filePath ( "sound.pcm" ) );
    if ( !pcm.open ( QIODevice::WriteOnly | QIODevice::NewOnly ) )
    {
        error = "无法创建临时音频文件，请检查磁盘空间。";
        return false;
    }
    return true;
}
bool VideoEncoder::resizeAudio ( qint64 bytes, QString& error )
{
    if ( pcm.isOpen () && pcm.resize ( bytes ) && pcm.seek ( bytes ) )
        return true;
    error = "无法写入录音，请检查磁盘空间。";
    return false;
}
bool VideoEncoder::alignAudio ( qint64 throughNs, QString& error )
{
    return resizeAudio ( audioBytes ( throughNs ), error );
}
bool VideoEncoder::appendAudio ( const QByteArray& data, qint64 throughNs, QString& error )
{
    if ( !pcm.isOpen () || stopped || finished || data.size () % bytesPerSample )
    {
        error = "音频数据不完整，已停止采音。";
        return false;
    }
    if ( data.isEmpty () )
        return true;
    const auto end   = audioBytes ( throughNs );
    const auto start = end - data.size ();
    // Preserve continuous PCM. Packet arrivals jitter, so correct only
    // larger gaps or overruns. At each pause we align exactly to the clock.
    constexpr auto jitter = bytesPerSample * samplesPerSecond / 20;
    if ( start > pcm.pos () + jitter && !resizeAudio ( start, error ) )
        return false;
    const qint64 count = qBound<qint64> ( 0, end + jitter - pcm.pos (), data.size () );
    if ( count && pcm.write ( data.constData (), count ) != count )
    {
        error = "录音写入失败，请检查磁盘空间。";
        return false;
    }
    receivedAudio |= count > 0;
    return true;
}
void VideoEncoder::keepVideo ()
{
    soundWarning = "未能生成音轨，已保留无声画面。";
    finish ( {} );
}
void VideoEncoder::multiplex ()
{
    // Discard the PCM as soon as the second pass completes. The silent
    // video remains intact until the new container has successfully closed.
    QString error;
    if ( !receivedAudio || !resizeAudio ( qint64 ( frames ) * samplesPerSecond / fps * bytesPerSample, error )
         || !pcm.flush () )
        return keepVideo ();
    pcm.close ();
    combined = folder.filePath ( "with-sound.mp4" );
    muxing   = true;
    timeout.start ( 180000 );
    mux.setStandardErrorFile ( QProcess::nullDevice () );
    mux.setStandardOutputFile ( QProcess::nullDevice () );
    mux.start (
        encoder.program (),
        { "-nostdin",
            "-v",
            "error",
            "-i",
            file,
            "-f",
            "s16le",
            "-ar",
            "48000",
            "-ac",
            "2",
            "-i",
            pcm.fileName (),
            "-map",
            "0:v:0",
            "-map",
            "1:a:0",
            "-map_metadata",
            "-1",
            "-sn",
            "-dn",
            "-c:v",
            "copy",
            "-c:a",
            "aac",
            "-b:a",
            "160k",
            "-movie_timescale",
            "24000",
            "-video_track_timescale",
            "24000",
            "-movflags",
            "+faststart",
            combined },
        QIODevice::ReadOnly
    );
}
void VideoEncoder::finalize ()
{
    if ( finished || stopped )
        return;
    stopped = true;
    timeout.start ( 90000 );
    drain ();
}
bool VideoEncoder::save ( const QString& path, QString& error ) const
{
    if ( !valid )
    {
        error = "文件尚未就绪。";
        return false;
    }
    QFile     in ( file );
    QSaveFile out ( path );
    if ( !in.open ( QIODevice::ReadOnly ) )
    {
        error = in.errorString ();
        return false;
    }
    if ( !out.open ( QIODevice::WriteOnly ) )
    {
        error = out.errorString ();
        return false;
    }
    QByteArray buffer ( 1024 * 1024, Qt::Uninitialized );
    for ( ;; )
    {
        auto read = in.read ( buffer.data (), buffer.size () );
        if ( read < 0 )
        {
            error = in.errorString ();
            return false;
        }
        if ( !read )
            break;
        if ( out.write ( buffer.constData (), read ) != read )
        {
            error = out.errorString ();
            return false;
        }
    }
    if ( !out.commit () )
    {
        error = out.errorString ();
        return false;
    }
    return true;
}
