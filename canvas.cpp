#include "canvas.h"
#include "profile.h"
#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QTextBlock>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainterPath>
#include <QScreen>
#include <QSettings>
#include <QToolTip>
#include <cmath>

namespace {
constexpr int Left=1,Right=2,Top=4,Bottom=8;
const QColor accent("#10dbbb");
constexpr int steps[]={2,3,5,8};
const QStringList defaultSwatches={"#f24b4e","#ff9c30","#f4e239","#13bb9e","#2887ef","#955ee9","#182535","#ffffff"};
const QStringList tips={"移动选区或标注  V","矩形  Shift+1","椭圆  O","直线  Shift+2","箭头  Shift+3",
                       "编号  Shift+4","画笔  Shift+5","荧光笔  Shift+6","马赛克  Shift+7","文字  Shift+8","聚光灯  Shift+0"};
int clamp(int n,int a,int b) { return qBound(a,n,qMax(a,b)); }
}

Canvas::Canvas(QImage frame,bool selectAll):image(std::move(frame)) {
    image.setDevicePixelRatio(1);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle("AstraShot · 截图标注");
    setWindowFlags(Qt::Window|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
    if (selectAll) selection=image.rect();
    const auto &profile=PixProfile::values();
    borderWidth=profile.value("Appearance.Screenshot.SelectionBorderWidth").toInt(2);
    magnification=profile.value("Screenshot.MagnifierPower").toInt(10);
    swatches=defaultSwatches;
    if(profile.contains("MarkBar.Common.Color")) {
        ink=QColor("#"+profile.value("MarkBar.Common.Color").toString());
        swatches[0]=ink.name();
    }
    auto addWidth=[&](Tool id,QString name) {
        auto key="MarkBar."+name+".PenWidth";
        if(profile.contains(key)) penWidths[id]=profile.value(key).toInt(3);
    };
    addWidth(Tool::Box,"Geometry");addWidth(Tool::Oval,"Geometry");
    addWidth(Tool::Line,"BrokenLine");addWidth(Tool::Arrow,"Arrow");
    addWidth(Tool::Pen,"Pencil");addWidth(Tool::Index,"Serial");
    addWidth(Tool::Mosaic,"Mosaic");
    lensEnabled=QSettings().value("lens",true).toBool();
    actions();
    setTool(Tool::Select);
}

void Canvas::actions() {
    bar=strip(this);
    for (int i=0;i<tips.size();++i) {
        auto b=actionButton(Icon(i+1),tips[i],[this,i]{setTool(tool==Tool(i)?Tool::Select:Tool(i));});
        b->setCheckable(true);
        buttons<<b;
    }
    buttons<<actionButton(Undo,"撤销  Ctrl+Z",[this]{undo(false);})
           <<actionButton(Redo,"重做  Ctrl+Y",[this]{undo(true);})
           <<actionButton(Record,"短录屏  G",[this]{emit requested(Output::Record);})
           <<actionButton(Join,"长截图  L",[this]{emit requested(Output::Long);})
           <<actionButton(Scan,"文字识别  E",[this]{emit requested(Output::OCR);})
           <<actionButton(Pin,"贴到桌面  Ctrl+T",[this]{emit requested(Output::Pin);})
           <<actionButton(Save,"另存为  Ctrl+S",[this]{emit requested(Output::Save);})
           <<actionButton(Close,"取消  Esc",[this]{close();})
           <<actionButton(Check,"复制并关闭  Enter",[this]{emit requested(Output::Copy);},true);
    for(auto *b:buttons) b->setParent(bar);
    options=strip(this);
    auto row=new QHBoxLayout(options);
    row->setSpacing(4);
    row->setContentsMargins(10,6,10,6);
    for(const auto &hex:swatches) {
        auto b=new QPushButton;
        b->setToolTip(hex.toUpper());
        b->setAccessibleName(hex);
        b->setFixedSize(23,23);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->setCheckable(true);
        b->setStyleSheet("QPushButton{background:"+hex+";border:1px solid #c7d8dc;border-radius:11px;padding:0;}"
                         "QPushButton:checked{border:3px solid #29515b;}");
        connect(b,&QPushButton::clicked,this,[this,hex]{ink=QColor(hex);applyStyle();});
        row->addWidget(b);
        colors<<b;
    }
    row->addWidget(actionButton(Plus,"自定义颜色",[this]{
        auto c=QColorDialog::getColor(ink,this,"标注颜色");
        if (c.isValid()) {ink=c;applyStyle();}
    }));
    for(int w:steps) {
        auto b=actionButton(Minus,QString("粗细 %1").arg(w),[this,w]{
            auto target=current>=0?marks[current].tool:tool;
            if(target==Tool::Text) {
                customizedText=true;
                if(current>=0) marks[current].textSize=0;
            }
            if(target==Tool::Mosaic && current>=0) marks[current].mosaicSize=0;
            weight=w;
            if(!penWidths.isEmpty()) penWidths[target]=w;
            applyStyle();
        });
        QPixmap pix(38,38);
        pix.fill(Qt::transparent);
        QPainter p(&pix);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);p.setBrush(QColor("#203542"));p.drawEllipse(QPoint(19,19),w*2,w*2);
        p.end();
        b->setIcon(QIcon(pix));
        b->setCheckable(true);
        b->setFixedSize(28,28);
        widths<<b;
        row->addWidget(b);
    }
    options->adjustSize();
}

