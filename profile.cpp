#include "profile.h"

#include "imaging.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace PixProfile
{
namespace
{
QJsonObject data;
QJsonValue  unpack ( const QJsonObject& raw, const QString& key )
{
    auto entry = raw.value ( key );
    return entry.isObject () ? entry.toObject ().value ( "v" ) : entry;
}
QJsonObject extract ( const QJsonObject& source )
{
    QJsonObject result;
    const auto  number = [ & ] ( const QString& key, double min, double max )
    {
        auto v = unpack ( source, key );
        if ( v.isDouble () && v.toDouble () >= min && v.toDouble () <= max )
            result.insert ( key, v );
    };
    number ( "Appearance.Screenshot.SelectionBorderWidth", 1, 12 );
    number ( "Screenshot.MagnifierPower", 2, 32 );
    number ( "Save.SaveQuality", 1, 100 );
    number ( "MarkBar.Geometry.RectRoundRadius", 0, 200 );
    number ( "MarkBar.Text.Size", 4, 300 );
    number ( "MarkBar.Mosaic.MosaicStrength", 1, 160 );
    for ( const QString kind : { "Arrow", "Geometry", "BrokenLine", "Mosaic", "Serial", "Pencil" } )
        number ( "MarkBar." + kind + ".PenWidth", 1, 150 );
    for (
        const QString key :
        { "Screenshot.SaveAndCopy",
            "Screenshot.enableRoundRect",
            "MarkBar.Geometry.Filling",
            "MarkBar.Text.Outline",
            "MarkBar.Text.Background",
            "Save.AutoSave.enable",
            "Save.AutoSave.autoCleanupEnabled",
            "Mark.rememberLastToolInPin",
            "Mark.rememberLastToolInScreenShot",
            "Screenshot.ConfirmOnCloseByKey",
            "Screenshot.Long Screenshot.AutoCrop" }
    )
    {
        auto v = unpack ( source, key );
        if ( v.isBool () )
            result.insert ( key, v );
    }
    auto flags = unpack ( source, "Save.AutoSave.saveTypes" );
    if ( flags.toInt ( -1 ) == 127 || flags.toInt ( -1 ) == 0 )
        result.insert ( "Save.AutoSave.saveTypes", flags );
    else
        result.remove ( "Save.AutoSave.enable" );
    auto color = unpack ( source, "MarkBar.Common.Color" ).toString ();
    if ( QRegularExpression ( "^[0-9a-fA-F]{8}$" ).match ( color ).hasMatch () )
        result.insert ( "MarkBar.Common.Color", color );
    auto font = unpack ( source, "Appearance.ThemeFont#s.win" ).toString ();
    if ( font == "微软雅黑" || font == "Microsoft YaHei" || font == "Microsoft YaHei UI" )
        result.insert ( "Appearance.ThemeFont#s.win", font );
    for (
        const QString action :
        { "Custom screenshot", "Screenshot and copy", "Pin", "Restore last closed", "Close all pin window" }
    )
    {
        const auto  key = "Action." + action + "#s.win";
        auto        raw = unpack ( source, key ).toObject ();
        QJsonObject clean;
        if ( raw.value ( "showOnTray" ).isBool () )
            clean.insert ( "showOnTray", raw.value ( "showOnTray" ) );
        if ( raw.value ( "shortCut" ).isString () && raw.value ( "shortCut" ).toString ().isEmpty () )
            clean.insert ( "shortCut", "" );
        if ( !clean.isEmpty () )
            result.insert ( key, QJsonObject{ { "v", clean } } );
    }
    // Retain only single, printable keys. Unmapped IDs remain inert.
    for ( const QString id : { "Text.1", "pixpin.1", "pixpin.12", "pixpin.13", "pixpin.14", "pixpin.15", "pixpin.67" } )
    {
        auto key = "BIShortcut." + id + "#s.win";
        auto v   = unpack ( source, key );
        if ( v.isString () && QRegularExpression ( "^[a-zA-Z0-9]?$" ).match ( v.toString () ).hasMatch () )
            result.insert ( key, v );
    }
    return result;
}
} // namespace
QString translationKey ()
{
    return data.value ( "BIShortcut.pixpin.67#s.win" ).toString ().toUpper ();
}
QString filePath ()
{
    auto root = qApp->property ( "storageRoot" ).toString ();
#ifdef Q_OS_WIN
    if ( root.isEmpty () )
        root = QCoreApplication::applicationDirPath ();
#else
    if ( root.isEmpty () )
        root = QStandardPaths::writableLocation ( QStandardPaths::AppConfigLocation );
#endif
    return QDir ( root ).filePath ( "AstraShot.pixpin.json" );
}
const QJsonObject& values ()
{
    return data;
}
void load ()
{
    QFile in ( filePath () );
    data = {};
    if ( in.open ( QIODevice::ReadOnly ) && in.size () <= 1024 * 1024 )
        data = extract ( QJsonDocument::fromJson ( in.readAll () ).object () );
}
bool importFile ( const QString& file, QString& error )
{
    QFile in ( file );
    if ( !in.open ( QIODevice::ReadOnly ) )
    {
        error = in.errorString ();
        return false;
    }
    if ( in.size () > 1024 * 1024 )
    {
        error = "配置文件过大。";
        return false;
    }
    const auto clean = extract ( QJsonDocument::fromJson ( in.readAll () ).object () );
    in.close ();
    if ( clean.isEmpty () )
    {
        error = "未找到可导入的 PixPin 设置。";
        return false;
    }
    auto path = filePath ();
    if ( !QDir ().mkpath ( QFileInfo ( path ).absolutePath () ) )
    {
        error = "无法创建配置目录。";
        return false;
    }
    if ( QFileInfo::exists ( path ) )
    {
        auto backup = path + "." + QDateTime::currentDateTime ().toString ( "yyyyMMddHHmmsszzz" ) + ".bak";
        if ( !QFile::copy ( path, backup ) )
        {
            error = "无法备份上一次配置。";
            return false;
        }
    }
    QSaveFile out ( path );
    auto      bytes = QJsonDocument ( clean ).toJson ();
    if ( !out.open ( QIODevice::WriteOnly ) || out.write ( bytes ) != bytes.size () || !out.commit () )
    {
        error = out.errorString ();
        return false;
    }
    data = clean;
    return true;
}
bool copyAfterSave ()
{
    return data.value ( "Screenshot.SaveAndCopy" ).toBool ();
}
bool autoSave ( const QImage& image, QString& error )
{
    if ( !data.value ( "Save.AutoSave.enable" ).toBool () || data.value ( "Save.AutoSave.saveTypes" ).toInt () != 127 )
        return true;
    QString root = qApp->property ( "storageRoot" ).toString ();
    if ( root.isEmpty () )
        root = QStandardPaths::writableLocation ( QStandardPaths::PicturesLocation );
    if ( root.isEmpty () )
    {
        error = "找不到图片目录。";
        return false;
    }
    QDir dir ( root + "/AstraShot/AutoSave" );
    if ( !dir.mkpath ( "." ) )
    {
        error = "无法创建自动保存目录。";
        return false;
    }
    const auto now  = QDateTime::currentDateTime ();
    auto       file = "AstraShot-Auto-" + now.toString ( "yyyyMMdd-HHmmss-zzz-" )
                    + QUuid::createUuid ().toString ( QUuid::Id128 ) + ".png";
    if ( !writePicture ( image, dir.filePath ( file ), error ) )
        return false;
    if ( data.value ( "Save.AutoSave.autoCleanupEnabled" ).toBool () )
    {
        static const QRegularExpression owned ( "^AstraShot-Auto-[0-9]{8}-[0-9]{6}-[0-9]{3}-[0-9a-f]{32}\\.png$" );
        const auto files = dir.entryInfoList ( { "AstraShot-Auto-*.png" }, QDir::Files | QDir::NoSymLinks );
        for ( const auto& f : files )
            if ( owned.match ( f.fileName () ).hasMatch () && f.lastModified () < now.addDays ( -7 ) )
                QFile::remove ( f.filePath () );
    }
    return true;
}
} // namespace PixProfile
