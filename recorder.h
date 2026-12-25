#pragma once
#include <QDialog>
#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <functional>
class QLabel;
class QComboBox;
class QPushButton;
class ScreenStream;
class VideoEncoder;

class RegionPreview final:public QWidget {
    Q_OBJECT
public:
    explicit RegionPreview(QWidget *parent=nullptr);
    void reset(QImage frame,QRect region={});
    QRect area() const {return selected;}
    void selectAll() { reset(image); }
signals:
    void changed(QRect area);
protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
private:
    QImage image;
    QPoint anchor;
    QRect selected;
    bool dragging=false;
    QRectF viewport() const;
    QPoint mapPosition(QPointF point) const;
};

class Recorder final:public QDialog {
    Q_OBJECT
public:
    using FrameSource=std::function<QImage()>;
    explicit Recorder(QRect initial={},QSize original={},FrameSource synthetic={});
    ~Recorder() override;
    bool isRecording() const;
    bool saveTo(const QString &path,QString &error);
public slots:
    void stop();
    void reject() override;
signals:
    void statusChanged(QString text);
    void fileReady();
private:
    enum Stage { Idle,Waiting,Preview,Countdown,Recording,Paused,Finishing,Ready,Saved };
    Stage stage=Idle;
    RegionPreview *preview;
    QLabel *heading,*badge,*detail,*sizeText,*explanation;
    QWidget *options,*intro;
    QComboBox *format,*delay;
    QPushButton *primary,*secondary,*cancel,*all;
    FrameSource synthetic;
    ScreenStream *stream=nullptr;
    VideoEncoder *video=nullptr;
    QTimer timer;
    QElapsedTimer clock;
    qint64 elapsed=0;
    QRect initial,region;
    QSize original,frameSize;
    QString saved,warning;
    void setStage(Stage s);
    void choose();
    void received(QImage image);
    void releaseSource();
    void reset(QString message={});
    void begin();
    void process();
    void pause();
    void action();
    void save();
    void updateInfo();
    void cleanup();
};
