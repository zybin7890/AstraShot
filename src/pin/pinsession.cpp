// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "profile.h"
#include "studio.h"

#include <QApplication>
#include <QBuffer>
#include <QCborArray>
#include <QCborMap>
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QImageReader>
#include <QImageWriter>
#include <QLockFile>
#include <QMessageBox>
#include <QSaveFile>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>

namespace
{
using namespace Qt::StringLiterals;
constexpr qint64 historyBytes = 128LL << 20, fileLimit = 256LL << 20;
QString          sessionFile ()
{
    return QFileInfo ( historyDir () ).dir ().filePath ( "AstraShot/Pins.cbor" );
}
int closedLimit ()
{
    return qBound (
        0,
        QSettings ().value ( "pins/limit", PixProfile::values ().isEmpty () ? 24 : 100 ).toInt (),
        99999
    );
}
bool keepSession ()
{
    const QSettings p;
    return p.value ( "pins/keep", !PixProfile::values ().isEmpty () && p.value ( "history", 20 ).toInt () > 0 )
        .toBool ();
}
bool restoreOpen ()
{
    return QSettings ().value ( "pins/reopen", true ).toBool ();
}
QCborMap encode (
    int             group,
    bool            open,
    const QImage&   image,
    const QString&  title,
    const PinView&  v,
    const PinWords& words
)
{
    // Persist the actual export, never the original layer under a redaction or the source window.
    if ( image.isNull () || image.sizeInBytes () > fileLimit || v.animation.size () > historyBytes )
        return {};
    QByteArray bytes;
    QBuffer    buffer ( &bytes );
    buffer.open ( QIODevice::WriteOnly );
    QImageWriter writer ( &buffer, "png" );
    writer.setCompression ( 22 );
    if ( !writer.write ( image ) )
        return {};
    QCborMap row;
    row[ "id"_L1 ]    = group;
    row[ "open"_L1 ]  = open;
    row[ "image"_L1 ] = bytes;
    row[ "title"_L1 ] = title;
    row[ "view"_L1 ]  = QCborArray{
        v.position.x (),
        v.position.y (),
        v.zoom,
        v.alpha,
        v.detail,
        v.focus.x (),
        v.focus.y (),
        v.tile.width (),
        v.tile.height (),
        v.thumbnail,
        v.text,
        v.top,
        v.shadow,
        v.locked
    };
    if ( !v.animation.isEmpty () )
        row[ "animation"_L1 ] = QCborArray{ v.animation, v.frame, v.speed, v.playing };
    if ( !v.files.isEmpty () && v.layers.marks.isEmpty () )
        row[ "files"_L1 ] = QCborArray::fromStringList ( v.files );
    if ( v.layers.marks.isEmpty () )
    {
        row[ "note"_L1 ] = v.note;
        row[ "html"_L1 ] = v.html;
        QCborArray text;
        for ( const auto& word : words )
        {
            const auto& b = word.bounds;
            text.append ( QCborArray{ b.x (), b.y (), b.width (), b.height (), word.text, word.line, word.before } );
        }
        row[ "words"_L1 ] = text;
    }
    return row;
}
bool decode ( const QCborMap& row, QImage& image, PinView& v, PinWords& words, qint64& budget )
{
    const auto geometry = row[ "view"_L1 ].toArray ();
    if ( geometry.size () != 14 )
        return false;
    QByteArray data = row[ "image"_L1 ].toByteArray ();
    QBuffer    buffer ( &data );
    buffer.open ( QIODevice::ReadOnly );
    QImageReader reader ( &buffer, "png" );
    const auto   size = reader.size ();
    if ( size.isEmpty () || size.width () > 100000 || size.height () > 100000
         || qint64 ( size.width () ) * size.height () * 4 > budget )
        return false;
    image = reader.read ();
    if ( image.isNull () )
        return false;
    v.position = { int ( geometry[ 0 ].toInteger () ), int ( geometry[ 1 ].toInteger () ) };
    v.zoom     = qBound ( .01, geometry[ 2 ].toDouble ( 1. ), 32. );
    v.alpha    = qBound ( .10, geometry[ 3 ].toDouble ( 1. ), 1. );
    v.detail   = qBound ( .01, geometry[ 4 ].toDouble ( 1. ), 32. );
    v.focus    = { geometry[ 5 ].toDouble (), geometry[ 6 ].toDouble () };
    v.tile =
        QSize ( int ( geometry[ 7 ].toInteger () ), int ( geometry[ 8 ].toInteger () ) ).boundedTo ( { 8192, 8192 } );
    v.thumbnail = geometry[ 9 ].toBool () && !v.tile.isEmpty ();
    v.text      = geometry[ 10 ].toBool ();
    v.top       = geometry[ 11 ].toBool ( true );
    v.shadow    = geometry[ 12 ].toBool ();
    v.locked    = geometry[ 13 ].toBool ();
    v.note      = row[ "note"_L1 ].toString ();
    v.html      = row[ "html"_L1 ].toString ();
    for ( const auto& file : row[ "files"_L1 ].toArray () )
        if ( file.isString () && QDir::isAbsolutePath ( file.toString () ) )
            v.files.append ( file.toString () );
    for ( const auto& raw : row[ "words"_L1 ].toArray () )
    {
        const auto a = raw.toArray ();
        if ( a.size () == 7 )
            words << PinWord{
                QRectF ( a[ 0 ].toDouble (), a[ 1 ].toDouble (), a[ 2 ].toDouble (), a[ 3 ].toDouble () ),
                a[ 4 ].toString (),
                int ( a[ 5 ].toInteger () ),
                a[ 6 ].toString ()
            };
    }
    const auto movie = row[ "animation"_L1 ].toArray ();
    if ( movie.size () == 4 )
    {
        v.animation = movie[ 0 ].toByteArray ();
        v.frame     = int ( movie[ 1 ].toInteger () );
        v.speed     = movie[ 2 ].toDouble ( 1. );
        v.playing   = movie[ 3 ].toBool ();
    }
    budget -= image.sizeInBytes () + v.animation.size ();
    return budget >= 0;
}
} // namespace

