#pragma once
#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusObjectPath>
#include <QTimer>
#include <QVariantMap>

class QWidget;
using ShortcutList = QList<QPair<QString, QVariantMap>>;

class GlobalKeys final
    : public QObject
    , protected QDBusContext
{
    Q_OBJECT
public:
    explicit GlobalKeys ( QObject* parent );
    ~GlobalKeys () override;
    void restore ();
    void settings ( QWidget* parent );
signals:
    void activated ( QString command );
    void changed ();
private slots:
    void response ( uint result, const QVariantMap& data );
    void trigger (
        const QDBusObjectPath& handle,
        const QString&         name,
        qulonglong             timestamp,
        const QVariantMap&     options
    );
    void shortcutsChanged ( const QDBusObjectPath& handle, const ShortcutList& shortcuts );
    void sessionClosed ( const QVariantMap& details );

private:
    QDBusConnection        bus = QDBusConnection::sessionBus ();
    QTimer                 timeout;
    QString                request, session, stage, note;
    QMap<QString, QString> keys;
    bool                   restoring = false;
    void                   begin ( bool restore );
    void                   send ( const QString& method );
    bool                   subscribe ( const QString& path );
    void                   close ();
    void                   fail ( QString message );
    void                   update ( const ShortcutList& shortcuts );
};
