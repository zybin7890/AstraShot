#include "video.h"
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

VideoEncoder::VideoEncoder(QObject *parent):QObject(parent) {
    timeout.setSingleShot(true);
    connect(&timeout,&QTimer::timeout,this,[this]{finish("视频编码超时，已结束本次录制。");});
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
        if(!stopped || code!=0 || status!=QProcess::NormalExit || !frames || QFileInfo(file).size()<=0)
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
bool VideoEncoder::start(QRect source,Format type,QString &error) {
    auto program=QStandardPaths::findExecutable("ffmpeg");
    if(program.isEmpty()) {error="缺少系统 FFmpeg，请安装 ffmpeg。";return false;}
    if(source.width()<2 || source.height()<2) {error="录制范围太小，请重新框选。";return false;}
    if(!folder.isValid()) {error="无法创建临时视频目录。";return false;}
    crop=source;
    output=crop.size();
    const bool gif=type==Format::Gif;
    const bool webp=type==Format::WebP;
    int limit=(gif||webp)?960:1920;
    if(qMax(output.width(),output.height())>limit) output.scale(limit,limit,Qt::KeepAspectRatio);
    output=output.expandedTo(QSize(2,2));
    fps=gif?12:20;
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
        args<<"-vf"<<"pad=ceil(iw/2)*2:ceil(ih/2)*2"<<"-c:v"<<"libx264"<<"-preset"<<"veryfast"
            <<"-threads"<<"4"<<"-crf"<<"19"<<"-pix_fmt"<<"yuv420p"<<"-movflags"<<"+faststart";
    }
    args<<file;
    encoder.start(program,args,QIODevice::ReadWrite);
    return true;
}
bool VideoEncoder::writable() const {
    // Keep enough room for a short encoder start-up stall. Two frames alone
    // can stall the recorder before FFmpeg reads its first packet on slow CPUs.
    const auto bytes=qint64(output.width())*output.height()*4;
    const auto budget=qMax(2*bytes,qMin(qint64(24*1024*1024),bytes*fps));
    return !finished && !stopped && encoder.bytesToWrite()+bytes<=budget;
}
bool VideoEncoder::push(const QImage &frame,QString &error) {
    if(finished || stopped || !frame.rect().contains(crop)) {error="共享画面的大小已变化。";return false;}
    auto picture=frame.rect()==crop?frame:frame.copy(crop);
    if(picture.size()!=output) picture=picture.scaled(output,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    if(picture.format()!=QImage::Format_RGB32) picture=picture.convertToFormat(QImage::Format_RGB32);
    const auto bytes=qint64(output.height())*output.width()*4;
    if(picture.isNull() || picture.sizeInBytes()!=bytes ||
       encoder.write(reinterpret_cast<const char*>(picture.constBits()),bytes)!=bytes) {
        error="向 FFmpeg 传送画面失败。";return false;
    }
    ++frames;
    return true;
}
void VideoEncoder::finalize() {
    if(finished || stopped) return;
    stopped=true;
    encoder.closeWriteChannel();
    timeout.start(30000);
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
