// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "profile.h"

#include "imaging.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QMimeData>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>

namespace PixProfile
{
namespace
{
QJsonObject data;

QJsonValue unpack ( const QJsonObject& raw, const QString& key )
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
    number ( "Appearance.ThemeMode", 0, 2 );
    number ( "Screenshot.roundRectRatio", 0, 100 );
    number ( "PixMovie.playback.audio.microphone.gain", 0, 100 );
    number ( "PixMovie.playback.audio.system.gain", 0, 100 );
    number ( "PixMovie.playback.encodeFormat", 0, 3 );
    number ( "Screenshot.Screenshot mode", 0, 2 );
    number ( "Screenshot.Dynamic Screenshot.PixMovie.record.recordToolbarDisplayType", 0, 2 );
    number ( "MarkBar.Geometry.PathMode", 2, 3 );
    number ( "MarkBar.Geometry.RectRoundRadius", 0, 200 );
    number ( "MarkBar.Text.Size", 4, 300 );
    number ( "MarkBar.Mosaic.MosaicStrength", 1, 160 );
    number ( "Mark.MaxPenWidth", 10, 200 );
    const auto rate = unpack ( source, "PixMovie.record.fps" ).toInt ();
    if ( QList<int>{ 5, 16, 20, 24, 30, 60 }.contains ( rate ) )
        result.insert ( "PixMovie.record.fps", rate );

    for (
        const auto& [ key, expected ] : QList<QPair<QString, int>>{
            { "System.Taskbar Tray.SingleClickAction", 4 },
            { "System.Text Recognition.PunctuationProcessing", 1 },
            { "System.Text Recognition.CopyTextConfirmation", 4 },
            { "Pin.ActionOnReplace", 2 },
            { "ScreenShot.ActBarFlag.Translate", 532 },
            { "Mark.ActBarFlag.HighLight", 66058 },
            { "PixMovie.playback.keyboard.showKeyType", 15 },
            { "System.Clipboard.CopyImageFileFormat", 0 },
            { "Pin.ConfirmationFlags", 10 },
            { "Save.AfterSaveActions", 1 }
        }
    )
    {
        const int v = unpack ( source, key ).toInt ( -1 );
        if ( v == expected )
            result.insert ( key, expected );
    }

    // Also allow v2 UI-edited values for known enums/bitmasks outside the strict PixPin import snapshot.
    for (
        const auto& key : QStringList{
            "System.Taskbar Tray.SingleClickAction",
            "System.Text Recognition.PunctuationProcessing",
            "System.Text Recognition.CopyTextConfirmation",
            "Pin.ActionOnReplace",
            "Pin.ConfirmationFlags",
            "PixMovie.playback.keyboard.showKeyType",
            "System.Clipboard.CopyImageFileFormat",
            "Save.AfterSaveActions"
        }
    )
    {
        if ( !result.contains ( key ) && unpack ( source, key ).isDouble () )
        {
            const int v = unpack ( source, key ).toInt ( -1 );
            if ( v >= 0 && v <= 15 )
                result.insert ( key, v );
        }
    }

    for ( const QString kind : { "Arrow", "Geometry", "BrokenLine", "Mosaic", "Serial", "Pencil" } )
        number ( "MarkBar." + kind + ".PenWidth", 1, 150 );