void Studio::trimClosedPins ()
{
    QHash<int, int> counts;
    const auto      limit     = closedLimit ();
    qint64          remaining = historyBytes;
    for ( auto i = recentlyClosed.size (); i > 0; )
    {
        const auto& row = recentlyClosed.at ( --i );
        const auto  n   = row.image.sizeInBytes () + row.view.animation.size () + row.view.layers.base.sizeInBytes ();
        if ( counts[ row.group ] >= limit || ( n > remaining && remaining != historyBytes ) )
            recentlyClosed.removeAt ( i );
        else
        {
            ++counts[ row.group ];
            remaining -= n;
        }
    }
}

void Studio::snapshotPins ()
{
    exiting.emplace ();
    exiting->closed = recentlyClosed;
    for ( auto w : std::as_const ( pins ) )
        if ( w && !w->isLive () )
            exiting->open.append (
                { w->groupId (), w->displayedImage (), w->textPositions (), w->caption (), w->view () }
            );
}

bool Studio::eventFilter ( QObject* object, QEvent* event )
{
    // QApplication closes visible windows before aboutToQuit. Snapshot before those
    // close events reorder the history. If another window vetoes quit, forget the snapshot.
    if ( object == qApp && event->type () == QEvent::Quit && !exiting && keepSession () )
    {
        snapshotPins ();
        QTimer::singleShot (
            0,
            this,
            [ this ]
            {
                exiting.reset ();
            }
        );
    }
    return QWidget::eventFilter ( object, event );
}