void Canvas::setTool(Tool next) {
    if (drag!=Idle) return;
    if(input) finishText(true);
    tool=next;
    if(!penWidths.isEmpty()) weight=penWidths.value(next,3);
    current=-1;
    for(int i=0;i<tips.size();++i) buttons[i]->setChecked(i==int(tool));
    for(int i=0;i<colors.size();++i) colors[i]->setChecked(QColor(swatches[i])==ink);
    for(int i=0;i<widths.size();++i) widths[i]->setChecked(steps[i]==weight);
    positionTools();
    update();
}
void Canvas::applyStyle() {
    if(current<0) {setTool(tool);return;}
    auto &m=marks[current];
    m.ink=ink;m.weight=weight;
    for(int i=0;i<colors.size();++i) colors[i]->setChecked(QColor(swatches[i])==ink);
    for(int i=0;i<widths.size();++i) widths[i]->setChecked(steps[i]==weight);
    commit();
}

void Canvas::commit() {
    undoList<<marks;
    if (undoList.size()>100) undoList.removeFirst();
    redoList.clear();
    positionTools();
    update();
}
void Canvas::undo(bool forward) {
    if (drag!=Idle) return;
    if (forward && !redoList.empty()) undoList<<redoList.takeLast();
    else if (!forward && undoList.size()>1) redoList<<undoList.takeLast();
    marks=undoList.constLast();
    current=-1;
    positionTools();
    update();
}

