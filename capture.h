#pragma once
#include <QImage>
#include <QObject>
#include <QVariantMap>

class Capture final : public QObject
{
    Q_OBJECT
public:
    explicit Capture ( QObject* parent = nullptr )
        : QObject ( parent )
    {
    }
    void        request ();
    static bool usesPortal ();
    static bool directScreen ();
signals:
    void finished ( QImage image, QString error );
private slots:
    void response ( uint code, const QVariantMap& result );

private:
    quint64 generation = 0;
    QString path;
    void    finish ( QImage image = {}, const QString& error = {} );
    bool    listen ( const QString& requestPath );
};
