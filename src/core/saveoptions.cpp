// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "saveoptions.h"

#include "avifsave.h"
#include "imaging.h"
#include "profile.h"
#include "quickfile.h"
#include "theme.h"
#include "ui.h"

#include <utility>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QImageWriter>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#else
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#endif

namespace SaveOptions
{
namespace
{
const QString initialName = "AstraShot_$yyyy-MM-dd_HH-mm-ss$.png";

struct Format
{
    QString     title;
    QStringList suffixes;
    QString     filter () const
    {
        return title + " (*." + suffixes.join ( " *." ) + ")";
    }
};

const QList<Format>& standardFormats ()
{
    static const auto result = []
    {
        const auto    supported = QImageWriter::supportedImageFormats ();
        QList<Format> list;
        for (
            auto f : QList<Format>{
                { "PNG", { "png" } },
                { "JPEG", { "jpg", "jpeg" } },
                { "WebP", { "webp" } },
                { "TIFF", { "tif", "tiff" } },
                { "BMP", { "bmp" } }
            }
        )
        {
            f.suffixes.removeIf (
                [ & ] ( const QString& suffix )
                {
                    return !supported.contains ( suffix.toLatin1 () );
                }
            );
            if ( !f.suffixes.isEmpty () )
                list << f;
        }
        return list;
    }();
    return result;
}

QList<Format> formats ()
{
    auto available = standardFormats ();
    if ( canSaveAvif () )
        available << Format{ "AVIF", { "avif" } };
    return available;
}

int formatOf ( const QString& file )
{
    const auto  ext    = QFileInfo ( file ).suffix ().toLower ();
    const auto& native = standardFormats ();
    if ( ext == "avif" )
        return canSaveAvif () ? int ( native.size () ) : -1;
    for ( int i = 0; i < native.size (); ++i )
        if ( native[ i ].suffixes.contains ( ext ) )
            return i;
    return -1;
}

QString withSuffix ( const QString& file, const QString& suffix )
{
    const auto old = QFileInfo ( file ).suffix ();
    return ( old.isEmpty () ? file : file.chopped ( old.size () + 1 ) ) + "." + suffix;
}

const QRegularExpression illegal ( R"([\\:*?"<>|\x00-\x1f])" );

QString variable ( const QString& key, const Context& ctx )
{
    if ( key == "title" )
        return ctx.title.isEmpty () ? "AstraShot" : ctx.title;
    if ( key == "process" )
        return ctx.process.isEmpty () ? "AstraShot" : ctx.process;
    if ( key == "width" )
        return QString::number ( qMax ( 0, ctx.size.width () ) );
    if ( key == "height" )
        return QString::number ( qMax ( 0, ctx.size.height () ) );
    if ( key == "timestampS" )
        return QString::number ( ctx.now.toSecsSinceEpoch () );
    if ( key == "timestampMS" )
        return QString::number ( ctx.now.toMSecsSinceEpoch () );
    if ( key == "os" )
        return QSysInfo::kernelType () == "winnt" ? "windows" : QSysInfo::kernelType ();
    if ( key == "COMPUTERNAME" )
        return QSysInfo::machineHostName ();
    if ( key == "USERNAME" )
        return qEnvironmentVariable ( "USERNAME", qEnvironmentVariable ( "USER" ) );
    if ( key == "uuid" )
        return QUuid::createUuid ().toString ( QUuid::WithoutBraces );
    if ( key == "uuidv7" )
    {
#if QT_VERSION >= QT_VERSION_CHECK( 6, 9, 0 )
        return QUuid::createUuidV7 ().toString ( QUuid::WithoutBraces );
#else
        auto bytes = QUuid::createUuid ().toRfc4122 ();
        auto ms    = ctx.now.toMSecsSinceEpoch ();
        for ( int i = 5; i >= 0; --i, ms >>= 8 )
            bytes[ i ] = char ( ms & 0xff );
        bytes[ 6 ] = char ( 0x70 | ( bytes[ 6 ] & 15 ) );
        return QUuid::fromRfc4122 ( bytes ).toString ( QUuid::WithoutBraces );
#endif
    }
    return {};
}

QString choosePath ( QWidget* parent, const QString& dir, const QString& name, const QString& fixedSuffix )
{
    if ( !fixedSuffix.isEmpty () )
    {
        QFileDialog dialog ( parent, "保存完整动图", QDir ( dir ).filePath ( name ), "动图 (*." + fixedSuffix + ")" );
        dialog.setAcceptMode ( QFileDialog::AcceptSave );
        dialog.setDefaultSuffix ( fixedSuffix );
        return dialog.exec () == QDialog::Accepted ? dialog.selectedFiles ().value ( 0 ) : QString ();
    }
    QFileDialog dialog ( parent, "保存图片", dir );
    dialog.setAcceptMode ( QFileDialog::AcceptSave );
    dialog.setFileMode ( QFileDialog::AnyFile );
    const auto  available = formats ();
    QStringList filters;
    for ( const auto& f : available )
        filters << f.filter ();
    dialog.setNameFilters ( filters );
    dialog.selectNameFilter ( filters.value ( formatOf ( name ), filters.first () ) );
    dialog.selectFile ( name );
    QObject::connect (
        &dialog,
        &QFileDialog::filterSelected,
        &dialog,
        [ & ] ( const QString& filter )
        {
            const int i = filters.indexOf ( filter );
            if ( i < 0 )
                return;
            const auto path   = dialog.selectedFiles ().value ( 0 );
            const auto suffix = available[ i ].suffixes.first ();
            if ( formatOf ( path ) >= 0 && formatOf ( path ) != i )
                dialog.selectFile ( withSuffix ( path, suffix ) );
        }
    );
    if ( dialog.exec () != QDialog::Accepted )
        return {};
    auto path = dialog.selectedFiles ().value ( 0 );
    if ( !path.isEmpty () && QFileInfo ( path ).suffix ().isEmpty () )
    {
        // Qt's defaultSuffix can stay at the old filter after a format switch.
        const auto index  = filters.indexOf ( dialog.selectedNameFilter () );
        const auto suffix = index < 0 || index == formatOf ( name ) ? QFileInfo ( name ).suffix ()
                                                                    : available[ index ].suffixes.first ();
        path += "." + suffix;
        if ( QFileInfo::exists ( path )
             && QMessageBox::question (
                    parent,
                    "文件已存在",
                    "是否替换 " + QDir::toNativeSeparators ( path ) + "？",
                    QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::No
                ) != QMessageBox::Yes )
            return {};
    }
    return path;
}

} // namespace
void revealFile ( const QString& path )
{
    const auto folder = QUrl::fromLocalFile ( QFileInfo ( path ).absolutePath () );
#ifdef Q_OS_WIN
    auto id = ILCreateFromPathW ( QDir::toNativeSeparators ( path ).toStdWString ().c_str () );
    if ( id )
    {
        const auto status = SHOpenFolderAndSelectItems ( id, 0, nullptr, 0 );
        ILFree ( id );
        if ( SUCCEEDED ( status ) )
            return;
    }
    QDesktopServices::openUrl ( folder );
#else
    auto call = QDBusMessage::createMethodCall (
        "org.freedesktop.FileManager1",
        "/org/freedesktop/FileManager1",
        "org.freedesktop.FileManager1",
        "ShowItems"
    );
    call << QStringList{ QUrl::fromLocalFile ( path ).toString ( QUrl::FullyEncoded ) } << QString ();
    auto reply = new QDBusPendingCallWatcher ( QDBusConnection::sessionBus ().asyncCall ( call ), qApp );
    QObject::connect (
        reply,
        &QDBusPendingCallWatcher::finished,
        reply,
        [ reply, folder ]
        {
            if ( reply->isError () )
                QDesktopServices::openUrl ( folder );
            reply->deleteLater ();
        }
    );
#endif
}