QPoint Canvas::toPixel(QPointF pos) const {
    auto v=(pos-origin)/scale;
    return {clamp(qFloor(v.x()),0,image.width()-1),clamp(qFloor(v.y()),0,image.height()-1)};
}
QRectF Canvas::viewRect(QRectF r) const {
    return {origin+r.topLeft()*scale,r.size()*scale};
}
void Canvas::resizeEvent(QResizeEvent *) {updateLayout();}
void Canvas::updateLayout() {
    scale=zoom*qMin(double(width())/image.width(),double(height())/image.height());
    QPointF center((width()-image.width()*scale)/2.,(height()-image.height()*scale)/2.);
    auto dx=qMax(0.,-center.x()),dy=qMax(0.,-center.y());
    pan={qBound(-dx,pan.x(),dx),qBound(-dy,pan.y(),dy)};
    origin=center+pan;
    positionTools();
    update();
}
void Canvas::positionTools() {
    auto r=viewRect(selection).intersected(rect());
    bool visible=showTools && !input && !r.isEmpty() && drag==Idle;
    bar->setVisible(visible);
    options->setVisible(visible && (tool!=Tool::Select || current>=0) && tool!=Tool::Spotlight);
    if(!visible) return;
    buttons[11]->setEnabled(undoList.size()>1);
    buttons[12]->setEnabled(!redoList.empty());
    int columns=qMin(int(buttons.size()),qMax(1,(width()-36)/37));
    if (columns<buttons.size() && columns>=10) columns=10;
    for(int i=0;i<buttons.size();++i)
        buttons[i]->move(7+i%columns*37,7+i/columns*37);
    bar->resize(11+37*columns,11+37*((int(buttons.size())+columns-1)/columns));
    const int total=bar->height()+(options->isHidden()?0:options->height()+6);
    int x=clamp(qRound(r.right())-bar->width(),10,width()-bar->width()-10);
    int y=qRound(r.bottom())+13;
    if(y+total>height()-10) y=(r.top()>total+16)?qRound(r.top())-total-12:height()-total-13;
    bar->move(x,qMax(8,y));
    options->move(clamp(x+bar->width()-options->width(),8,width()-options->width()-8),
                  bar->geometry().bottom()+7);
}
int Canvas::edgeAt(QPointF pos) const {
    auto box=viewRect(selection);
    if (box.isEmpty() || !box.adjusted(-8,-8,8,8).contains(pos)) return 0;
    auto x=pos.x(),y=pos.y();
    return (qAbs(x-box.left())<8?Left:qAbs(x-box.right())<8?Right:0)
          |(qAbs(y-box.top())<8?Top:qAbs(y-box.bottom())<8?Bottom:0);
}

void Canvas::drawLens(QPainter &p) const {
    const int cell=magnification,span=2*qMax(2,qRound(60./cell))+1,size=span*cell;
    const int center=(span/2)*cell;
    auto pos=origin+QPointF(point)*scale;
    int x=qRound(pos.x())+24,y=qRound(pos.y())+24;
    if (x+size+24>width()) x-=size+62;
    if (y+size+80>height()) y-=size+114;
    p.save();
    p.translate(qMax(6,x),qMax(6,y));
    p.setPen(QPen(QColor(255,255,255,65),1));
    p.setBrush(QColor("#142935"));
    p.drawRoundedRect(QRectF(0,0,size+12,size+61),13,13);
    p.translate(6,6);
    p.setRenderHint(QPainter::SmoothPixmapTransform,false);
    p.drawImage(QRect(0,0,size,size),image,QRect(point-QPoint(span/2,span/2),QSize(span,span)));
    p.setPen(QPen(QColor(10,32,42,60),1));
    for(int i=0;i<=span;++i) {
        p.drawLine(0,i*cell,size,i*cell);
        p.drawLine(i*cell,0,i*cell,size);
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(Qt::black,4));p.drawRect(center,center,cell,cell);
    p.setPen(QPen(accent,2));p.drawRect(center,center,cell,cell);
    auto sample=image.pixelColor(point);
    p.fillRect(3,size+9,15,15,sample);
    p.setPen(Qt::white);
    p.drawText(24,size+22,sample.name().toUpper()+"   C");
    p.setPen(QColor("#acc8d1"));
    p.drawText(3,size+43,QString("X %1   Y %2").arg(point.x()).arg(point.y()));
    p.restore();
}

