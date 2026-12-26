#include "recorder.h"
#include "screencast.h"
#include "capture.h"
#include "video.h"
#include "ui.h"
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QShortcut>
#include <QPointer>
#include <QStandardPaths>
#include <QUrl>

RegionPreview::RegionPreview(QWidget *parent):QWidget(parent) {
    setMinimumSize(390,205);setCursor(Qt::CrossCursor);
    setAccessibleName("在预览画面上拖动框选录制区域");
}
void RegionPreview::reset(QImage frame,QRect region) {
    image=std::move(frame);
    selected=(!region.isEmpty() && image.rect().contains(region))?region:image.rect();
    dragging=false;
    update();emit changed(selected);
}
QRectF RegionPreview::viewport() const {
    if(image.isNull()) return {};
    const auto size=QSizeF(image.size()).scaled(QSizeF(width()-12,height()-12),Qt::KeepAspectRatio);
    return {(width()-size.width())/2,(height()-size.height())/2,size.width(),size.height()};
}
QPoint RegionPreview::mapPosition(QPointF pos) const {
    auto r=viewport();
    return {qBound(0,qFloor((pos.x()-r.left())*image.width()/r.width()),image.width()-1),
            qBound(0,qFloor((pos.y()-r.top())*image.height()/r.height()),image.height()-1)};
}
void RegionPreview::mousePressEvent(QMouseEvent *e) {
    if(image.isNull()) return;
    if(e->button()==Qt::RightButton) {reset(image);return;}
    if(e->button()!=Qt::LeftButton || !viewport().contains(e->position())) return;
    dragging=true;anchor=mapPosition(e->position());
    mouseMoveEvent(e);
}
void RegionPreview::mouseMoveEvent(QMouseEvent *e) {
    if(!dragging) return;
    auto p=mapPosition(e->position());
    selected=QRect(QPoint(qMin(p.x(),anchor.x()),qMin(p.y(),anchor.y())),
                   QPoint(qMax(p.x(),anchor.x()),qMax(p.y(),anchor.y())));
    update();emit changed(selected);
}
void RegionPreview::mouseReleaseEvent(QMouseEvent *e) {
    if(!dragging) return;
    mouseMoveEvent(e);dragging=false;
    if(selected.width()<2 || selected.height()<2) reset(image);
}
void RegionPreview::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    p.setPen(Qt::NoPen);p.setBrush(QColor("#152e3a"));p.drawRoundedRect(rect(),15,15);
    if(image.isNull()) return;
    auto r=viewport();
    p.drawImage(r,image);
    qreal scale=r.width()/image.width();
    QRectF box(r.topLeft()+QPointF(selected.topLeft())*scale,QSizeF(selected.size())*scale);
    QPainterPath mask;mask.addRect(r);mask.addRect(box);
    p.fillPath(mask,QColor(6,21,32,156));
    p.setPen(QPen(QColor("#43efc7"),2));p.setBrush(Qt::NoBrush);p.drawRect(box);
    p.setBrush(Qt::white);
    for(auto pos:{box.topLeft(),box.topRight(),box.bottomLeft(),box.bottomRight()}) p.drawEllipse(pos,3.5,3.5);
}