namespace
{
void notifySaved ( QScreen* screen, const QString& path, bool animated, Locator locate )
{
    static QPointer<QWidget> previous;
    if ( previous )
        previous->close ();
    if ( !screen )
        return;
    const auto area   = screen->availableGeometry ();
    auto       notice = new QWidget (
        nullptr,
        Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus
    );
    previous = notice;
    notice->setObjectName ( "quickSaveNotice" );
    notice->setAttribute ( Qt::WA_TranslucentBackground );
    notice->setAttribute ( Qt::WA_ShowWithoutActivating );
    notice->setAttribute ( Qt::WA_DeleteOnClose );
    notice->setAttribute ( Qt::WA_QuitOnClose, false );
    auto outer = new QHBoxLayout ( notice );
    outer->setContentsMargins ( 16, 12, 16, 20 );
    auto card = strip ( notice );
    outer->addWidget ( card );
    auto row = new QHBoxLayout ( card );
    row->setContentsMargins ( 8, 8, 8, 8 );
    row->setSpacing ( 0 );
    auto find = new QPushButton;
    find->setObjectName ( "showSavedFile" );
    find->setAccessibleName ( "定位文件" );
    find->setFlat ( true );
    find->setStyleSheet ( QString (
        "QPushButton#showSavedFile{border:0;background:transparent;padding:0;border-radius:6px;}"
        "QPushButton#showSavedFile:hover{background:%1;}"
    )
            .arg ( Theme::tokens ().hoverBg.name () ) );
    find->setFixedSize ( qBound ( 210, area.width () - 100, 320 ), 52 );
    auto content = new QHBoxLayout ( find );
    content->setContentsMargins ( 8, 0, 8, 0 );
    auto lines = new QVBoxLayout;
    lines->setSpacing ( 0 );
    lines->addWidget ( label ( animated ? "已保存动图" : "已保存截图" ) );
    auto file = label ( "", "muted" );
    file->setText (
        file->fontMetrics ().elidedText ( QFileInfo ( path ).fileName (), Qt::ElideMiddle, find->width () - 124 )
    );
    lines->addWidget ( file );
    content->addLayout ( lines, 1 );
    content->addWidget ( label ( "定位文件", "badge" ) );
    for ( auto text : find->findChildren<QLabel*> () )
        text->setAttribute ( Qt::WA_TransparentForMouseEvents );
    row->addWidget ( find );
    row->addWidget ( actionButton (
        Close,
        "关闭",
        [ notice ]
        {
            notice->close ();
        }
    ) );
    QObject::connect (
        find,
        &QPushButton::clicked,
        notice,
        [ notice, locate, path ]
        {
            notice->close ();
            locate ( path );
        }
    );
    notice->adjustSize ();
    notice->move ( area.bottomRight () - QPoint ( notice->width (), notice->height () ) );
    notice->show ();
    QTimer::singleShot ( 4500, notice, &QWidget::close );
}
} // namespace