void Canvas::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing|QPainter::TextAntialiasing);
    p.fillRect(rect(),QColor("#12202b"));
    p.save();
    p.translate(origin); p.scale(scale,scale);
    p.setRenderHint(QPainter::SmoothPixmapTransform,scale<1);
    p.drawImage(QPoint(),image);
    p.setClipRect(selection);
    for (int i=0;i<marks.size();++i) if (i!=editing) marks.at(i).draw(p,image);
    if (drag==Draw) preview.draw(p,image);
    p.restore();
    auto box=viewRect(selection);
    QPainterPath shade;
    shade.addRect(rect());
    if(!selection.isEmpty()) shade.addRect(box);
    p.fillPath(shade,QColor(7,19,32,124));
    if (!selection.isEmpty()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(accent,borderWidth));
        p.drawRect(box);
        p.setBrush(Qt::white);
        for(int i=0;i<3;++i) for(int j=0;j<3;++j) if(i!=1 || j!=1)
            p.drawEllipse(box.topLeft()+QPointF(i*box.width()/2,j*box.height()/2),4.,4.);
        if(current>=0 && current<marks.size()) {
            p.setPen(QPen(accent,1.5,Qt::DashLine));p.setBrush(Qt::NoBrush);
            p.drawRect(viewRect(marks[current].bounds()).adjusted(-4,-4,4,4));
        }
        auto text=QString("%1 × %2 px").arg(selection.width()).arg(selection.height());
        const int w=p.fontMetrics().horizontalAdvance(text)+24;
        auto tag=QRect(clamp(qRound(box.x()),8,width()-w-8),clamp(qRound(box.y())-38,8,height()-40),w,28);
        p.setPen(Qt::NoPen);p.setBrush(QColor(12,36,48,226));p.drawRoundedRect(tag,8,8);
        p.setPen(Qt::white);p.drawText(tag,Qt::AlignCenter,text);
    } else {
        auto tip=QString("拖动框选     ·     Ctrl+A 全选     ·     C 复制颜色     ·     Esc 退出");
        int w=p.fontMetrics().horizontalAdvance(tip)+44;
        QRect hint((width()-w)/2,24,w,42);
        p.setPen(Qt::NoPen);p.setBrush(QColor(13,35,48,237));p.drawRoundedRect(hint,21,21);
        p.setPen(Qt::white);p.drawText(hint,Qt::AlignCenter,tip);
    }
    if (lens) drawLens(p);
}
void Canvas::addText(int index) {
    if(input) return;
    editing=index;
    if(index>=0) preview=marks.at(index);
    textPanel=strip(this);
    auto col=new QVBoxLayout(textPanel);
    col->setContentsMargins(9,9,9,7);col->setSpacing(5);
    input=new QPlainTextEdit;
    input->setObjectName("annotationText");
    input->setPlainText(preview.text);
    input->setPlaceholderText("输入标注文字");
    input->setTabChangesFocus(false);
    input->setLineWrapMode(QPlainTextEdit::NoWrap);
    input->setStyleSheet(QString("QPlainTextEdit {background:%1;color:%2;border:none;font-size:%3px;font-weight:600;}")
        .arg(preview.ink.lightness()>180?"#263c45":"#f3f7f7",preview.ink.name())
        .arg(qBound(15,qRound((preview.textSize>0?preview.textSize*logicalDpiY()/72.:10+preview.weight*4)*scale),36)));
    col->addWidget(input);
    auto controls=new QHBoxLayout;
    controls->addWidget(label("Enter 确认   ·   Shift+Enter 换行","hint"));
    controls->addStretch();
    controls->addWidget(actionButton(Close,"取消文字",[this]{finishText(false);}));
    controls->addWidget(actionButton(Check,"确认文字",[this]{finishText(true);},true));
    col->addLayout(controls);
    textPanel->resize(qMin(400,width()-16),134);
    auto pos=origin+preview.start*scale;
    textPanel->move(clamp(qRound(pos.x())-14,8,width()-textPanel->width()-8),
                    clamp(qRound(pos.y())-14,8,height()-textPanel->height()-8));
    input->installEventFilter(this);
    textPanel->show();input->setFocus();
    positionTools();update();
}
bool Canvas::eventFilter(QObject *watched,QEvent *event) {
    if(watched==input && event->type()==QEvent::KeyPress) {
        auto k=static_cast<QKeyEvent*>(event);
        if(k->key()==Qt::Key_Escape) {finishText(false);return true;}
        if((k->key()==Qt::Key_Return || k->key()==Qt::Key_Enter) &&
           !k->modifiers().testFlag(Qt::ShiftModifier)) {finishText(true);return true;}
    }
    return QWidget::eventFilter(watched,event);
}
void Canvas::finishText(bool keep) {
    if(!input) return;
    auto text=input->toPlainText();
    input->removeEventFilter(this);
    textPanel->hide();textPanel->deleteLater();
    input=nullptr;textPanel=nullptr;
    if(keep && !text.trimmed().isEmpty()) {
        preview.text=text;
        if(editing>=0) marks[editing]=preview;
        else marks<<preview;
        commit();
    }
    editing=-1;
    setFocus();positionTools();update();
}

