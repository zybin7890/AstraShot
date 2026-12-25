#include "scrollpage.h"
#include "capture.h"
#include "recorder.h"
#include "screencast.h"
#include "ui.h"
#include <QApplication>
#include <QCheckBox>
#include <QGridLayout>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStackedWidget>

ScrollPage::ScrollPage(QWidget *parent,Source provider):QWidget(parent),simulated(std::move(provider)) {
    auto layout=new QHBoxLayout(this);
    layout->setContentsMargins(20,20,20,20);
    layout->setSpacing(18);
    view=new QStackedWidget;
    auto wait=label("等待共享画面…","muted");
    wait->setAlignment(Qt::AlignCenter);
    wait->setStyleSheet("background:#e2ecf0;border-radius:15px;");
    view->addWidget(wait);
    picker=new RegionPreview;
    picker->setAccessibleName("拖动框选滚动拼接区域");
    view->addWidget(picker);
    scroll=new QScrollArea;
    scroll->setAlignment(Qt::AlignCenter);
    scroll->setStyleSheet("QScrollArea{background:#dce8ed;border-radius:15px;}");
    image=label("等待画面稳定…","muted");
    image->setAlignment(Qt::AlignCenter);
    scroll->setWidget(image);view->addWidget(scroll);
    layout->addWidget(view,1);
    auto panel=new QWidget;panel->setFixedWidth(270);
    auto side=new QVBoxLayout(panel);
    side->setContentsMargins(4,4,4,4);side->setSpacing(11);
    layout->addWidget(panel);
    auto top=new QHBoxLayout;
    title=label("滚动拼接","title");
    badge=label("","badge");
    top->addWidget(title);top->addStretch();top->addWidget(badge);
    side->addLayout(top);
    summary=label("","section");side->addWidget(summary);
    help=label("","muted");help->setWordWrap(true);side->addWidget(help);
    geometryBox=new QWidget;
    auto fields=new QGridLayout(geometryBox);
    fields->setContentsMargins(0,0,0,0);fields->setSpacing(7);
    auto entry=[&](const QString &caption,int row,int col){
        auto spin=new QSpinBox;spin->setObjectName("crop"+caption);
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
        spin->setKeyboardTracking(false);
        spin->setAlignment(Qt::AlignCenter);
        fields->addWidget(label(caption,"muted"),row,col);
        fields->addWidget(spin,row,col+1);
        return spin;
    };
    x=entry("X",0,0);y=entry("Y",0,2);
    w=entry("宽",1,0);h=entry("高",1,2);
    fields->addWidget(button("使用全画面",Focus,"",[this]{picker->selectAll();}),2,0,1,4);
    connect(picker,&RegionPreview::changed,this,&ScrollPage::changeCrop);
    for(auto spin:{x,y,w,h}) connect(spin,&QSpinBox::valueChanged,this,[this]{
        QRect changed(x->value(),y->value(),w->value(),h->value());
        picker->reset(first,changed.intersected(first.rect()));
    });
    side->addWidget(geometryBox);
    minimize=new QCheckBox("开始后最小化，返回时暂停");
    minimize->setChecked(true);
    side->addWidget(minimize);
    message=label("","muted");message->setWordWrap(true);
    message->setMinimumHeight(42);side->addWidget(message);
    primary=button("开始拼接",Check,"primary",[this]{
        if(state==Selecting || state==Paused) start();
        else if(state==Live) pause();
    });
    secondary=button("停止并预览",Stop,"",[this]{stop();});
    undo=button("撤销上次拼接",Undo,"",[this]{
        if(running()) pause();
        if(!join.undo()) return;
        finalImage={};scrollWarning.clear();
        if(state==Review) finalImage=join.image();
        refreshPreview();
        message->setText("已撤销。继续前请把页面滚回匹配位置。");
    });
    side->addWidget(primary);side->addWidget(secondary);side->addWidget(undo);
    side->addStretch();
    commands=new QWidget;
    auto output=new QGridLayout(commands);output->setContentsMargins(0,0,0,0);
    output->addWidget(button("复制",Copy,"",[this]{stop();if(!finalImage.isNull()) emit copy(finalImage);}),0,0);
    output->addWidget(button("保存",Save,"",[this]{stop();if(!finalImage.isNull()) emit save(finalImage);}),0,1);
    output->addWidget(button("继续标注",Pen,"primary",[this]{stop();if(!finalImage.isNull()) emit edit(finalImage);}),1,0,1,2);
    side->addWidget(commands);
    restart=button("重新选择画面",Rotate,"",[this]{request();});
    side->addWidget(restart);
    manual=button("返回手动模式",Back,"",[this]{returnToManual();});
    side->addWidget(manual);
    timer.setInterval(125);
    connect(&timer,&QTimer::timeout,this,&ScrollPage::sample);
    connect(qApp,&QCoreApplication::aboutToQuit,this,&ScrollPage::leave);
}
ScrollPage::~ScrollPage() {release();}
bool ScrollPage::running() const {return state==Live;}
bool ScrollPage::inProgress() const {return state==Live || state==Paused;}
QImage ScrollPage::result() const {return finalImage.isNull()?join.image():finalImage;}

