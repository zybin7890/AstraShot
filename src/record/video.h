#pragma once
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QQueue>
#include <QTemporaryDir>
#include <QTimer>

class VideoEncoder final : public QObject
{
    Q_OBJECT
public:
    explicit VideoEncoder ( QObject* parent );
    static QString executable ();
    ~VideoEncoder () override;
    enum class Format
    {
        Mp4,
        Gif,
        WebP
    };
    bool         start ( QRect source, Format type, QString& error );
    bool         start ( QRect source, Format type, QString& error, int frameRate, int longestEdge );
    static QSize scaledSize ( QSize source, int longestEdge );
    bool         push ( const QImage& frame, QString& error );
    bool         pushResume ( const QImage& frame, QString& error );
    bool         pushAt ( const QImage& frame, int target, QString& error );
    void         holdUntil ( int target );
    int          backlog () const
    {
        return frames - written;
    }
    int repeats () const
    {
        return repeated;
    }
    // Signed 16-bit little-endian stereo at 48 kHz. Both clocks refer to
    // active recording time, excluding pauses.
    bool enableAudio ( QString& error );
    bool appendAudio ( const QByteArray& data, qint64 throughNs, QString& error );
    bool alignAudio ( qint64 throughNs, QString& error );
    bool hasAudio () const
    {
        return muxed;
    }
    QString audioWarning () const
    {
        return soundWarning;
    }
    void finalize ();
    void discard ();
    bool save ( const QString& path, QString& error ) const;
    // Owned by this encoder until cleanup. Only a finalized clip can be decoded.
    QString playbackFile () const
    {
        return valid ? file : QString ();
    }
    int rate () const
    {
        return fps;
    }
    int count () const
    {
        return frames;
    }
    QSize size () const
    {
        return extension == "mp4" ? output + QSize ( output.width () % 2, output.height () % 2 ) : output;
    }
    QSize contentSize () const
    {
        return output;
    }
    bool    writable () const;
    QString suffix () const
    {
        return extension;
    }
signals:
    void complete ( QString error );

private:
    QTemporaryDir folder;
    QProcess      encoder, mux;
    QFile         pcm;
    QString       combined, soundWarning;
    bool          receivedAudio = false, muxed = false, muxing = false;
    void          multiplex ();
    void          keepVideo ();
    bool          resizeAudio ( qint64 bytes, QString& error );
    QTimer        timeout;
    QByteArray    diagnostic;
    QString       file, extension;
    QRect         crop;
    QSize         output;
    struct Run
    {
        QImage image;
        int    through;
    };
    QQueue<Run> queue;
    QImage      previous;
    int         fps = 0, frames = 0, written = 0, repeated = 0, maxQueue = 0;
    qint64      frameBytes = 0, pipeBudget = 0;
    bool        channelClosed = false;
    void        drain ();
    bool        stopped = false, valid = false, finished = false;
    void        finish ( QString error );
};