void Canvas::mousePressEvent(QMouseEvent *e) {
    if (drag!=Idle) return;
    if (input) {finishText(e->button()==Qt::LeftButton);return;}
    if (e->button()==Qt::RightButton) {
        if (tool!=Tool::Select || current>=0) setTool(Tool::Select);
        else if (!selection.isEmpty()) {selection={};positionTools();update();}
        else close();
        return;
    }
    if (e->button()==Qt::MiddleButton) {
        drag=Pan;panStart=e->position()-pan;
        setCursor(Qt::ClosedHandCursor);positionTools();return;
    }
    if (e->button()!=Qt::LeftButton) return;
    original=selection;
    anchor=point=toPixel(e->position());
    current=-1;
    edges=edgeAt(e->position());
    lens=false;
    if (edges && tool==Tool::Select) drag=Adjust;
    else if (!viewRect(selection).contains(e->position())) {
        drag=Create;
        selection=QRect(anchor,anchor);
        tool=Tool::Select;
        for(int i=0;i<tips.size();++i) buttons[i]->setChecked(i==0);
    } else if (tool==Tool::Select) {
        drag=Move;
        for(int i=int(marks.size())-1;i>=0;--i) {
            auto hit=viewRect(marks[i].bounds()).adjusted(-7,-7,7,7);
            if (!hit.contains(e->position())) continue;
            auto t=marks[i].tool;
            if ((t==Tool::Box || t==Tool::Spotlight) && hit.adjusted(14,14,-14,-14).contains(e->position())) continue;
            current=i;preview=marks[i];drag=Relocate;
            weight=qRound(preview.weight);ink=preview.ink;
            for(int j=0;j<colors.size();++j) colors[j]->setChecked(QColor(swatches[j])==ink);
            for(int j=0;j<widths.size();++j) widths[j]->setChecked(steps[j]==weight);
            break;
        }
    } else {
        preview={};
        preview.tool=tool;
        preview.start=preview.end=point;
        preview.ink=ink;
        preview.weight=weight;
        const auto &profile=PixProfile::values();
        preview.radius=profile.value("MarkBar.Geometry.RectRoundRadius").toDouble(-1);
        preview.filled=profile.value("MarkBar.Geometry.Filling").toBool();
        preview.textBackground=profile.value("MarkBar.Text.Background").toBool();
        preview.textOutline=profile.value("MarkBar.Text.Outline").toBool();
        if(!customizedText) preview.textSize=profile.value("MarkBar.Text.Size").toDouble();
        if(!penWidths.contains(Tool::Mosaic) || penWidths.value(Tool::Mosaic)==profile.value("MarkBar.Mosaic.PenWidth").toInt())
            preview.mosaicSize=profile.value("MarkBar.Mosaic.MosaicStrength").toDouble();
        if (tool==Tool::Index) {
            int count=1;
            for(const auto &m:std::as_const(marks)) if(m.tool==Tool::Index) ++count;
            preview.text=QString::number(count);
            marks<<preview;
            commit();return;
        }
        if (tool==Tool::Text) return addText();
        if (tool==Tool::Pen || tool==Tool::Highlight) preview.path<<preview.start;
        drag=Draw;
    }
    positionTools();
    update();
}

