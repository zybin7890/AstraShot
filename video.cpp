#include "video.h"
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

VideoEncoder::VideoEncoder(QObject *parent):QObject(parent) {
    timeout.setSingleShot(true);
    connect(&timeout,&QTimer::timeout,this,[this]{finish("写入视频超时，请检查磁盘空间和 FFmpeg。");});
    connect(&encoder,&QProcess::bytesWritten,this,[this](qint64){
        if(!queue.isEmpty() && encoder.bytesToWrite()+frameBytes<=pipeBudget)drain();
    });
    connect(&encoder,&QProcess::readyReadStandardError,this,[this]{
        diagnostic=(diagnostic+encoder.readAllStandardError()).right(1400);
    });
    connect(&encoder,&QProcess::errorOccurred,this,[this](auto reason){
        if(reason==QProcess::FailedToStart) finish("无法启动 FFmpeg。"+encoder.errorString());
        else if(reason==QProcess::WriteError) finish("无法写入编码器。"+QString::fromUtf8(diagnostic));
    });
    connect(&encoder,&QProcess::finished,this,[this](int code,QProcess::ExitStatus status){
        if(finished) return;
        diagnostic+=encoder.readAllStandardError();
        if(!stopped || written!=frames || code!=0 || status!=QProcess::NormalExit || !frames || QFileInfo(file).size()<=0)
            finish("录制文件未生成，请检查 FFmpeg 编码器和磁盘空间。\n"+QString::fromUtf8(diagnostic).trimmed());
        else finish({});
    });
}
VideoEncoder::~VideoEncoder() {discard();}
void VideoEncoder::finish(QString error) {
    if(finished) return;
    finished=true;valid=error.isEmpty();
    timeout.stop();
    if(encoder.state()!=QProcess::NotRunning) encoder.kill();
    emit complete(error);
}
void VideoEncoder::discard() {
    finished=true;
    timeout.stop();
    if(encoder.state()!=QProcess::NotRunning) {
        encoder.kill();
        encoder.waitForFinished(1500);
    }
}
QSize VideoEncoder::scaledSize(QSize size,int longestEdge) {
    if(qMax(size.width(),size.height())>longestEdge)
        size.scale(longestEdge,longestEdge,Qt::KeepAspectRatio);
    return size.expandedTo(QSize(2,2));
}
bool VideoEncoder::start(QRect source,Format type,QString &error) {
    return start(source,type,error,20,1920);
}
bool VideoEncoder::start(QRect source,Format type,QString &error,int frameRate,int longestEdge) {
    auto program=QStandardPaths::findExecutable("ffmpeg");
    if(program.isEmpty()) {error="缺少系统 FFmpeg，请安装 ffmpeg。";return false;}
    if(source.width()<2 || source.height()<2) {error="录制范围太小，请重新框选。";return false;}
    if(!folder.isValid()) {error="无法创建临时视频目录。";return false;}
    crop=source;
    const bool gif=type==Format::Gif;
    const bool webp=type==Format::WebP;
    fps=gif?12:webp?20:qBound(5,frameRate,60);
    output=scaledSize(crop.size(),gif||webp?960:qBound(640,longestEdge,2560));
    frameBytes=qint64(output.width())*output.height()*4;
    // Bound both the pipe and the separate sample queue. Missed intervals
    // reference the last good frame, never a copy per missing time slot.
    pipeBudget=qMax(2*frameBytes,qMin(qint64(12*1024*1024),frameBytes*fps/4));
    maxQueue=qBound(2,int(48*1024*1024/frameBytes),fps);
    extension=gif?"gif":webp?"webp":"mp4";
    file=folder.filePath("clip."+extension);
    QStringList args={"-hide_banner","-loglevel","error","-nostdin","-f","rawvideo","-pixel_format","bgr0",
        "-video_size",QString("%1x%2").arg(output.width()).arg(output.height()),
        "-framerate",QString::number(fps),"-i","pipe:0","-map","0:v:0","-an","-sn","-dn","-map_metadata","-1"};
    if(gif) {
        // Per-frame palettes keep memory bounded for changing desktop content.
        args<< "-filter_threads"<<"2"<<"-vf"
            <<"split[a][b];[a]palettegen=stats_mode=single:max_colors=192[p];[b][p]paletteuse=new=1:dither=bayer:bayer_scale=3"
            <<"-c:v"<<"gif"<<"-loop"<<"0";
    } else if(webp) {
        // Use the frame encoder and streaming WebP muxer, without retaining
        // the full animation in the encoder's optimisation buffer.
        args<<"-c:v"<<"libwebp"<<"-compression_level"<<"2"<<"-quality"<<"84"
            <<"-pix_fmt"<<"yuv420p"<<"-loop"<<"0"<<"-f"<<"webp";
    } else {
        // Both MP4 clocks use a multiple of every selectable frame rate.
        // A millisecond edit list can otherwise round off the last frame.
        const auto preset=fps>30 || qMax(output.width(),output.height())>1920?"superfast":"veryfast";
        args<<"-vf"<<"pad=ceil(iw/2)*2:ceil(ih/2)*2"<<"-c:v"<<"libx264"<<"-preset"<<preset
            <<"-threads"<<"4"<<"-crf"<<"19"<<"-pix_fmt"<<"yuv420p"<<"-movflags"<<"+faststart"
            <<"-movie_timescale"<<"24000"<<"-video_track_timescale"<<"24000";
    }
    args<<file;
    encoder.start(program,args,QIODevice::ReadWrite);
    return true;
}
bool VideoEncoder::writable() const {
    return !finished && !stopped && queue.size()<maxQueue;
}
void VideoEncoder::drain() {
    if(finished || channelClosed)return;
    while(!queue.isEmpty() && encoder.bytesToWrite()+frameBytes<=pipeBudget) {
        auto &run=queue.head();
        if(encoder.write(reinterpret_cast<const char*>(run.image.constBits()),frameBytes)!=frameBytes)
            return finish("向 FFmpeg 传送画面失败。");
        if(++written==run.through)queue.dequeue();
    }
    // QProcess closes stdin after its buffered writes finish. Our own runs
    // must all be handed to QProcess before requesting that close.
    if(stopped && queue.isEmpty()) {
        channelClosed=true;
        encoder.closeWriteChannel();
    }
}
void VideoEncoder::holdUntil(int target) {
    if(target<=frames || stopped || finished || previous.isNull())return;
    if(queue.isEmpty())queue.enqueue({previous,target});
    else queue.back().through=target;
    repeated+=target-frames;
    frames=target;
    drain();
}
bool VideoEncoder::push(const QImage &frame,QString &error) {
    return pushAt(frame,frames+1,error);
}
bool VideoEncoder::pushAt(const QImage &frame,int target,QString &error) {
    if(!writable() || target<=frames) {error="编码器暂时无法接收画面。";return false;}
    if(!frame.rect().contains(crop)) {error="共享画面的大小已变化。";return false;}
    auto picture=frame.rect()==crop?frame:frame.copy(crop);
    if(picture.size()!=output)picture=picture.scaled(output,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    if(picture.format()!=QImage::Format_RGB32)picture=picture.convertToFormat(QImage::Format_RGB32);
    if(picture.isNull() || picture.sizeInBytes()!=frameBytes) {
        error="无法准备录制画面。";return false;
    }
    // Fill holes with the previous sample, not with an image from the future.
    holdUntil(target-1);
    if(finished)return false;
    queue.enqueue({picture,target});
    previous=picture;
    frames=target;
    drain();
    return !finished;
}
void VideoEncoder::finalize() {
    if(finished || stopped)return;
    stopped=true;
    timeout.start(90000);
    drain();
}
bool VideoEncoder::save(const QString &path,QString &error) const {
    if(!valid) {error="文件尚未就绪。";return false;}
    QFile in(file);
    QSaveFile out(path);
    if(!in.open(QIODevice::ReadOnly)) {error=in.errorString();return false;}
    if(!out.open(QIODevice::WriteOnly)) {error=out.errorString();return false;}
    QByteArray buffer(1024*1024,Qt::Uninitialized);
    for(;;) {
        auto read=in.read(buffer.data(),buffer.size());
        if(read<0) {error=in.errorString();return false;}
        if(!read) break;
        if(out.write(buffer.constData(),read)!=read) {error=out.errorString();return false;}
    }
    if(!out.commit()) {error=out.errorString();return false;}
    return true;
}