QString defaultFolder ()
{
    return QStandardPaths::writableLocation ( QStandardPaths::DesktopLocation );
}

QString resolveFolder ( QString input )
{
    input       = QDir::fromNativeSeparators ( input );
    auto    key = input.section ( '/', 0, 0 );
    QString base;
    if ( key == "%MYDESKTOP%" )
        base = defaultFolder ();
    else if ( key == "%MYDOCUMENTS%" )
        base = QStandardPaths::writableLocation ( QStandardPaths::DocumentsLocation );
    else if ( key == "%USERPROFILE%" )
        base = QDir::homePath ();
    else if ( key == "%ONEDRIVE%" )
    {
        base = qEnvironmentVariable ( "OneDrive", QDir::home ().filePath ( "OneDrive" ) );
        if ( !QDir ( base ).exists () )
            return {};
    }
    else
        return QDir::isAbsolutePath ( input ) ? input : QString ();
    if ( base.isEmpty () || !QDir::isAbsolutePath ( base ) )
        return {};
    return QDir::fromNativeSeparators ( base ) + input.mid ( key.size () );
}

Rules Rules::read ()
{
    QSettings s;
    return {
        s.value ( "save/manualName", initialName ).toString (),
        s.value ( "save/quickName", initialName ).toString (),
        s.value ( "save/rememberExtension", true ).toBool (),
        s.value ( "save/notify", true ).toBool (),
        s.value ( "save/overwrite", false ).toBool ()
    };
}

