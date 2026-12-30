#pragma once
#include <functional>
#include <memory>
#include <QDialog>
#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
class QLabel;
class QProgressBar;
class QShortcut;
class QComboBox;
class QPushButton;
class ScreenStream;
class VideoEncoder;
class VideoReplay;

class RegionPreview final : public QWidget
{
    Q_OBJECT
public:
    explicit RegionPreview ( QWidget* parent = nullptr );
    void  reset ( QImage frame, QRect region = {} );
    QRect area () const
    {
        return selected;
    }
    void selectAll ()
    {
        reset ( image );
    }
signals:
    void changed ( QRect area );

protected:
    void paintEvent ( QPaintEvent* ) override;
    void mousePressEvent ( QMouseEvent* ) override;
    void mouseMoveEvent ( QMouseEvent* ) override;
    void mouseReleaseEvent ( QMouseEvent* ) override;

private:
    QImage image;
    QPoint anchor;
    QRect  selected;
    bool   dragging = false;
    QRectF viewport () const;
    QPoint mapPosition ( QPointF point ) const;
};

class RecordingAudio
{
public:
    enum class Source
    {
        Silent,
        System,
        Microphone
    };
    virtual ~RecordingAudio ()                           = default;
    virtual bool start ( Source source, QString& error ) = 0;
    virtual bool awaitingSamples () const
    {
        return false;
    }
    // Elapsed time since this input was opened, including device setup.
    virtual QByteArray read ( qint64 segmentNs, QString& error ) = 0;
    virtual void       stop ()                                   = 0;
};

class Recorder final : public QDialog
{
    Q_OBJECT
public:
    using FrameSource = std::function<QImage ()>;
    explicit Recorder (
        QRect                           initial        = {},
        QSize                           original       = {},
        FrameSource                     synthetic      = {},
        std::unique_ptr<RecordingAudio> syntheticSound = {}
    );
    ~Recorder () override;
    bool isRecording () const;
    bool saveTo ( const QString& path, QString& error );
    void setAudioSource ( RecordingAudio::Source source );
    void startSelection ();
public slots:
    void stop ();
    void reject () override;
signals:
    void statusChanged ( QString text );
    void fileReady ();

private:
    enum Stage
    {
        Idle,
        Waiting,
        Preview,
        Countdown,
        Connecting,
        Recording,
        Paused,
        Finishing,
        Ready,
        Saved
    };
    Stage          stage = Idle;
    RegionPreview* preview;
    QLabel *       heading, *badge, *detail, *sizeText, *explanation;
    QWidget *      options, *intro;
    QComboBox *    delay, *length, *sound, *mode, *toolbar;
    QPushButton*   sourceInfo;
    VideoReplay*   replay = nullptr;
    bool           quick = false, excluded = false, directSelection = false;
    void           showEvent ( QShowEvent* event ) override;
    bool           chooseToolbar ();
    void           placeToolbar ();
    void           restoreToolbar ();
    void           saveOriginal ();
    void           openReplay ();
    QString        exportSuffix () const;
    using Source                             = RecordingAudio::Source;
    Source                          selected = Source::Silent;
    Source                          recorded = Source::Silent;
    std::unique_ptr<RecordingAudio> input;
    QTimer                          soundTimer;
    qint64                          inputLeadInNs = 0;
    bool                            listening     = false;
    bool                            startInput ( QString& error );
    void                            startSegment ();
    void                            stopInput ();
    void                            pollInput ();
    QString                         soundLabel () const;
    QProgressBar*                   progress;
    QShortcut*                      pauseKey;
    int                             captureFps = 30;
    void                            displayTime ( qint64 ns );
    void                            freeze ();
    bool                            submitResumeFrame ( int through, QString& error );
    QImage                          resumeFrame;
    QPushButton *                   primary, *secondary, *cancel, *all;
    FrameSource                     synthetic;
    ScreenStream*                   stream        = nullptr;
    bool                            captureRegion = false;
    VideoEncoder*                   video         = nullptr;
    QTimer                          timer;
    QElapsedTimer                   clock;
    // Nanoseconds of active recording, excluding all pauses.
    qint64  elapsed = 0, limit = 0;
    QRect   initial, region;
    QSize   original, frameSize;
    QString saved, warning;
    void    setStage ( Stage s );
    void    choose ();
    void    beginSelection ();
    void    received ( QImage image );
    void    releaseSource ();
    void    reset ( QString message = {} );
    void    begin ();
    void    process ( bool resuming = false );
    void    pause ();
    void    action ();
    void    save ();
    void    updateInfo ();
    void    cleanup ();
};
