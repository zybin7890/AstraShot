// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "platform_snap.h"
#include "profile.h"
#include "studio.h"

#include <cstdio>
#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QSettings>
#include <QTextStream>
#include <QTimer>
#include <QTranslator>

namespace
{
#ifdef Q_OS_WIN
QString ipcServerName ()
{
    const auto dirHash = QCryptographicHash::hash (
        QCoreApplication::applicationDirPath ().toLower ().toUtf8 (),
        QCryptographicHash::Sha256
    )
                             .toHex ()
                             .left ( 12 );
    return "AstraShot-v2-" + QString::fromLatin1 ( dirHash );
}
#endif
} // namespace

int main ( int argc, char** argv )
{
#ifdef Q_OS_LINUX
    if ( argc == 2 && ( qstrcmp ( argv[ 1 ], "--version" ) == 0 || qstrcmp ( argv[ 1 ], "-v" ) == 0 ) )
    {
        std::puts ( "AstraShot " ASTRASHOT_VERSION );
        return 0;
    }
#endif
    QApplication app ( argc, argv );
    app.setApplicationName ( "AstraShot" );
    app.setOrganizationName ( "Astra" );
    app.setDesktopFileName ( "astrashot" );
    app.setApplicationVersion ( ASTRASHOT_VERSION );
#ifdef Q_OS_WIN
    const auto  root = QCoreApplication::applicationDirPath ();
    QTranslator zh;
    if ( zh.load ( "qtbase_zh_CN", root + "/translations" ) )
        app.installTranslator ( &zh );
    if ( QFileInfo ( root + "/portable.flag" ).isFile () )
    {
        const auto data = root + "/Data";
        QSettings::setDefaultFormat ( QSettings::IniFormat );
        QSettings::setPath ( QSettings::IniFormat, QSettings::UserScope, data );
        QSettings::setPath ( QSettings::IniFormat, QSettings::SystemScope, data );
        app.setProperty ( "storageRoot", data );
        QSettings prefs;
        if ( !QDir ().mkpath ( data ) || !prefs.isWritable () )
        {
            QMessageBox::warning ( nullptr, "AstraShot", "无法写入 Data。请将整个便携文件夹移到可写位置再打开。" );
            return 2;
        }
        // v2 defaults to PixPin-style silent tray residency.
        if ( !prefs.contains ( "resident" ) )
            prefs.setValue ( "resident", true );
    }
#endif
    QCommandLineParser parser;
    parser.setApplicationDescription ( "AstraShot  截图、标注与贴图" );
    parser.addHelpOption ();
    parser.addVersionOption ();
    parser.addOptions (
        { { { "c", "capture" }, "开始截图" },
            { { "p", "pin" }, "贴出剪贴板内容" },
            { { "s", "stitch" }, "框选长截图区域" },
            { "history", "打开截图历史" },
            { "record", "框选区域并开始录屏" },
            { "settings", "打开设置" },
            { "tray", "启动到托盘" } }
    );
    parser.addOption ( { "import-pixpin", "导入本地 PixPin 配置并退出", "json" } );
    parser.addPositionalArgument ( "image", "打开本地图片", "[image]" );
    parser.process ( app );
    if ( parser.isSet ( "import-pixpin" ) )
    {
        QString error;
        if ( !PixProfile::importFile ( parser.value ( "import-pixpin" ), error ) )
        {
            QTextStream ( stderr ) << error << Qt::endl;
            return 2;
        }
        QTextStream ( stdout ) << "Imported " << PixProfile::values ().size () << " fields: " << PixProfile::filePath ()
                               << Qt::endl;
        return 0;
    }

    PixProfile::load ();

    const bool explicitCommand = !parser.optionNames ().isEmpty () || !parser.positionalArguments ().isEmpty ();
    QString    command         = explicitCommand ? QString () : QStringLiteral ( "tray" );
    for ( const auto& name : parser.optionNames () )
        command = name;
    if ( parser.isSet ( "capture" ) )
        command = "capture";
    if ( parser.isSet ( "pin" ) )
        command = "pin";
    if ( parser.isSet ( "stitch" ) )
        command = "stitch";
    const auto files = parser.positionalArguments ();
    if ( !files.isEmpty () )
        command = QFileInfo ( files.first () ).absoluteFilePath ();

#ifdef Q_OS_WIN
    const QString serverName = ipcServerName ();
    {
        QLocalSocket probe;
        probe.connectToServer ( serverName );
        if ( probe.waitForConnected ( 180 ) )
        {
            // Re-launching with no arguments activates the existing instance's tray click action.
            const QString forwarded = explicitCommand ? command : QStringLiteral ( "activate" );
            probe.write ( forwarded.toUtf8 () );
            probe.flush ();
            probe.waitForBytesWritten ( 300 );
            return 0;
        }
    }
#else
    const auto name = QStringLiteral ( "org.astra.AstraShot" );
    auto       bus  = QDBusConnection::sessionBus ();
    if ( bus.isConnected () && !bus.registerService ( name ) )
    {
        auto call = QDBusMessage::createMethodCall ( name, "/AstraShot", name, "invoke" );
        call << ( explicitCommand ? command : QStringLiteral ( "activate" ) );
        if ( bus.call ( call, QDBus::Block, 3000 ).type () == QDBusMessage::ReplyMessage )
            return 0;
    }
#endif

    theme ();
    app.setWindowIcon ( glyph ( Logo ) );
    app.setQuitOnLastWindowClosed ( false );
    Studio studio;
    studio.startPinSession ();

#ifdef Q_OS_WIN
    QLocalServer ipc;
    QLocalServer::removeServer ( serverName );
    if ( ipc.listen ( serverName ) )
    {
        QObject::connect (
            &ipc,
            &QLocalServer::newConnection,
            &studio,
            [ & ]
            {
                while ( auto* client = ipc.nextPendingConnection () )
                {
                    QObject::connect (
                        client,
                        &QLocalSocket::readyRead,
                        &studio,
                        [ client, &studio ]
                        {
                            const QString cmd = QString::fromUtf8 ( client->readAll () ).trimmed ();
                            if ( !cmd.isEmpty () )
                                studio.invoke ( cmd );
                            client->deleteLater ();
                        }
                    );
                    QObject::connect ( client, &QLocalSocket::disconnected, client, &QObject::deleteLater );
                }
            }
        );
    }
#else
    if ( bus.isConnected () )
        bus.registerObject ( "/AstraShot", &studio, QDBusConnection::ExportAllSlots );
#endif

    // Warm up COM UIAutomation asynchronously so the first Ctrl+1 snaps instantly.
    PlatformSnapSnapshot::warmUp ();

    QTimer::singleShot (
        0,
        &studio,
        [ & ]
        {
            studio.invoke ( command );
        }
    );
    return app.exec ();
}