void Rules::store () const
{
    QSettings s;
    s.setValue ( "save/manualName", manual );
    s.setValue ( "save/quickName", quick );
    s.setValue ( "save/rememberExtension", remember );
    s.setValue ( "save/notify", notify );
    s.setValue ( "save/overwrite", overwrite );
}

QString expand ( const QString& pattern, const Context& ctx, bool quick, QString& error )
{
    error.clear ();
    auto invalid = [ & ] ( const QString& message )
    {
        error = message;
        return QString ();
    };
    QString result;
    for ( qsizetype i = 0; i < pattern.size (); )
    {
        const auto c = pattern[ i++ ];
        if ( c != '$' && c != '%' )
        {
            result += c;
            continue;
        }
        auto end = pattern.indexOf ( c, i );
        if ( end < 0 )
            return invalid ( "请成对填写 $ 或 %。" );
        auto key = pattern.mid ( i, end - i );
        i        = end + 1;
        if ( key.isEmpty () )
            result += c;
        else if ( c == '$' )
        {
            static const QRegularExpression date ( R"(^[yMdHhmsztAaPp _.\-年月日时分秒]+$)" );
            if ( !date.match ( key ).hasMatch () )
                return invalid ( "请检查日期格式。" );
            result += ctx.now.toString ( key );
        }
        else
        {
            static const QRegularExpression modifier ( R"(^([a-zA-Z][a-zA-Z0-9]*)(!)?(?:#([1-9]\d{0,2}))?$)" );
            const auto                      parsed = modifier.match ( key );
            auto                            value  = variable ( parsed.captured ( 1 ), ctx );
            if ( value.isEmpty () )
                return invalid ( "无法识别变量 %" + key + "%" );
            if ( !parsed.captured ( 2 ).isEmpty () && value.lastIndexOf ( '.' ) > 0 )
                value.truncate ( value.lastIndexOf ( '.' ) );
            if ( const auto length = parsed.captured ( 3 ).toInt () )
            {
                const auto characters = value.toStdU32String ();
                value = QString::fromUcs4 ( characters.data (), qMin<qsizetype> ( length, characters.size () ) );
            }
            result += value.replace ( illegal, "-" ).replace ( '/', '-' );
        }
    }
    if ( result.contains ( illegal ) || ( !quick && result.contains ( '/' ) ) )
        return invalid ( "文件名中含有无效字符。" );
    static const QRegularExpression reserved (
        R"(^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$))",
        QRegularExpression::CaseInsensitiveOption
    );
    for ( const auto& part : result.split ( '/' ) )
        if ( part.isEmpty () || part.endsWith ( ' ' ) || part.endsWith ( '.' ) || reserved.match ( part ).hasMatch ()
             || part.size () > 255 )
            return invalid ( "请检查文件名或子目录。" );
    if ( QFileInfo ( result ).completeBaseName ().trimmed ().isEmpty () || formatOf ( result ) < 0 )
        return invalid ( "请填写文件名并选择支持的图片格式。" );
    return result;
}