    for (
        const QString key :
        { "Screenshot.SaveAndCopy",
            "PixMovie.encode.exitRecordAfterEncode",
            "PixMovie.playback.progress.enable",
            "PixMovie.playback.audio.microphone.muted",
            "PixMovie.playback.audio.system.muted",
            "PixMovie.record.dontShowRecordingWarning",
            "EnableHardwareAcceleration",
            "System.Translate.FallbackLanguage",
            "Save.QuickRecording.enable",
            "Pin.textSelectableInRoiMode",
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
    color = unpack ( source, "PixMovie.playback.keyboard.fontColor" ).toString ();
    if ( QRegularExpression ( "^[0-9a-fA-F]{8}$" ).match ( color ).hasMatch () )
        result.insert ( "PixMovie.playback.keyboard.fontColor", color );

    auto font = unpack ( source, "Appearance.ThemeFont#s.win" ).toString ();
    if ( !font.isEmpty () && font.size () <= 64 )
        result.insert ( "Appearance.ThemeFont#s.win", font );

    for (
        const QString action :
        { "Custom screenshot",
            "Screenshot and copy",
            "Pin",
            "Restore last closed",
            "Close all pin window",
            "Pin selected file",
            "Switch pin group" }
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

    const auto pause = unpack ( source, "Shortcuts/Actions.disableOnGameFullScreen" );
    if ( pause.isBool () )
        result.insert ( "Shortcuts/Actions.disableOnGameFullScreen", pause );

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

ProfileNotifier* notifier ()
{
    static ProfileNotifier instance;
    return &instance;
}

QString translationKey ()
{
    return data.value ( "BIShortcut.pixpin.67#s.win" ).toString ().toUpper ();
}

bool clearedShortcut ( const QString& action )
{
    if ( action.startsWith ( "BIShortcut." ) )
    {
        const auto v = data.value ( action );
        return v.isString () && v.toString ().isEmpty ();
    }
    const auto entry = unpack ( data, "Action." + action + "#s.win" ).toObject ().value ( "shortCut" );
    return entry.isString () && entry.toString ().isEmpty ();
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

QJsonValue value ( const QString& key, const QJsonValue& fallback )
{
    if ( !data.contains ( key ) )
        return fallback;
    return unpack ( data, key );
}

void setValue ( const QString& key, const QJsonValue& val, bool persist )
{
    if ( data.value ( key ) == val )
        return;
    data.insert ( key, val );
    if ( persist )
        save ( nullptr );
    emit notifier () -> changed ( key );
}

bool save ( QString* error )
{
    const auto path = filePath ();
    if ( !QDir ().mkpath ( QFileInfo ( path ).absolutePath () ) )
    {
        if ( error )
            *error = "无法创建配置目录。";
        return false;
    }
    QSaveFile  out ( path );
    const auto bytes = QJsonDocument ( data ).toJson ( QJsonDocument::Indented );
    if ( !out.open ( QIODevice::WriteOnly ) || out.write ( bytes ) != bytes.size () || !out.commit () )
    {
        if ( error )
            *error = out.errorString ();
        return false;
    }
    return true;
}

void resetToDefaults ()
{
    data = QJsonObject{
        { "Appearance.ThemeMode", 1 },
        { "Appearance.Screenshot.SelectionBorderWidth", 2 },
        { "Screenshot.MagnifierPower", 10 },
        { "Save.SaveQuality", 95 },
        { "Save.AfterSaveActions", 1 },
        { "System.Clipboard.CopyImageFileFormat", 0 },
        { "System.Taskbar Tray.SingleClickAction", 4 },
        { "Shortcuts/Actions.disableOnGameFullScreen", true },
        { "MarkBar.Geometry.PenWidth", 3 },
        { "MarkBar.Arrow.PenWidth", 3 },
        { "MarkBar.BrokenLine.PenWidth", 3 },
        { "MarkBar.Pencil.PenWidth", 3 },
        { "MarkBar.Serial.PenWidth", 6 },
        { "MarkBar.Mosaic.PenWidth", 20 },
        { "MarkBar.Mosaic.MosaicStrength", 15 },
        { "MarkBar.Text.Size", 16.0 },
    };
    save ( nullptr );
    emit notifier () -> reloaded ();
}

void load ()
{
    QFile in ( filePath () );
    data = {};
    if ( in.open ( QIODevice::ReadOnly ) && in.size () <= 1024 * 1024 )
        data = extract ( QJsonDocument::fromJson ( in.readAll () ).object () );
    emit notifier () -> reloaded ();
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
    auto      bytes = QJsonDocument ( clean ).toJson ( QJsonDocument::Indented );
    if ( !out.open ( QIODevice::WriteOnly ) || out.write ( bytes ) != bytes.size () || !out.commit () )
    {
        error = out.errorString ();
        return false;
    }
    data = clean;
    emit notifier () -> reloaded ();
    return true;
}

bool exportFile ( const QString& file, QString& error )
{
    QSaveFile  out ( file );
    const auto bytes = QJsonDocument ( data ).toJson ( QJsonDocument::Indented );
    if ( !out.open ( QIODevice::WriteOnly ) || out.write ( bytes ) != bytes.size () || !out.commit () )
    {
        error = out.errorString ();
        return false;
    }
    return true;
}

bool copyAfterSave ()
{
    return data.value ( "Save.AfterSaveActions" ).toInt () == 1;
}

void copyImage ( const QImage& image, QString path )
{
    if ( image.isNull () )
        return;
    auto* payload = new QMimeData;
    payload->setImageData ( image );
    if ( path.isEmpty () && data.value ( "System.Clipboard.CopyImageFileFormat" ).toInt ( -1 ) == 0 )
    {
        QDir dir ( QDir::temp ().filePath ( "AstraShot-Clipboard" ) );
        if ( dir.mkpath ( "." ) )
        {
            const auto now = QDateTime::currentDateTime ();
            for ( const auto& file : dir.entryInfoList ( { "AstraShot-*.png" }, QDir::Files | QDir::NoSymLinks ) )
                if ( file.lastModified () < now.addDays ( -1 ) && !QUuid ( file.baseName ().mid ( 10 ) ).isNull () )
                    QFile::remove ( file.filePath () );
            const auto name =
                dir.filePath ( "AstraShot-" + QUuid::createUuid ().toString ( QUuid::WithoutBraces ) + ".png" );
            QString error;
            if ( writePicture ( image, name, error ) )
                path = name;
        }
    }
    if ( !path.isEmpty () )
        payload->setUrls ( { QUrl::fromLocalFile ( path ) } );
    QGuiApplication::clipboard ()->setMimeData ( payload );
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