namespace {
QString duration(qint64 ms) {
    return QString("%1:%2").arg(ms/60000,2,10,QChar('0')).arg((ms/1000)%60,2,10,QChar('0'));
}
}
Recorder::Recorder(QRect crop,QSize source,FrameSource provider):
    synthetic(std::move(provider)),initial(crop),original(source) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle("AstraShot · 短录屏");
    setWindowFlag(Qt::WindowMinimizeButtonHint);
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(22,20,22,20);
    layout->setSpacing(13);
    auto header=new QHBoxLayout;
    heading=label("短录屏","title");
    badge=label("仅画面","badge");
    header->addWidget(heading);header->addStretch();header->addWidget(badge);
    header->addWidget(actionButton(Minus,"最小化控制窗",[this]{showMinimized();}));
    layout->addLayout(header);

    intro=new QWidget;
    intro->setObjectName("strip");intro->setAttribute(Qt::WA_StyledBackground);
    auto card=new QVBoxLayout(intro);
    card->setContentsMargins(16,17,16,17);
    auto icon=label("");icon->setPixmap(glyph(Record,"#e35255").pixmap(42,42));
    card->addWidget(icon,0,Qt::AlignCenter);
    card->addWidget(label("选好画面，再开始录制","section"),0,Qt::AlignCenter);
    auto sourceHint=label(synthetic?"测试图像 · 不访问桌面":Capture::usesPortal()?
        "由 KDE 选择共享的屏幕或窗口":"使用鼠标所在的 X11 屏幕","muted");
    card->addWidget(sourceHint,0,Qt::AlignCenter);
    layout->addWidget(intro);

    preview=new RegionPreview;
    layout->addWidget(preview,1);
    connect(preview,&RegionPreview::changed,this,[this](QRect area){region=area;updateInfo();});
    options=new QWidget;
    auto row=new QHBoxLayout(options);row->setContentsMargins(0,0,0,0);
    format=new QComboBox;format->setObjectName("videoFormat");
    format->addItem("MP4   ·   20 fps",QVariant::fromValue(VideoEncoder::Format::Mp4));
    format->addItem("GIF   ·   12 fps",QVariant::fromValue(VideoEncoder::Format::Gif));
    format->addItem("WebP   ·   20 fps",QVariant::fromValue(VideoEncoder::Format::WebP));
    delay=new QComboBox;delay->setObjectName("videoDelay");
    for(auto item:{delay,format}) item->setStyleSheet(
        "QComboBox{padding:7px 9px;border-radius:10px;}"
        "QComboBox::drop-down{border:0;width:21px;background:transparent;}"
        "QComboBox:hover{border-color:#6ebfaf;}");
    delay->addItem("3 秒",3);delay->addItem("5 秒",5);delay->addItem("立即",0);
    row->addWidget(label("格式","muted"));row->addWidget(format);
    row->addSpacing(8);row->addWidget(label("倒计时","muted"));row->addWidget(delay);
    row->addStretch();
    all=button("全画面",Focus,"",[this]{preview->selectAll();});
    row->addWidget(all);
    layout->addWidget(options);
    sizeText=label("","muted");layout->addWidget(sizeText);
    explanation=label("","hint");explanation->setWordWrap(true);layout->addWidget(explanation);
    detail=label("","muted");detail->setWordWrap(true);
    detail->setStyleSheet("color:#a23b30;");
    layout->addWidget(detail);
    auto controls=new QHBoxLayout;
    cancel=button("取消",Close,"",[this]{reject();});
    cancel->setObjectName("cancelRecord");
    secondary=button("暂停",Pause,"",[this]{
        if(stage==Recording || stage==Paused) pause();
        else if(stage==Preview) {reset();choose();}
        else if(stage==Saved) reset();
    });
    primary=button("",Record,"primary",[this]{action();});
    primary->setMinimumWidth(124);
    controls->addWidget(cancel);controls->addStretch();
    controls->addWidget(secondary);controls->addWidget(primary);
    layout->addLayout(controls);
    connect(&timer,&QTimer::timeout,this,&Recorder::process);
    timer.setTimerType(Qt::PreciseTimer);
    new QShortcut(QKeySequence("Ctrl+Return"),this,[this]{if(isRecording()) stop();});
    setStage(Idle);
}
Recorder::~Recorder() {cleanup();}