void edit ( QWidget* parent, const QString& folder, Rules& rules )
{
    QDialog dialog ( parent );
    dialog.setWindowTitle ( "图片保存" );
    dialog.resize ( 558, 456 );
    auto layout = new QVBoxLayout ( &dialog );
    layout->setContentsMargins ( 22, 20, 22, 20 );
    layout->setSpacing ( 12 );
    layout->addWidget ( label ( "保存规则", "title" ) );
    auto ok = button (
        "确定",
        Check,
        "primary",
        [ & ]
        {
            dialog.accept ();
        }
    );
    auto editor = [ & ] ( bool quick )
    {
        auto* card = new QFrame;
        card->setObjectName ( "card" );
        auto* fields = new QVBoxLayout ( card );
        fields->setContentsMargins ( 16, 13, 16, 13 );
        fields->setSpacing ( 9 );
        const QString title = quick ? "快速保存" : "手动保存";
        fields->addWidget ( label ( title, "section" ) );
        layout->addWidget ( card );
        auto row  = new QHBoxLayout;
        auto name = new QLineEdit ( quick ? rules.quick : rules.manual );
        name->setObjectName ( quick ? "quickName" : "manualName" );
        auto format = new QComboBox;
        for ( const auto& f : formats () )
            format->addItem ( f.title, f.suffixes.first () );
        row->addWidget ( name, 1 );
        row->addWidget ( format );
        name->setAccessibleName ( title + "文件名模板" );
        format->setAccessibleName ( title + "格式" );
        fields->addLayout ( row );
        auto preview = label ( "", "muted" );
        preview->setSizePolicy ( QSizePolicy::Ignored, QSizePolicy::Preferred );
        fields->addWidget ( preview );
        auto update = [ &, name, format, preview, quick ]
        {
            format->setCurrentIndex ( formatOf ( name->text () ) );
            QString error;
            QString sample = expand (
                name->text (),
                { QDateTime::currentDateTime (), { 0, 0 }, "AstraShot", "AstraShot.exe" },
                quick,
                error
            );
            if ( quick && error.isEmpty () )
            {
                const auto dir = resolveFolder ( folder );
                if ( dir.isEmpty () )
                    error = "请先选择有效的快速保存目录。";
                else
                    sample = QDir::toNativeSeparators ( QDir ( dir ).filePath ( sample ) );
            }
            preview->setToolTip ( error.isEmpty () ? sample : error );
            preview->setText (
                error.isEmpty () ? preview->fontMetrics ().elidedText ( sample, Qt::ElideMiddle, 450 ) : error
            );
            preview->setStyleSheet ( error.isEmpty () ? QString () : QString ( "color:%1;" ).arg ( Theme::tokens ().danger.name () ) );
            name->setProperty ( "valid", error.isEmpty () );
            bool valid = true;
            for ( auto field : dialog.findChildren<QLineEdit*> () )
                valid &= field->property ( "valid" ).toBool ();
            ok->setEnabled ( valid );
        };
        QObject::connect ( name, &QLineEdit::textChanged, &dialog, update );
        QObject::connect (
            format,
            &QComboBox::activated,
            &dialog,
            [ name, format ]
            {
                name->setText ( withSuffix ( name->text (), format->currentData ().toString () ) );
            }
        );
        update ();
        return std::pair{ name, fields };
    };
    auto [ manual, manualFields ] = editor ( false );
    auto remember = new QCheckBox ( "记住上次使用的扩展名" );
    remember->setChecked ( rules.remember );
    manualFields->addWidget ( remember );
    auto [ quick, quickFields ] = editor ( true );
    auto conflict = new QHBoxLayout;
    conflict->addWidget ( label ( "如果文件存在" ) );
    auto duplicate = new QComboBox;
    duplicate->addItems ( { "添加数字后缀", "覆盖" } );
    duplicate->setCurrentIndex ( rules.overwrite ? 1 : 0 );
    conflict->addWidget ( duplicate );
    conflict->addStretch ();
    auto notify = new QCheckBox ( "显示通知，点击定位文件" );
    notify->setChecked ( rules.notify );
    conflict->addWidget ( notify );
    quickFields->addLayout ( conflict );
    auto help = label ( "日期  $yyyy-MM-dd_HH-mm-ss$     尺寸  %width% × %height%", "hint" );
    help->setToolTip (
        "%title%   %process!%   %timestampS%   %timestampMS%   %uuid%   %uuidv7%\n"
        "%os%   %COMPUTERNAME%   %USERNAME%     快速保存支持子目录，例如 $yyyy$/$MM$/截图.png"
    );
    layout->addWidget ( help );
    auto buttons = new QHBoxLayout;
    buttons->addStretch ();
    buttons->addWidget ( button (
        "取消",
        Close,
        "",
        [ & ]
        {
            dialog.reject ();
        }
    ) );
    buttons->addWidget ( ok );
    layout->addLayout ( buttons );
    if ( dialog.exec () == QDialog::Accepted )
        rules = {
            manual->text (),
            quick->text (),
            remember->isChecked (),
            notify->isChecked (),
            duplicate->currentIndex () == 1
        };
}

