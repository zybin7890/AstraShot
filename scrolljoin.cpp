#include "scrolljoin.h"
#include <QHash>
#include <algorithm>
#include <array>
#include <cstring>

namespace {
using Row=std::array<quint32,4>;
using Rows=QList<Row>;

// Sample separate strips so that an animated cursor or a scrollbar along the
// edge cannot decide a match alone. Repeated lines are not used as anchors.
Rows signatures(const QImage &im) {
    Rows rows(im.height());
    const int left=im.width()/64, span=im.width()-left-im.width()/24;
    int xs[96];
    for(int i=0;i<96;++i) xs[i]=left+(2*i+1)*span/192;
    for(int y=0;y<im.height();++y) {
        auto p=reinterpret_cast<const QRgb*>(im.constScanLine(y));
        for(int band=0;band<4;++band) {
            quint32 hash=2166136261u;
            for(int x=band*24;x<(band+1)*24;++x) hash=(hash^(p[xs[x]]&0xffffffu))*16777619u;
            rows[y][band]=hash;
        }
    }
    return rows;
}

bool stable(const QImage &a,const QImage &b) {
    if(a.cacheKey()==b.cacheKey()) return true;
    if(a.size()!=b.size() || a.format()!=b.format()) return false;
    // A stationary screen usually matches exactly. A small, local cursor
    // change is allowed, but a one-pixel shift on many rows must reset the gate.
    int affected=0;
    for(int y=0;y<a.height();++y) {
        auto p=reinterpret_cast<const QRgb*>(a.constScanLine(y));
        auto q=reinterpret_cast<const QRgb*>(b.constScanLine(y));
        if(std::memcmp(p,q,a.width()*4)==0) continue;
        int changed=0;
        for(int x=0;x<a.width();x+=qMax(1,a.width()/128))
            if((p[x]&0xffffff)!=(q[x]&0xffffff) && ++changed>6) return false;
        if(changed && ++affected>qMin(16,a.height()/24)) return false;
    }
    return true;
}

struct Motion {int delta=0,cut=0;};
Motion locate(const QImage &before,const QImage &after,int from) {
    const auto a=signatures(before),b=signatures(after);
    const int h=before.height();
    int top=0,end=h;
    while(top<end && a[top]==b[top]) ++top;
    while(end>top && a[end-1]==b[end-1]) --end;
    if(end-top<24) return {};
    const int minimum=qMax(20,(end-top)/8);
    const int reach=end-top-minimum;
    QList<int> votes(2*h+1,0);
    QHash<quint32,int> index;
    index.reserve(end-top);
    for(int band=0;band<4;++band) {
        index.clear();
        for(int y=top;y<end;++y) {
            if(a[y][band]==b[y][band]) continue;
            auto key=a[y][band];
            auto it=index.find(key);
            if(it==index.end()) index.insert(key,y);
            else it.value()=-1;
        }
        for(int y=top;y<end;++y) {
            if(a[y][band]==b[y][band]) continue;
            int old=index.value(b[y][band],-1);
            if(old>=0 && qAbs(old-y)<=reach) ++votes[h+old-y];
        }
    }
    QList<int> candidates;
    for(int d=-reach;d<=reach;++d)
        if(d && votes[h+d]>=4) candidates<<d;
    std::sort(candidates.begin(),candidates.end(),[&](int x,int y){return votes[h+x]>votes[h+y];});
    Motion winner;
    // Check both scroll directions. A reverse match must not be treated as
    // novel content, even when some of the rows happen to repeat.
    for(int d:candidates.mid(0,12)) {
        int shift=qAbs(d);
        const Rows &prior=d>0?a:b,&next=d>0?b:a;
        int count=0,miss=0,first=-1,final=-1;
        for(int y=top;y<end-shift;++y) {
            const auto &p=prior[y+shift],&q=next[y];
            if(prior[y]==next[y] && prior[y+shift]==next[y+shift]) continue;
            int errors=0;
            for(int k=0;k<4;++k) errors+=p[k]!=q[k];
            miss+=errors;
            if(errors<2) {
                if(first<0) first=y;
                final=y;
            }
            ++count;
        }
        if(count<6 || first<0 || final-first<qMax(8,minimum/3) || miss>qMax(2,count/10)) continue;
        // Retain the old frame above a verified line in the moving body and
        // the new one below it. Fixed top/bottom chrome then occurs only once.
        int middle=(first+final)/2;
        int cut=-1;
        for(int distance=0;distance<=final-first && cut<0;++distance) {
            for(int y:{middle-distance,middle+distance}) {
                if(y<first || y>final || (d>0 && y+d<from) || prior[y+shift]!=next[y]) continue;
                auto p=(d>0?before:after).constScanLine(y+shift);
                auto q=(d>0?after:before).constScanLine(y);
                int margin=before.width()/24;
                if(std::memcmp(p+4*margin,q+4*margin,(before.width()-2*margin)*4)==0) {cut=y;break;}
            }
        }
        if(cut<0) continue;
        if(winner.delta) return {};
        winner={d,cut};
    }
    return winner;
}
}

void ScrollJoin::clearPending() {pending={};settled=false;}
ScrollJoin::Result ScrollJoin::observe(const QImage &frame) {
    if(frame.isNull() || frame.width()<24 || frame.height()<48 ||
       (!last.isNull() && frame.size()!=last.size())) return Resized;
    if(frame.height()>32000 || qint64(frame.width())*frame.height()>90000000) return Limit;
    auto page=frame.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if(page.devicePixelRatio()!=1) page.setDevicePixelRatio(1);
    if(pending.isNull() || !stable(pending,page)) {
        pending=page;settled=false;
        return Waiting;
    }
    if(settled) return Duplicate;
    settled=true;
    return accept(page);
}
ScrollJoin::Result ScrollJoin::accept(QImage next) {
    if(last.isNull()) {
        last=next;rows=last.height();return First;
    }
    if(stable(last,next)) return Duplicate;
    auto match=locate(last,next,from);
    if(match.delta<0) return Reverse;
    if(!match.delta || match.cut+match.delta<from) return Uncertain;
    int total=rows+match.delta;
    if(total>32000 || qint64(width())*total>90000000) return Limit;
    int add=match.cut+match.delta-from;
    auto strip=add?last.copy(0,from,width(),add):QImage();
    if(add && strip.isNull()) return Limit;
    strips<<strip;
    history.append({last,from,match.delta});
    const int limit=qBound(1,int((48LL*1024*1024)/last.sizeInBytes()),32);
    while(history.size()>limit) history.removeFirst();
    from=match.cut;rows=total;last=next;
    return Appended;
}
bool ScrollJoin::undo() {
    if(history.isEmpty()) return false;
    auto state=history.takeLast();
    last=state.previous;from=state.from;rows-=state.delta;
    strips.removeLast();
    clearPending();
    return true;
}
QImage ScrollJoin::image(int maxRows) const {
    if(last.isNull()) return {};
    int n=maxRows>0?qMin(rows,maxRows):rows;
    QImage out(width(),n,QImage::Format_ARGB32_Premultiplied);
    if(out.isNull()) return {};
    int remaining=n;
    auto place=[&](const QImage &source,int start) {
        int take=qMin(remaining,source.height()-start);
        if(take<=0) return;
        remaining-=take;
        std::memcpy(out.scanLine(remaining),source.constScanLine(source.height()-take),
                    size_t(take)*out.bytesPerLine());
    };
    place(last,from);
    for(int i=int(strips.size())-1;i>=0 && remaining>0;--i) place(strips.at(i),0);
    return out;
}
