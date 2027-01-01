#pragma once
#include <QObject>
#include <QTimer>
#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#include <QMap>
#include <QStringList>
#else
#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusObjectPath>
#include <QVariantMap>

using ShortcutList = QList<QPair<QString, QVariantMap>>;
#endif

class QWidget;

class GlobalKeys final
    : public QObject
#ifdef Q_OS_WIN
    , private QAbstractNativeEventFilter
#else
    , protected QDBusContext
#endif
{
    Q_OBJECT
public:
    explicit GlobalKeys ( QObject* parent );
    ~GlobalKeys () override;
    void restore ();
#ifdef Q_OS_WIN
    void settings ( QWidget* parent );
    static bool showOnTray ( const QString& id, bool fallback );
    bool        othersDisabled () const
    {
        return userPaused;
    }
    void    setOthersDisabled ( bool disabled );
    QString registrationIssue () const
    {
        return note;
    }
#else
    QWidget* settingsPanel ();
    QString  trayText ( const QString& id ) const;
    void     disconnectSession ();
#endif
signals:
    void activated ( QString command );
    void changed ();
#ifdef Q_OS_WIN
private:
    struct Binding
    {
        QString id, text;
    };
    QMap<int, QString> active;
    QMap<int, Binding> pending;
    QStringList        errors;
    QTimer             retry;
    QTimer             gameWatch;
    QString            note;
    bool               editing    = false;
    bool               gamePaused = false;
    bool               userPaused = false;
    bool               nativeEventFilter ( const QByteArray& type, void* message, qintptr* result ) override;
    void               release ();
    QString            registerKeys ( const QMap<QString, QString>& shortcuts );
    QString            tryPending ();
#else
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
#endif
};
