#pragma once
#include <QImage>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>

class VideoEncoder final: public QObject {
    Q_OBJECT
public:
    explicit VideoEncoder(QObject *parent);
    ~VideoEncoder() override;
    enum class Format { Mp4, Gif, WebP };
    bool start(QRect source,Format type,QString &error);
    bool push(const QImage &frame,QString &error);
    void finalize();
    void discard();
    bool save(const QString &path,QString &error) const;
    int rate() const {return fps;}
    int count() const {return frames;}
    QSize size() const {
        return extension=="mp4"?output+QSize(output.width()%2,output.height()%2):output;
    }
    bool writable() const;
    QString suffix() const {return extension;}
signals:
    void complete(QString error);
private:
    QTemporaryDir folder;
    QProcess encoder;
    QTimer timeout;
    QByteArray diagnostic;
    QString file,extension;
    QRect crop;
    QSize output;
    int fps=0,frames=0;
    bool stopped=false,valid=false,finished=false;
    void finish(QString error);
};