void Studio::startPinSession ()
{
    using namespace Qt::StringLiterals;
    if ( pinSessionLock )
        return;
    const auto file = sessionFile ();
    if ( !QDir ().mkpath ( QFileInfo ( file ).absolutePath () ) )
        return;
    auto lock = std::make_shared<QLockFile> ( file + ".lock" );
    lock->setStaleLockTime ( 0 );
    if ( !lock->tryLock () )
        return;
    pinSessionLock = std::move ( lock );
    qApp->installEventFilter ( this );
    connect ( qApp, &QCoreApplication::aboutToQuit, this, &Studio::savePinSession );
    QFile input ( file );
    if ( !keepSession () || !input.exists () || QFileInfo ( file ).isSymLink () || !input.open ( QIODevice::ReadOnly ) )
        return;
    if ( input.size () <= 0 || input.size () > fileLimit )
        return;
    QCborParserError error;
    const auto       data = QCborValue::fromCbor ( input.readAll (), &error ).toMap ();
    if ( error.error != QCborError::NoError || data[ "format"_L1 ] != 1 )
        return;
    for ( const auto& raw : data[ "groups"_L1 ].toArray () )
    {
        const auto a = raw.toArray ();
        if ( a.size () != 4 )
            continue;
        const auto   id = int ( a[ 0 ].toInteger ( -1 ) );
        const QColor color ( a[ 2 ].toString () );
        if ( id < 0 || id > 1000000 || a[ 1 ].toString ().isEmpty () || !color.isValid () )
            continue;
        groups[ id ] = { a[ 1 ].toString (), color, a[ 3 ].toBool () };
        nextGroup    = qMax ( nextGroup, id + 1 );
    }
    const int current = int ( data[ "current"_L1 ].toInteger () );
    group             = groups.contains ( current ) ? current : 0;
    const bool reopen = restoreOpen ();
    qint64     budget = fileLimit;
    for ( const auto& raw : data[ "items"_L1 ].toArray () )
    {
        const auto row   = raw.toMap ();
        const auto id    = int ( row[ "id"_L1 ].toInteger ( -1 ) );
        const auto title = row[ "title"_L1 ].toString ();
        QImage     image;
        PinView    view;
        PinWords   words;
        if ( !groups.contains ( id ) || !decode ( row, image, view, words, budget ) )
            continue;
        if ( !reopen || !row[ "open"_L1 ].toBool () )
        {
            recentlyClosed.append ( { id, image, words, title, view } );
            continue;
        }
        if ( auto w = pin ( image, std::move ( words ), title, false ) )
        {
            const auto& g = groups[ id ];
            w->assignGroup ( id, g.name, g.color, g.locked );
            w->restoreView ( view );
            w->setVisible ( id == group );
        }
    }
    trimClosedPins ();
    updateGroup ();
    // A later discard or replacement must not be undone by a stale session after a crash.
    input.close ();
    input.remove ();
}

void Studio::savePinSession ()
{
    using namespace Qt::StringLiterals;
    if ( !pinSessionLock || !keepSession () )
        return;
    QCborArray collection, entries;
    for ( auto it = groups.cbegin (); it != groups.cend (); ++it )
        collection.append ( QCborArray{ it.key (), it->name, it->color.name (), it->locked } );
    qint64 remaining = fileLimit;
    auto   add       = [ & ] (
                           int             id,
                           bool            open,
                           const QImage&   image,
                           const QString&  title,
                           const PinView&  view,
                           const PinWords& words
                       )
    {
        const auto cost = image.sizeInBytes () + view.animation.size ();
        if ( cost > remaining )
            return;
        auto row = encode ( id, open, image, title, view, words );
        if ( row.isEmpty () )
            return;
        remaining -= cost;
        if ( open )
            entries.append ( row );
        else
            entries.prepend ( row );
    };
    if ( !exiting )
        snapshotPins ();
    for ( const auto& w : std::as_const ( exiting->open ) )
        add ( w.group, true, w.image, w.title, w.view, w.words );
    for ( auto it = exiting->closed.crbegin (); it != exiting->closed.crend (); ++it )
        add ( it->group, false, it->image, it->title, it->view, it->words );
    if ( entries.isEmpty () && groups.size () == 1 && !group && !groups[ 0 ].locked && groups[ 0 ].name == "默认分组"
         && groups[ 0 ].color == QColor ( "#3b82f6" ) )
        return;
    auto data = QCborValue (
        QCborMap{ { "format"_L1, 1 }, { "current"_L1, group }, { "groups"_L1, collection }, { "items"_L1, entries } }
    ).toCbor ();
    QSaveFile out ( sessionFile () );
    if ( data.size () > fileLimit || !out.open ( QIODevice::WriteOnly ) )
        return;
    out.setPermissions ( QFileDevice::ReadOwner | QFileDevice::WriteOwner );
    if ( out.write ( data ) == data.size () )
        out.commit ();
}