void Recorder::updateInfo() {
    sizeText->setText(QString("%1 × %2 px    ·    %3").arg(region.width()).arg(region.height())
                      .arg(region.size()==frameSize?"全画面":"自定义区域"));
}
bool Recorder::isRecording() const {return stage==Recording || stage==Paused;}
void Recorder::setStage(Stage s) {
    stage=s;
    const bool compact=isRecording() || s==Countdown || s==Finishing;
    intro->setVisible(s==Idle);
    preview->setVisible(s==Preview);
    options->setVisible(s==Idle || s==Preview);
    sizeText->setVisible(s==Preview);
    all->setVisible(s==Preview);
    detail->setText(warning);detail->setVisible(!warning.isEmpty());
    secondary->setVisible(s==Preview || isRecording() || s==Saved);
    secondary->setIcon(glyph(s==Paused?Resume:s==Recording?Pause:s==Preview?Rotate:Record));
    secondary->setText(s==Paused?"继续":s==Recording?"暂停":s==Preview?"重新选择":"再录一段");
    cancel->setText(s==Ready?"丢弃":s==Saved?"关闭":"取消");
    primary->setVisible(s!=Waiting && s!=Finishing && s!=Countdown);
    heading->setText("短录屏");
    badge->setStyleSheet({});
    auto accept=[&](QString title,Icon shape) {
        primary->setText(title);primary->setIcon(glyph(shape,Qt::white));
    };
    switch(s) {
    case Idle:
        badge->setText("仅画面");
        explanation->setText("MP4 最长边 1920 px，GIF 和 WebP 最长边 960 px。最多 60 秒，仅录画面。");
        accept("选择画面",Focus);break;
    case Waiting:
        badge->setText("等待画面");
        explanation->setText("正在连接视频源。请在系统授权窗口中选择要共享的画面。");break;
    case Preview:
        badge->setText("预览中 · 未录制");
        explanation->setText("拖动框选，右键恢复全画面。请把控制窗移到录制区域外，或在倒计时内最小化。");
        accept("开始录制",Record);break;
    case Countdown:
        heading->setText("准备录制");badge->setText(QString::number(delay->currentData().toInt())+" 秒");
        explanation->setText("录制开始后可随时暂停或停止。");break;
    case Recording:case Paused:
        heading->setText(s==Paused?"已暂停":"正在录制");
        badge->setText(duration(elapsed)+" / 01:00");
        badge->setStyleSheet(s==Paused?"background:#fff0cc;color:#875609;":"background:#ffe4e3;color:#bb353c;");
        explanation->setText(s==Paused?"暂停期间不会写入画面，共享连接仍在。":"仅录画面   ·   Ctrl+Enter 停止   ·   Esc 取消");
        accept("停止录制",Stop);break;
    case Finishing:
        heading->setText("正在生成文件");badge->setText("已停止");
        explanation->setText("共享已结束，正在完成本地编码。");break;
    case Ready:case Saved:
        heading->setText(s==Ready?"录制完成":"文件已保存");
        badge->setText(video->suffix().toUpper()+"  ·  "+duration(1000LL*video->count()/video->rate()));
        explanation->setText(s==Saved?QDir::toNativeSeparators(saved):
            QString("画面 %1 × %2 px   ·   无音频   ·   请选择保存位置。")
            .arg(video->size().width()).arg(video->size().height()));
        if(s==Ready) accept("保存文件",Save);else accept("打开文件",Open);
        break;
    }
    setWindowTitle(heading->text()+"   "+badge->text()+" · AstraShot");
    emit statusChanged(heading->text()+"  "+badge->text());
    layout()->activate();
    if(s==Preview) resize(650,505);
    else resize(compact?410:526,layout()->sizeHint().height());
}

void Recorder::action() {
    if(stage==Idle) choose();
    else if(stage==Preview) {
        if(region.width()<2 || region.height()<2) return;
        if(delay->currentData().toInt()==0) begin();
        else {setStage(Countdown);clock.start();timer.start(50);}
    } else if(isRecording()) stop();
    else if(stage==Ready) save();
    else if(stage==Saved && !QDesktopServices::openUrl(QUrl::fromLocalFile(saved))) {
        warning="无法调用播放器，请在文件管理器中打开文件。";setStage(Saved);
    }
}