bool save ( QWidget* parent, QImage image, bool quick, Locator locate, const Animation& motion )
{
    const auto rules = Rules::read ();
    QSettings  settings;
    auto       folder = resolveFolder ( settings.value ( "folder", defaultFolder () ).toString () );
    QString    error;
    auto       fail = [ & ] ( const QString& reason )
    {
        QMessageBox::warning ( parent, "无法保存图片", reason );
        return false;
    };
    QString title = parent ? parent->windowTitle () : QString ();
    if ( title.endsWith ( " · AstraShot" ) )
        title.chop ( QStringLiteral ( " · AstraShot" ).size () );
    else if ( title.startsWith ( "AstraShot · " ) )
        title = "AstraShot";
    auto pattern = quick ? rules.quick : rules.manual;
    if ( !quick && pattern.endsWith ( ".avif", Qt::CaseInsensitive ) && !canSaveAvif () )
        pattern = withSuffix ( pattern, "png" );
    auto name = expand (
        pattern,
        { QDateTime::currentDateTime (), image.size (), title, QFileInfo ( qApp->applicationFilePath () ).fileName () },
        quick,
        error
    );
    if ( name.isEmpty () )
        return fail ( error );
    const bool animated = !motion.suffix.isEmpty ();
    if ( animated )
    {
        if ( motion.bytes.isEmpty () || !QStringList{ "gif", "png", "webp" }.contains ( motion.suffix ) )
            return fail ( "无效的动图格式。" );
        name = withSuffix ( name, motion.suffix );
    }
    auto write = [ & ] ( const QString& destination )
    {
        if ( !animated )
            return writePicture ( image, destination, error );
        QSaveFile file ( destination );
        if ( file.open ( QIODevice::WriteOnly ) && file.write ( motion.bytes ) == motion.bytes.size ()
             && file.commit () )
            return true;
        error = file.errorString ();
        return false;
    };
    QString path;
    if ( quick )
    {
        if ( !QDir::isAbsolutePath ( folder ) )
            return fail ( "请在偏好设置中选择快速保存目录。" );
        path = quickWrite ( QDir ( folder ).filePath ( name ), rules.overwrite, write, error );
        if ( path.isEmpty () )
            return fail ( error );
    }
    else
    {
        path = choosePath ( parent, settings.value ( "save/lastFolder", folder ).toString (), name, motion.suffix );
        if ( path.isEmpty () )
            return false;
        if ( animated && !path.endsWith ( "." + motion.suffix, Qt::CaseInsensitive ) )
            return fail ( "请使用原始动图扩展名 ." + motion.suffix );
        if ( !animated && formatOf ( path ) < 0 )
            return fail ( "请选择支持的图片格式。" );
        if ( !write ( path ) )
            return fail ( error );
        settings.setValue ( "save/lastFolder", QFileInfo ( path ).absolutePath () );
        if ( !animated && rules.remember )
            settings.setValue (
                "save/manualName",
                withSuffix ( rules.manual, QFileInfo ( path ).suffix ().toLower () )
            );
    }
    if ( PixProfile::copyAfterSave () )
        PixProfile::copyImage ( image, path );
    if ( quick && rules.notify )
        notifySaved (
            parent ? parent->screen () : QGuiApplication::primaryScreen (),
            path,
            animated,
            locate ? locate : revealFile
        );
    return true;
}
} // namespace SaveOptions
