#pragma once
#include "scrolljoin.h"
#include <QTimer>
#include <QWidget>
#include <functional>

class ScreenStream;
class RegionPreview;
class QScrollArea;
class QStackedWidget;
class QSpinBox;
class QCheckBox;
class QLabel;
class QPushButton;

class ScrollPage final: public QWidget {
    Q_OBJECT
public:
    using Source=std::function<QImage()>;
    explicit ScrollPage(QWidget *parent,Source simulated={});
    ~ScrollPage() override;
    void enter(QRect previous,QSize size);
    void leave();
    bool inProgress() const;
    bool running() const;
    QImage result() const;
public slots:
    void pause();
    void stop();
signals:
    void back();
    void save(QImage image);
    void copy(QImage image);
    void edit(QImage image);
    void statusChanged(QString text);
private:
    enum State { Dormant,Requesting,Selecting,Live,Paused,Review };
    State state=Dormant;
    ScrollJoin join;
    Source simulated;
    QTimer timer;
    ScreenStream *source=nullptr;
    QImage first,finalImage;
    qint64 previousKey=0;
    bool repeated=false;
    QRect previous,crop;
    QString scrollWarning;
    QSize original,frameSize;
    QStackedWidget *view;
    RegionPreview *picker;
    QScrollArea *scroll;
    QLabel *image,*title,*badge,*summary,*help,*message;
    QWidget *geometryBox,*commands;
    QSpinBox *x,*y,*w,*h;
    QCheckBox *minimize;
    QPushButton *primary,*secondary,*undo,*restart,*manual;
    void request();
    void prepare(QImage frame);
    void release();
    void start();
    void sample();
    void refreshPreview();
    void updateState(State next);
    void changeCrop(QRect area);
    void returnToManual();
    void interrupted(QString reason);
};
