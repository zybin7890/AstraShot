#include "imaging.h"
#include "profile.h"
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QImageReader>
#include <QImageWriter>
#include <QPainterPath>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUuid>
#include <cmath>
#include <algorithm>

namespace {
QFont typeface(qreal weight,qreal size=0) {
    QFont f=qApp->font();
    if(size>0) f.setPointSizeF(size);
    else f.setPixelSize(qRound(10+weight*4));
    f.setWeight(QFont::DemiBold);
    return f;
}
}
void Mark::translate(QPointF delta) {
    start+=delta;
    end+=delta;
    path.translate(delta);
}

QRectF Mark::bounds() const {
    if (tool==Tool::Index) {
        qreal radius=11+weight*2;
        return QRectF(start-QPointF(radius,radius),QSizeF(radius*2,radius*2));
    }
    if (tool==Tool::Text)
        return QFontMetricsF(typeface(weight,textSize)).boundingRect(QRectF(0,0,65536,65536),
                                                        Qt::AlignLeft|Qt::AlignTop,text).translated(start);
    if (!path.empty()) return path.boundingRect();
    return QRectF(start,end).normalized();
}

void Mark::draw(QPainter &p,const QImage &source) const {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(ink,weight,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    auto box=bounds();
    switch (tool) {
    case Tool::Box:case Tool::Oval: {
        if(filled) p.setBrush(ink);
        qreal rounding=radius<0?weight:radius;
        if(tool==Tool::Box) p.drawRoundedRect(box,rounding,rounding);
        else p.drawEllipse(box);
        break;
    }
    case Tool::Line: p.drawLine(start,end); break;
    case Tool::Arrow: {
        QLineF axis(start,end);
        if (axis.length()<1) break;
        QPointF n=(end-start)/axis.length(),normal(-n.y(),n.x());
        qreal h=qMin(axis.length()*0.65,weight*4+7);
        QPointF neck=end-n*h;
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawPolygon(QPolygonF{start-normal*0.6,neck-normal*weight,neck-normal*h*0.48,
                               end,neck+normal*h*0.48,neck+normal*weight,start+normal*0.6});
        break;
    }
    case Tool::Pen: case Tool::Highlight: {
        if (tool==Tool::Highlight) {
            auto marker=ink;
            marker.setAlpha(94);
            p.setPen(QPen(marker,weight*5+5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        }
        if (path.size()<=1) p.drawPoint(start);
        else p.drawPolyline(path);
        break;
    }
    case Tool::Text:
        p.setFont(typeface(weight,textSize));
        if(textBackground) {
            auto bg=ink.lightness()>165?QColor(16,35,44,240):QColor(255,255,255,241);
            p.setPen(Qt::NoPen);p.setBrush(bg);p.drawRoundedRect(box.adjusted(-5,-3,5,3),4,4);
        }
        if(textOutline) {
            p.setPen(ink.lightness()>165?Qt::black:Qt::white);
            for(int dx=-1;dx<=1;++dx) for(int dy=-1;dy<=1;++dy)
                if(dx || dy) p.drawText(box.translated(dx,dy),Qt::AlignLeft|Qt::AlignTop|Qt::TextDontClip,text);
        }
        p.setPen(ink);
        p.drawText(box.adjusted(0,0,2,2),Qt::AlignLeft|Qt::AlignTop|Qt::TextDontClip,text);
        break;
    case Tool::Index: {
        p.setBrush(ink);
        p.setPen(QPen(Qt::white,qMax(1.,weight/2)));
        p.drawEllipse(box);
        p.setFont(typeface(weight*0.65));
        p.setPen(ink.lightness()>165 ? QColor("#1b3741") : QColor(Qt::white));
        p.drawText(box,Qt::AlignCenter,text);
        break;
    }
    case Tool::Mosaic: {
        const auto area=box.toAlignedRect().intersected(source.rect());
        if (area.isEmpty()) break;
        const int tile=qRound(mosaicSize>0?mosaicSize:6+weight*3);
        const auto blocks=source.copy(area).scaled(qMax(1,area.width()/tile),qMax(1,area.height()/tile),
                                                  Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
        p.setRenderHint(QPainter::SmoothPixmapTransform,false);
        p.drawImage(area,blocks);
        break;
    }
    case Tool::Spotlight: {
        QPainterPath dim;
        dim.addRect(QRectF(source.rect()));
        dim.addRoundedRect(box,6,6);
        p.fillPath(dim,QColor(10,19,35,140));
        break;
    }
    default: break;
    }
    p.restore();
}

QImage renderArea(const QImage &image,QRect rect,const QList<Mark> &marks) {
    rect=rect.intersected(image.rect());
    if (rect.isEmpty()) return {};
    auto out=image.copy(rect).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&out);
    painter.translate(-rect.topLeft());
    for (const auto &m:marks) m.draw(painter,image);
    painter.end();
    return out;
}

// Compare compact horizontal signatures first, then verify the winning seam
// against a denser sample. Prefer a larger overlap for an equally good match.
int overlapRows(const QImage &upper,const QImage &lower) {
    int n=std::min({upper.height(),lower.height(),8192});
    int width=lower.width();
    if (width!=upper.width() || n<12 || !width) return 0;
    auto extract=[&](const QImage &img,int top) {
        QImage bands(40,n,QImage::Format_RGB32);
        for(int y=0;y<n;++y) {
            auto row=reinterpret_cast<QRgb*>(bands.scanLine(y));
            for(int x=0;x<40;++x)
                row[x]=img.pixel((2*x+1)*width/80,y+top);
        }
        return bands;
    };
    auto a=extract(upper,upper.height()-n),b=extract(lower,0);
    auto score=[&](int k,int rows) {
        qint64 err=0;
        for(int i=0;i<rows;++i) {
            int y=i*k/rows;
            auto ra=reinterpret_cast<const QRgb*>(a.constScanLine(n-k+y));
            auto rb=reinterpret_cast<const QRgb*>(b.constScanLine(y));
            for(int x=0;x<40;++x) {
                err+=qAbs(qRed(ra[x])-qRed(rb[x]))+qAbs(qGreen(ra[x])-qGreen(rb[x]))+
                     qAbs(qBlue(ra[x])-qBlue(rb[x]));
            }
        }
        return double(err)/(120*rows);
    };
    int best=0;
    double low=6;
    for (int k=n;k>=qMax(12,n/40);--k) {
        if (score(k,12)>low+2) continue;
        double d=score(k,qMin(k,128));
        if (d<low) { low=d; best=k; }
        if (d==0) break;
    }
    return best;
}

QImage stitch(const QImage &upper,const QImage &lower,int overlap) {
    if (upper.width()!=lower.width() || overlap<0 || overlap>qMin(upper.height(),lower.height())) return {};
    qint64 h=qint64(upper.height())+lower.height()-overlap;
    if (h>32000 || h*upper.width()>90000000) return {};
    QImage result(upper.width(),int(h),QImage::Format_ARGB32_Premultiplied);
    if (result.isNull()) return {};
    QPainter p(&result);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.drawImage(0,0,upper);
    if (lower.height()>overlap)
        p.drawImage(QPoint(0,upper.height()),lower,QRect(0,overlap,lower.width(),lower.height()-overlap));
    p.end();
    return result;
}

QImage loadPicture(const QString &file) {
    QImageReader reader(file);
    reader.setAutoTransform(true);
    auto image=reader.read();
    if (!image.isNull()) image.setDevicePixelRatio(1);
    return image;
}

bool writePicture(const QImage &image,const QString &file,QString &error) {
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly)) { error=out.errorString(); return false; }
    auto suffix=QFileInfo(file).suffix().toLower().toLatin1();
    QImageWriter writer(&out,suffix);
    if (suffix=="jpg" || suffix=="jpeg") writer.setQuality(PixProfile::values().value("Save.SaveQuality").toInt(95));
    if (!writer.write(image)) { error=writer.errorString(); return false; }
    if (!out.commit()) { error=out.errorString(); return false; }
    return true;
}

QString historyDir() {
    const auto root=qApp->property("storageRoot").toString();
    return (root.isEmpty()?QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation):root)+"/history";
}

QStringList historyFiles() {
    QDir dir(historyDir());
    QStringList paths;
    for (const auto &name:dir.entryList({"shot-*.png"},QDir::Files|QDir::NoSymLinks,QDir::Time))
        paths<<dir.absoluteFilePath(name);
    return paths;
}

void trimHistory(int limit) {
    const auto paths=historyFiles();
    for (int i=qMax(0,limit);i<paths.size();++i) QFile::remove(paths[i]);
}

bool remember(const QImage &image) {
    int limit=QSettings().value("history",20).toInt();
    if (limit<=0) return true;
    if (!QDir().mkpath(historyDir())) return false;
    const auto id=QUuid::createUuid().toString(QUuid::Id128);
    QString error;
    if (!writePicture(image,historyDir()+"/shot-"+id+".png",error)) return false;
    trimHistory(limit);
    return true;
}