void Recorder::choose() {
    warning.clear();
    if(QStandardPaths::findExecutable("ffmpeg").isEmpty()) return reset("缺少系统 FFmpeg，请安装 ffmpeg。");
    setStage(Waiting);
    if(synthetic) {received(synthetic());return;}
    auto source=new ScreenStream(this);
    stream=source;
    connect(source,&ScreenStream::ready,this,&Recorder::received);
    connect(source,&ScreenStream::interrupted,this,[this](QString reason){
        if(isRecording() && video && video->count()) {warning=reason;stop();}
        else reset(reason);
    });
    bool x11=!Capture::usesPortal() && QGuiApplication::platformName()=="xcb";
    if(x11) hide();
    QTimer::singleShot(175,source,[this,source,x11]{
        if(stage!=Waiting || stream!=source) return;
        source->begin();
        if(x11) show();
    });
}
void Recorder::received(QImage image) {
    if(stage!=Waiting) return;
    if(image.isNull()) return reset("视频源没有返回有效画面。");
    image.setDevicePixelRatio(1);
    frameSize=image.size();
    if(!initial.isEmpty() && original!=frameSize) warning="新画面的尺寸不同，请在预览中重新框选。";
    preview->reset(image,original==frameSize?initial:QRect());
    setStage(Preview);
}
void Recorder::releaseSource() {
    if(stream) {
        stream->disconnect(this);stream->stop();stream->deleteLater();stream=nullptr;
    }
}
void Recorder::cleanup() {
    timer.stop();
    releaseSource();
    if(video) {
        video->disconnect(this);
        video->discard();
        video->deleteLater();video=nullptr;
    }
}
void Recorder::reset(QString message) {
    cleanup();
    saved.clear();warning=message;
    preview->reset({});
    setStage(Idle);
    if(isMinimized()) showNormal();
}
void Recorder::reject() {
    cleanup();QDialog::reject();
}
void Recorder::begin() {
    timer.stop();
    warning.clear();
    video=new VideoEncoder(this);
    connect(video,&VideoEncoder::complete,this,[this,owner=QPointer<VideoEncoder>(video)](QString error){
        if(!owner || owner!=video) return;
        if(!error.isEmpty()) return reset(error);
        setStage(Ready);
        if(isMinimized()) showNormal();
        emit fileReady();
    },Qt::QueuedConnection);
    QString error;
    if(!video->start(region,format->currentData().value<VideoEncoder::Format>(),error)) return reset(error);
    elapsed=0;
    setStage(Recording);
    clock.start();timer.start(20);
    process();
}
void Recorder::process() {
    if(stage==Countdown) {
        const int remaining=delay->currentData().toInt()-int(clock.elapsed()/1000);
        if(remaining<=0) {begin();return;}
        badge->setText(QString::number(remaining)+" 秒");
        return;
    }
    if(stage!=Recording || !video) return;
    const qint64 ms=elapsed+clock.elapsed();
    const auto stamp=duration(ms)+" / 01:00";
    if(badge->text()!=stamp) {
        badge->setText(stamp);setWindowTitle("正在录制   "+stamp+" · AstraShot");
        emit statusChanged("正在录制  "+stamp);
    }
    if(ms>=60000) {stop();return;}
    const int due=int(ms*video->rate()/1000)+1;
    if(due<=video->count()) return;
    if(due-video->count()>video->rate()) {
        warning="编码速度不足，已提前停止并保留已编码画面。";stop();return;
    }
    if(!video->writable()) return;
    QString error;
    auto frame=synthetic?synthetic():stream->next(error);
    if(!error.isEmpty() || frame.size()!=frameSize) {
        warning=error.isEmpty()?"画面尺寸发生变化，已结束本段。":error;
        if(video->count()) stop();else reset(warning);
        return;
    }
    while(video->count()<due && video->writable()) {
        if(!video->push(frame,error)) return reset(error);
    }
}
void Recorder::pause() {
    if(stage==Recording) {
        elapsed+=clock.elapsed();
        timer.stop();setStage(Paused);
    } else if(stage==Paused) {
        setStage(Recording);clock.start();timer.start(20);
    }
}
void Recorder::stop() {
    if(!isRecording()) return;
    timer.stop();
    releaseSource();
    setStage(Finishing);
    video->finalize();
}
bool Recorder::saveTo(const QString &path,QString &error) {
    if(stage!=Ready || !video) {error="录制尚未完成。";return false;}
    if(!video->save(path,error)) return false;
    saved=path;warning.clear();setStage(Saved);return true;
}
void Recorder::save() {
    auto ext=video->suffix();
    auto folder=QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if(!QDir(folder).exists()) folder=QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    QFileDialog dialog(this,"保存录屏",QDir(folder).filePath(
        "AstraShot_"+QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")+"."+ext),ext.toUpper()+" (*."+ext+")");
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(ext);
    if(dialog.exec()!=QDialog::Accepted || dialog.selectedFiles().isEmpty()) return;
    const QString file=dialog.selectedFiles().first();
    if(QFileInfo(file).suffix().toLower()!=ext) {
        warning="扩展名应为 ."+ext;setStage(Ready);return;
    }
    QString error;
    if(!saveTo(file,error)) {warning="未能保存。"+error;setStage(Ready);}
}
