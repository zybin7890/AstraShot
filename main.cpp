#include "profile.h"
#include "studio.h"

#include <cstdio>
#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QSettings>
#include <QTextStream>
#include <QTimer>
#include <QTranslator>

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
        if ( !prefs.contains ( "resident" ) )
            prefs.setValue ( "resident", false );
    }
#endif
    QCommandLineParser parser;
    parser.setApplicationDescription ( "AstraShot  截图、标注与贴图" );
    parser.addHelpOption ();
    parser.addVersionOption ();
    parser.addOptions (
        { { { "c", "capture" }, "开始截图" },
            { { "p", "pin" }, "贴出剪贴板内容" },
            { { "s", "stitch" }, "拼接长截图" },
            { "history", "打开截图历史" },
            { "record", "打开短录屏" },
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
    QString command = "history";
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
#ifdef Q_OS_LINUX
    const auto name = QStringLiteral ( "org.astra.AstraShot" );
    auto       bus  = QDBusConnection::sessionBus ();
    if ( bus.isConnected () && !bus.registerService ( name ) )
    {
        auto call = QDBusMessage::createMethodCall ( name, "/AstraShot", name, "invoke" );
        call << command;
        if ( bus.call ( call, QDBus::Block, 3000 ).type () == QDBusMessage::ReplyMessage )
            return 0;
    }
#endif
    theme ();
    app.setWindowIcon ( glyph ( Logo ) );
    app.setQuitOnLastWindowClosed ( false );
    Studio studio;
#ifdef Q_OS_LINUX
    if ( bus.isConnected () )
        bus.registerObject ( "/AstraShot", &studio, QDBusConnection::ExportAllSlots );
#endif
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