void ScrollPage::enter(QRect rect,QSize full) {
    previous=rect;original=full;
    if(!finalImage.isNull()) {updateState(Review);refreshPreview();}
    else request();
}
void ScrollPage::request() {
    release();
    updateState(Requesting);
    if(simulated) {prepare(simulated());return;}
    auto stream=new ScreenStream(this);
    source=stream;
    connect(stream,&ScreenStream::ready,this,&ScrollPage::prepare);
    connect(stream,&ScreenStream::interrupted,this,&ScrollPage::interrupted);
    bool hideForX11=!Capture::usesPortal() && qApp->platformName()=="xcb";
    if(hideForX11) window()->hide();
    else window()->showMinimized();
    QTimer::singleShot(200,stream,[this,stream,hideForX11]{
        if(source!=stream || state!=Requesting) return;
        stream->begin(false);
        if(hideForX11) window()->show();
    });
}
void ScrollPage::prepare(QImage frame) {
    if(state!=Requesting) return;
    if(window()->isMinimized()) window()->showNormal();
    if(frame.isNull() || frame.width()<24 || frame.height()<48)
        return interrupted("画面不可用或尺寸过小。");
    frame.setDevicePixelRatio(1);
    first=frame;frameSize=frame.size();
    updateState(Selecting);
    picker->reset(frame,original==frameSize?previous:QRect());
    if(!previous.isEmpty() && original!=frameSize) message->setText("共享画面尺寸已改变，请重新框选正文。");
}
void ScrollPage::changeCrop(QRect area) {
    if(state!=Selecting || area.isEmpty()) return;
    crop=area;
    QSignalBlocker bx(x),by(y),bw(w),bh(h);
    x->setRange(0,frameSize.width()-1);y->setRange(0,frameSize.height()-1);
    w->setRange(1,frameSize.width()-area.x());h->setRange(1,frameSize.height()-area.y());
    x->setValue(area.x());y->setValue(area.y());w->setValue(area.width());h->setValue(area.height());
    summary->setText(QString("%1 × %2 px").arg(area.width()).arg(area.height()));
    bool ok=area.width()>=24 && area.height()>=48 && area.height()<=32000 &&
            qint64(area.width())*area.height()<=90000000;
    primary->setEnabled(ok);
    message->setText(!ok?"选区至少为 24 × 48 px，且不能超过长图上限。":
        !finalImage.isNull()?"开始新拼接会替换上一次自动拼接的结果。":"按原图像素输出，可输入坐标和尺寸微调。");
}
void ScrollPage::release() {
    timer.stop();
    if(source) {
        source->disconnect(this);source->stop();source->deleteLater();source=nullptr;
    }
    if(!first.isNull()) {picker->reset({});first={};}
    join.clearPending();
}
void ScrollPage::leave() {release();state=Dormant;}
void ScrollPage::returnToManual() {
    release();
    if(!finalImage.isNull() && state!=Review) {
        updateState(Review);refreshPreview();return;
    }
    state=Dormant;
    emit back();
}
void ScrollPage::interrupted(QString reason) {
    if(state==Requesting && window()->isMinimized()) window()->showNormal();
    if(inProgress() && join.sections()) {
        stop();
        message->setText(reason.isEmpty()?"共享已结束，已保留拼接结果。":reason);
        return;
    }
    release();
    if(!finalImage.isNull()) {updateState(Review);refreshPreview();}
    else if(reason.isEmpty()) {returnToManual();return;}
    else updateState(Dormant);
    if(window()->isMinimized()) window()->showNormal();
    message->setText(reason);
}
void ScrollPage::start() {
    if(state==Selecting) {
        join={};finalImage={};scrollWarning.clear();
        picker->reset({});first={};
        image->setText("等待画面稳定…");image->adjustSize();
    }
    join.clearPending();previousKey=0;repeated=false;
    updateState(Live);
    if(minimize->isChecked()) window()->showMinimized();
    timer.start(minimize->isChecked()?375:125);
}
void ScrollPage::pause() {
    if(!running()) return;
    timer.stop();join.clearPending();
    updateState(Paused);refreshPreview();
}
void ScrollPage::stop() {
    if(!inProgress()) return;
    release();
    if(!join.sections()) {
        returnToManual();
        if(window()->isMinimized()) window()->showNormal();
        return;
    }
    finalImage=join.image();
    updateState(Review);refreshPreview();
    if(window()->isMinimized()) window()->showNormal();
}
void ScrollPage::sample() {
    if(!running()) return;
    if(timer.interval()!=125) timer.setInterval(125);
    QString error;
    auto frame=simulated?simulated():source->next(error);
    if(!error.isEmpty()) return interrupted(error);
    if(frame.isNull() || frameSize!=frame.size()) return interrupted("共享画面尺寸变化，已结束本次拼接。");
    // ScreenStream returns the same image when the compositor omits a
    // frame. Observe it twice for stability, then avoid further copies.
    if(repeated && previousKey==frame.cacheKey()) return;
    repeated=previousKey==frame.cacheKey();
    previousKey=frame.cacheKey();
    auto selected=crop==frame.rect()?frame:frame.copy(crop);
    switch(join.observe(selected)) {
    case ScrollJoin::Waiting:case ScrollJoin::Duplicate:break;
    case ScrollJoin::First:
        message->setText("首屏已就绪，可以开始向下滚动。");refreshPreview();break;
    case ScrollJoin::Appended:
        scrollWarning.clear();
        message->setText(QString("已接上 %1 行，继续向下滚动。").arg(join.lastDelta()));refreshPreview();break;
    case ScrollJoin::Uncertain:
        scrollWarning="未接上最后一屏。重叠不足或内容重复，请向上回滚一些再停住。";
        message->setText(scrollWarning);
        emit statusChanged("未接上最后一屏 · 请向上回滚");
        break;
    case ScrollJoin::Reverse:
        scrollWarning.clear();
        message->setText("正在回滚，已保留原图。请继续向下滚动。");break;
    case ScrollJoin::Limit:
        interrupted("接近长图上限，已保留当前结果。");break;
    case ScrollJoin::Resized:
        interrupted("选区尺寸变化，已停止共享。");break;
    }
}
void ScrollPage::updateState(State next) {
    state=next;
    bool selecting=state==Selecting;
    view->setCurrentIndex(selecting?1:inProgress() || state==Review?2:0);
    geometryBox->setVisible(selecting);
    minimize->setVisible(selecting || state==Paused);
    primary->setVisible(selecting || inProgress());
    primary->setEnabled(true);
    secondary->setVisible(inProgress());
    undo->setVisible(inProgress() || state==Review);
    undo->setEnabled(join.canUndo());
    manual->setVisible(!inProgress());
    manual->setText(state==Review || state==Dormant?"返回手动模式":"取消选择");
    restart->setVisible(state==Review || state==Dormant);
    commands->setVisible(state==Review || (state==Paused && join.sections()>0));
    message->clear();summary->clear();
    badge->setStyleSheet({});
    switch(state) {
    case Requesting:
        badge->setText("等待授权");help->setText("请选择要共享的窗口或屏幕。仅用于当前长截图。");break;
    case Selecting:
        badge->setText("框选区域");
        primary->setText("开始拼接");primary->setIcon(glyph(Check,Qt::white));
        help->setText("拖动框选正文，右键恢复全画面。尽量避开滚动条、动画和悬浮控件。");
        break;
    case Live:
        badge->setText("拼接中");primary->setText("暂停拼接");primary->setIcon(glyph(Pause,Qt::white));
        help->setText("向下滚动，每屏停留片刻并保留约三分之一的内容。窗口请移出选区。");
        message->setText("正在等待画面稳定…");
        break;
    case Paused:
        badge->setText("已暂停");message->setText(scrollWarning);
        badge->setStyleSheet("background:#fff0cc;color:#875609;");
        primary->setText("继续拼接");primary->setIcon(glyph(Resume,Qt::white));
        help->setText("暂停时不拼接新画面，共享仍连接。停止或导出将结束共享。");
        break;
    case Review:
        badge->setText("共享已结束");
        if(!scrollWarning.isEmpty()) message->setText("最后一屏未匹配，结果仅保留到上一次可靠的接缝。");
        help->setText("滚动预览完整长图，可撤销末次拼接，再保存或标注。");break;
    case Dormant:
        badge->setText("未连接");help->setText("可以重新选择共享画面，或返回手动模式。");break;
    }
    if(inProgress() && join.sections())
        summary->setText(QString("%1 段   ·   %2 × %3 px").arg(join.sections()).arg(join.width()).arg(join.height()));
    emit statusChanged(badge->text()+"  "+summary->text());
}
void ScrollPage::refreshPreview() {
    undo->setEnabled(join.canUndo());
    if(!join.sections()) return;
    summary->setText(QString("%1 段   ·   %2 × %3 px").arg(join.sections()).arg(join.width()).arg(join.height()));
    emit statusChanged(badge->text()+"  "+summary->text());
    // Keep a small tail preview while scrolling, even on very tall pages.
    auto sourceImage=state==Review?finalImage:join.image(qMax(480,qMin(1500,join.width()*2)));
    if(sourceImage.isNull()) {message->setText("内存不足，请撤销末段后再试。");return;}
    int width=qMax(180,scroll->viewport()->width()-16);
    auto scaled=sourceImage.scaled(QSize(qMin(width,sourceImage.width()),30000),
        Qt::KeepAspectRatio,Qt::SmoothTransformation);
    image->setPixmap(QPixmap::fromImage(scaled));image->resize(scaled.size());
    QTimer::singleShot(0,this,[this]{scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());});
}
