#pragma once
#include <QImage>
#include <QList>

// One page-sized live frame plus committed, non-overlapping strips. The full
// canvas is assembled only for review/export. No resampling enters the result.
class ScrollJoin {
public:
    enum Result { Waiting, First, Appended, Duplicate, Reverse, Uncertain, Resized, Limit };
    Result observe(const QImage &frame);
    void clearPending();
    bool undo();
    bool canUndo() const {return !history.isEmpty();}
    int sections() const {return last.isNull()?0:int(strips.size())+1;}
    int height() const {return rows;}
    int width() const {return last.width();}
    int lastDelta() const {return history.isEmpty()?0:history.last().delta;}
    QImage image(int maxRows=0) const;
private:
    struct Undo { QImage previous; int from,delta; };
    QList<QImage> strips;
    QList<Undo> history;
    QImage last,pending;
    int rows=0,from=0;
    bool settled=false;
    Result accept(QImage next);
};
