#pragma once
#include <memory>
#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusUnixFileDescriptor>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QScreen>
#include <QTimer>

class PipeReader
{
public:
    virtual ~PipeReader ()                                     = default;
    virtual QImage                     pull ( QString& error ) = 0;
    static std::unique_ptr<PipeReader> open ( int fd, uint node, quint64 serial, QString& error );
};

QRect logicalCaptureRect ( const QRect& pixels, QSize full, QSize size, qreal dpi );

// A fresh instance owns exactly one consent flow and its stream.
class ScreenStream final
    : public QObject
    , protected QDBusContext
{
    Q_OBJECT
public:
    explicit ScreenStream ( QObject* parent );
    ~ScreenStream () override;
    void   begin ( bool includePointer = true );
    QImage next ( QString& error );
    QImage nextRegion ( const QRect& pixels, QSize full, QString& error );
    QScreen* capturedScreen () const
    {
        return screen.data ();
    }
    void   stop ();
signals:
    void ready ( QImage first );
    void interrupted ( QString reason );
private slots:
    void response ( uint code, const QVariantMap& result );
    void closed ( const QVariantMap& details );

private:
    QDBusConnection             bus = QDBusConnection::sessionBus ();
    QString                     request, session, stage;
    QDBusUnixFileDescriptor     remote;
    std::unique_ptr<PipeReader> reader;
    QPointer<QScreen>           screen;
    QTimer                      timeout, poll;
    bool                        active      = false;
    uint                        sourceTypes = 3;
    bool                        withPointer = false;
    QImage                      latest;
    void                        fail ( QString reason );
    bool                        subscribe ( const QString& path );
    void                        ask ( const QString& method, QVariantMap options = {} );
    void                        openRemote ( uint node, quint64 serial );
};