void Studio::pinPreferences ( QWidget* parent )
{
    QDialog dialog ( parent );
    dialog.setWindowTitle ( "贴图记录" );
    dialog.setObjectName ( "pinHistorySettings" );
    auto col = new QVBoxLayout ( &dialog );
    col->setContentsMargins ( 22, 20, 22, 20 );
    col->setSpacing ( 14 );
    auto keep = new QCheckBox ( "正常退出时在本机保留贴图记录" );
    keep->setChecked ( keepSession () );
    keep->setObjectName ( "keepPinSession" );
    auto reopen = new QCheckBox ( "下次启动时恢复未关闭的贴图" );
    reopen->setObjectName ( "reopenPins" );
    reopen->setChecked ( restoreOpen () );
    reopen->setEnabled ( keep->isChecked () );
    connect ( keep, &QCheckBox::toggled, reopen, &QCheckBox::setEnabled );
    auto limit = new QSpinBox;
    limit->setObjectName ( "closedPinLimit" );
    limit->setRange ( 0, 99999 );
    limit->setValue ( closedLimit () );
    limit->setSpecialValueText ( "不保留" );
    limit->setSuffix ( " 张" );
    auto form = new QFormLayout;
    form->addRow ( "每组已关闭的贴图", limit );
    col->addLayout ( form );
    col->addWidget ( keep );
    col->addWidget ( reopen );
#ifdef Q_OS_WIN
    auto hideSource = new QCheckBox ( "新建窗口贴图时隐藏原窗口" );
    hideSource->setObjectName ( "hidePinSource" );
    hideSource->setChecked ( QSettings ().value ( "pins/hideSource", false ).toBool () );
    hideSource->setToolTip ( "关闭贴图或按 P 固定时恢复源窗口。右键菜单也能提前恢复。" );
    col->addWidget ( hideSource );
#endif
    auto info = label (
        "只保留本机贴出的内容。窗口贴图需先按 P 固定。\n静态图保存已合成的画面，重启后无法拆分标注。",
        "muted"
    );
    info->setToolTip ( QDir::toNativeSeparators ( sessionFile () ) );
    col->addWidget ( info );
    auto actions = new QHBoxLayout;
    auto clear   = button (
        "清空已关闭记录",
        Trash,
        "",
        [ & ]
        {
            if ( QMessageBox::question (
                     &dialog,
                     "清空贴图记录",
                     "清空所有组中已经关闭的贴图？打开的贴图会保留。",
                     QMessageBox::Yes | QMessageBox::Cancel,
                     QMessageBox::Cancel
                 )
                 == QMessageBox::Yes )
            {
                recentlyClosed.clear ();
                emit groupsChanged ();
            }
        }
    );
    clear->setEnabled ( !recentlyClosed.isEmpty () );
    connect (
        this,
        &Studio::groupsChanged,
        clear,
        [ this, clear ]
        {
            clear->setEnabled ( !recentlyClosed.isEmpty () );
        }
    );
    actions->addWidget ( clear );
    actions->addStretch ();
    actions->addWidget ( button (
        "取消",
        Close,
        "",
        [ & ]
        {
            dialog.reject ();
        }
    ) );
    actions->addWidget ( button (
        "保存",
        Check,
        "primary",
        [ & ]
        {
            dialog.accept ();
        }
    ) );
    col->addLayout ( actions );
    if ( dialog.exec () != QDialog::Accepted )
        return;
    QSettings prefs;
    prefs.setValue ( "pins/keep", keep->isChecked () );
    prefs.setValue ( "pins/reopen", reopen->isChecked () );
#ifdef Q_OS_WIN
    prefs.setValue ( "pins/hideSource", hideSource->isChecked () );
#endif
    prefs.setValue ( "pins/limit", limit->value () );
    trimClosedPins ();
    emit groupsChanged ();
}