void Canvas::mouseMoveEvent(QMouseEvent *e) {
    if(input) return;
    point=toPixel(e->position());
    auto delta=point-anchor;
    lens=(selection.isEmpty() || drag==Create || drag==Adjust || e->modifiers().testFlag(Qt::AltModifier))
         && lensEnabled;
    switch(drag) {
    case Idle: {
        int edge=tool==Tool::Select ? edgeAt(e->position()) : 0;
        if (edge==Left || edge==Right) setCursor(Qt::SizeHorCursor);
        else if(edge==Top || edge==Bottom) setCursor(Qt::SizeVerCursor);
        else if(edge) setCursor(edge==(Left|Top) || edge==(Right|Bottom)? Qt::SizeFDiagCursor:Qt::SizeBDiagCursor);
        else setCursor(tool==Tool::Select && viewRect(selection).contains(e->position()) ? Qt::SizeAllCursor : Qt::CrossCursor);
        break;
    }
    case Pan:pan=e->position()-panStart;updateLayout();break;
    case Create:
        // QRect::normalized() swaps the half-open edges of an inverted rect.
        // These are inclusive pixel indices, so order them before construction.
        selection=QRect(QPoint(qMin(point.x(),anchor.x()),qMin(point.y(),anchor.y())),
                        QPoint(qMax(point.x(),anchor.x()),qMax(point.y(),anchor.y())));
        break;
    case Move:
        selection.moveTopLeft({clamp(original.left()+delta.x(),0,image.width()-original.width()),
                               clamp(original.top()+delta.y(),0,image.height()-original.height())});
        break;
    case Adjust:
        selection=original;
        if(edges&Left) selection.setLeft(clamp(original.left()+delta.x(),0,original.right()));
        if(edges&Right) selection.setRight(clamp(original.right()+delta.x(),original.left(),image.width()-1));
        if(edges&Top) selection.setTop(clamp(original.top()+delta.y(),0,original.bottom()));
        if(edges&Bottom) selection.setBottom(clamp(original.bottom()+delta.y(),original.top(),image.height()-1));
        break;
    case Relocate:marks[current]=preview;marks[current].translate(delta);break;
    case Draw:
        if (e->modifiers().testFlag(Qt::ShiftModifier)) {
            if (tool==Tool::Box || tool==Tool::Oval) {
                int len=qMin(qAbs(delta.x()),qAbs(delta.y()));
                point=anchor+QPoint(delta.x()<0?-len:len,delta.y()<0?-len:len);
            } else if (qAbs(delta.x())>qAbs(delta.y())) point.setY(anchor.y());
            else point.setX(anchor.x());
        }
        preview.end=point;
        if(!preview.path.empty() && preview.path.last()!=point) preview.path<<QPointF(point);
        break;
    }
    update();
}
void Canvas::mouseReleaseEvent(QMouseEvent *e) {
    if (drag==Idle) return;
    mouseMoveEvent(e);
    auto old=drag;drag=Idle;lens=false;
    if(old==Create && copyOnSelect && selection.width()>1 && selection.height()>1)
        return emit requested(Output::Copy);
    if(old==Draw && tool==Tool::Mosaic && point==anchor) {
        auto delta=QPointF(weight/2.,weight/2.);
        preview.start-=delta;
        preview.end+=delta;
        marks<<preview;commit();
    }
    if(old==Draw && (point!=anchor || !preview.path.isEmpty())) { marks<<preview;commit(); }
    if(old==Relocate && point!=anchor) commit();
    positionTools();update();
}
void Canvas::mouseDoubleClickEvent(QMouseEvent *e) {
    if(e->button()!=Qt::LeftButton || tool!=Tool::Select) return;
    drag=Idle;
    if(current>=0 && marks[current].tool==Tool::Text) return addText(current);
    if(selection.width()<=1 && selection.height()<=1) selection=image.rect();
    emit requested(Output::Copy);
}
void Canvas::leaveEvent(QEvent *) {lens=false;update();}
void Canvas::setZoom(qreal level,QPointF center) {
    auto before=(center-origin)/scale;
    auto ratio=qBound(1.,level,100.)/zoom;
    zoom*=ratio;
    pan=center-before*scale*ratio-QPointF((width()-image.width()*scale*ratio)/2,
                                          (height()-image.height()*scale*ratio)/2);
    updateLayout();
}
void Canvas::wheelEvent(QWheelEvent *e) {
    if(drag==Idle && !input) setZoom(zoom*std::pow(1.18,e->angleDelta().y()/120.),e->position());
}
void Canvas::keyReleaseEvent(QKeyEvent *e) {
    if(e->key()==Qt::Key_Alt && drag==Idle && !selection.isEmpty()) {lens=false;update();}
}
void Canvas::keyPressEvent(QKeyEvent *e) {
    auto key=e->key();
    bool ctrl=e->modifiers()&Qt::ControlModifier,shift=e->modifiers()&Qt::ShiftModifier;
    if(key==Qt::Key_Escape || (ctrl && key==Qt::Key_W)) {close();return;}
    if (drag!=Idle) return;
    if (e->matches(QKeySequence::Undo)) return undo(false);
    if (e->matches(QKeySequence::Redo) || (ctrl && key==Qt::Key_Y)) return undo(true);
    if (ctrl && key==Qt::Key_A) {selection=image.rect();positionTools();update();return;}
    if (key==Qt::Key_0 && !shift) {setZoom(1,rect().center());return;}
    if (!ctrl && key==Qt::Key_C && e->modifiers().testFlag(Qt::AltModifier)) {
        qApp->clipboard()->setText(QString("%1, %2").arg(point.x()).arg(point.y()));
        close();return;
    }
    if (!ctrl && key==Qt::Key_C) {
        qApp->clipboard()->setText(image.pixelColor(point).name().toUpper());
        close();return;
    }
    if(key==Qt::Key_Alt) {lens=lensEnabled;update();return;}
    if(selection.isEmpty()) return;
    if (ctrl && key==Qt::Key_S) return emit requested(shift?Output::QuickSave:Output::Save);
    if (ctrl && key==Qt::Key_T) return emit requested(Output::Pin);
    if (key==Qt::Key_Return || key==Qt::Key_Enter || (ctrl && key==Qt::Key_C))
        return emit requested(Output::Copy);
    if (key==Qt::Key_Space) {showTools=!showTools;positionTools();return;}
    if (key==Qt::Key_Delete && current>=0) {marks.removeAt(current);current=-1;commit();return;}
    if (key==Qt::Key_V) return setTool(Tool::Select);
    if (key==Qt::Key_O) return setTool(Tool::Oval);
    if (key==Qt::Key_G) return emit requested(Output::Record);
    if (key==Qt::Key_L) return emit requested(Output::Long);
    if (key==Qt::Key_E) return emit requested(Output::OCR);
    if (shift) {
        QString symbols=")!@#$%^&*(";
        auto i=symbols.indexOf(QChar(ushort(key)));
        if(i>=0) key=int(Qt::Key_0)+int(i);
        if(key>=Qt::Key_0 && key<=Qt::Key_8) {
            int n=key-Qt::Key_0;
            return setTool(n==0?Tool::Spotlight:n==1?(tool==Tool::Box?Tool::Oval:Tool::Box):Tool(n+1));
        }
    }
    QPoint d((key==Qt::Key_Right)-(key==Qt::Key_Left),(key==Qt::Key_Down)-(key==Qt::Key_Up));
    if(d.isNull()) return;
    if (shift) d*=10;
    if(current>=0) {marks[current].translate(d);commit();}
    else if(ctrl) {
        selection.setRight(clamp(selection.right()+d.x(),selection.left(),image.width()-1));
        selection.setBottom(clamp(selection.bottom()+d.y(),selection.top(),image.height()-1));
    } else selection.moveTopLeft({clamp(selection.x()+d.x(),0,image.width()-selection.width()),
                                   clamp(selection.y()+d.y(),0,image.height()-selection.height())});
    positionTools();update();
}
