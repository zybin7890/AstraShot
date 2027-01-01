// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "dynamicpin.h"
#include "profile.h"
#include "saveoptions.h"
#include "shortcut_registry.h"
#include "studio.h"
#include "theme.h"
#include "windowpin.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QSaveFile>
#include <QShowEvent>
#include <QUuid>

namespace
{
bool writeAnimation ( const QString& path, const QByteArray& data )
{
    QSaveFile out ( path );
    return out.open ( QIODevice::WriteOnly ) && out.write ( data ) == data.size () && out.commit ();
}
QString speedText ( double speed )
{
    return QString::number ( speed, 'g', 3 ) + "×";
}
} // namespace

bool Studio::tryAnimation ( const QString& file )
{
    return showAnimation ( DynamicPin::fromFile ( file ) );
}

bool Studio::showAnimation ( DynamicPin* movie )
{
    if ( !movie )
        return false;
    if ( auto window = pin ( movie->frame () ) )
    {
        window->setAnimation ( movie );
        return true;
    }
    delete movie;
    return false;
}

void PinWindow::setAnimation ( DynamicPin* source )
{
    Q_ASSERT ( source && !animation && !stream );
    animation = source;
    source->setParent ( this );
    setWindowTitle ( "AstraShot · 动态贴图" );
    connect (
        source,
        &DynamicPin::frameChanged,
        this,
        [ this ]
        {
            displayFrame ( animation->frame () );
        }
    );
    connect ( source, &DynamicPin::playbackChanged, this, &PinWindow::updateMediaButton );
    displayFrame ( source->frame () );
    source->suspend ( !isVisible () );
    updateMediaButton ();
}

void PinWindow::setWindowSource ( WindowPin* source )
{
    Q_ASSERT ( source && !animation && !stream );
    stream = source;
    source->setParent ( this );
    liveFrame = image;
    setWindowTitle ( "AstraShot · 窗口贴图" );
    connect (
        source,
        &WindowPin::frameReady,
        this,
        [ this, source ] ( QImage frame )
        {
            if ( stream != source || frame.isNull () )
                return;
            liveFrame = std::move ( frame );
            displayFrame ( liveFrame.transformed ( orientation ) );
        }
    );
    const auto showStatus = [ this, source ] ( WindowPin::State state )
    {
        if ( stream != source )
            return;
        switch ( state )
        {
        case WindowPin::State::Live:
            streamMessage.clear ();
            break;
        case WindowPin::State::Minimized:
            streamMessage = "已最小化";
            break;
        case WindowPin::State::Closed:
            streamMessage = "已关闭";
            break;
        case WindowPin::State::Unavailable:
            streamMessage = "暂停刷新";
            break;
        }
        if ( streamMessage.isEmpty () )
            setToolTip ( {} );
        else
        {
            const auto next = state == WindowPin::State::Minimized ? "还原源窗口后继续同步"
                            : state == WindowPin::State::Closed    ? "重新创建窗口贴图，或按 P 保留最后一帧"
                                                                   : "暂时无法读取原窗口";
            setToolTip (
                QString ( "<b>%1</b> · %2<br>%3" ).arg ( source->title ().toHtmlEscaped (), streamMessage, next )
            );
        }
        update ();
    };
    connect ( source, &WindowPin::stateChanged, this, showStatus );
    showStatus ( source->state () );
    updateMediaButton ();
    source->setActive ( isVisible () );
}

void PinWindow::displayFrame ( QImage frame )
{
    if ( frame.isNull () )
        return;
    const auto resize = image.size () != frame.size ();
    image             = std::move ( frame );
    image.setDevicePixelRatio ( 1 );
    if ( resize )
        refreshSize ();
    else
        update ();
}

void PinWindow::showEvent ( QShowEvent* event )
{
    QWidget::showEvent ( event );
    if ( animation )
        animation->suspend ( false );
    if ( stream )
        stream->setActive ( true );
}

void PinWindow::hideEvent ( QHideEvent* event )
{
    selectedPin = false;
    if ( animation )
        animation->suspend ( true );
    if ( stream )
        stream->setActive ( false );
    QWidget::hideEvent ( event );
}

void PinWindow::toggleShadow ()
{
    withShadow = !withShadow;
    refreshSize ();
}

void PinWindow::updateMediaButton ()
{
    const bool movingImage = animation || stream;
    identify->setVisible ( !movingImage );
    Icon    icon = Pen;
    QString tip  = "编辑标注  Space";
    if ( animation )
    {
        icon = animation->playing () ? Pause : Resume;
        tip  = animation->playing () ? "暂停  Space" : "播放  Space";
    }
    else if ( stream )
    {
        icon = Pin;
        tip  = "固定为图片贴图  P\n" + stream->title ();
    }
    editButton->setIcon ( glyph ( icon ) );
    editButton->setToolTip ( tip );
    editButton->setAccessibleName ( tip );
    tools->adjustSize ();
    const int gap = withShadow ? 21 : 7;
    tools->move ( width () - tools->width () - gap, gap );
    update ();
}

void PinWindow::freezeFrame ()
{
    if ( !stream )
        return;
    auto previous = stream;
    stream        = nullptr;
    disconnect ( previous, nullptr, this, nullptr );
#ifdef Q_OS_WIN
    previous->restoreSource ();
#endif
    previous->setActive ( false );
    previous->deleteLater ();
    liveFrame = {};
    orientation.reset ();
    streamMessage.clear ();
    setToolTip ( {} );
    setWindowTitle ( "AstraShot · 贴图" );
    updateMediaButton ();
    hint ( "已固定当前画面" );
}

void PinWindow::adjustLive ( int key )
{
    if ( isLocked () )
        return;
    QTransform step;
    if ( key == Qt::Key_0 )
        orientation.reset ();
    else
    {
        if ( key == Qt::Key_1 || key == Qt::Key_2 )
            step.rotate ( key == Qt::Key_1 ? 90 : -90 );
        else
            step.scale ( key == Qt::Key_3 ? -1 : 1, key == Qt::Key_4 ? -1 : 1 );
        orientation *= step;
    }
    auto adjusted = liveFrame.transformed ( orientation );
    if ( thumbnail )
        focus = QRectF ( adjusted.rect () ).center ();
    displayFrame ( std::move ( adjusted ) );
}

void PinWindow::drawMediaStatus ( QPainter& p ) const
{
    if ( !animation && !stream )
        return;
    const auto box = contentRect ().adjusted ( 8, 8, -8, -8 );
    if ( box.width () < 55 || box.height () < 28 )
        return;
    QString text = streamMessage;
    if ( !text.isEmpty () && stream && box.width () > 140 )
        text += "  ·  " + stream->title ();
    if ( text.isEmpty () )
    {
        if ( tools->isHidden () && ( !animation || animation->playing () ) )
            return;
        if ( animation )
            text = QString ( "%1  ·  %2 / %3" )
                       .arg ( speedText ( animation->speed () ) )
                       .arg ( animation->index () + 1 )
                       .arg ( animation->count () );
        else
            text = "实时  ·  " + stream->title ();
    }
    p.save ();
    auto small = font ();
    small.setPixelSize ( 12 );
    p.setFont ( small );
    const auto fm = p.fontMetrics ();
    text          = fm.elidedText ( text, Qt::ElideRight, int ( box.width () - 22 ) );
    QRectF badge ( box.left (), box.bottom () - 25, fm.horizontalAdvance ( text ) + 22, 25 );
    p.setPen ( Qt::NoPen );
    p.setBrush ( Theme::tokens ().toolbarBg );
    p.setPen ( Theme::tokens ().borderStrong );
    p.drawRoundedRect ( badge, 7, 7 );
    p.setPen ( streamMessage.isEmpty () ? Theme::tokens ().textPrimary : Theme::tokens ().warning );
    p.drawText ( badge, Qt::AlignCenter, text );
    p.restore ();
}

void PinWindow::copyAnimation ()
{
    const auto dir  = QDir ( QDir::temp ().filePath ( "AstraShot-Clipboard" ) );
    const auto name = dir.filePath (
        "AstraShot-Motion-" + QUuid::createUuid ().toString ( QUuid::WithoutBraces ) + "." + animation->suffix ()
    );
    if ( !dir.mkpath ( "." ) || !writeAnimation ( name, animation->bytes () ) )
    {
        hint ( "无法写入动图副本，剪贴板未更改" );
        return;
    }
    const auto cutoff = QDateTime::currentDateTime ().addDays ( -1 );
    for ( const auto& f : dir.entryInfoList ( { "AstraShot-Motion-*.*" }, QDir::Files | QDir::NoSymLinks ) )
        if ( !QUuid ( f.completeBaseName ().mid ( 17 ) ).isNull () && f.lastModified () < cutoff )
            QFile::remove ( f.absoluteFilePath () );
    PixProfile::copyImage ( image, name );
    hint ( "已复制当前帧和动图文件" );
}

void PinWindow::saveAnimation ( bool quick )
{
    if ( SaveOptions::save ( this, image, quick, {}, { animation->suffix (), animation->bytes () } ) && !quick )
        hint ( "已保存完整动图" );
}

bool PinWindow::handleMediaKey ( QKeyEvent* e )
{
    const auto key  = e->key ();
    const auto mods = e->modifiers () & ~Qt::KeypadModifier;
    if ( animation && e->matches ( QKeySequence::Copy ) )
    {
        if ( !e->isAutoRepeat () )
            copyAnimation ();
        return true;
    }
    if ( animation && key == Qt::Key_S
         && ( mods == Qt::ControlModifier || mods == ( Qt::ControlModifier | Qt::ShiftModifier ) ) )
    {
        if ( !e->isAutoRepeat () )
            saveAnimation ( mods.testFlag ( Qt::ShiftModifier ) );
        return true;
    }
    if ( stream && mods == Qt::ShiftModifier && ( key == Qt::Key_Equal || key == Qt::Key_Plus ) )
    {
        if ( !e->isAutoRepeat () )
            hint ( "窗口贴图暂不支持放大镜，请按 P 固定画面后使用" );
        return true;
    }
    if ( mods )
        return false;
    if ( animation )
    {
        if ( ShortcutRegistry::matchesLocal ( "dyn.playPause", e ) )
        {
            if ( !e->isAutoRepeat () )
                animation->toggle ();
            return true;
        }
        if ( ShortcutRegistry::matchesLocal ( "dyn.prevFrame", e ) )
        {
            animation->step ( -1 );
            return true;
        }
        if ( ShortcutRegistry::matchesLocal ( "dyn.nextFrame", e ) )
        {
            animation->step ( 1 );
            return true;
        }
        if ( ShortcutRegistry::matchesLocal ( "dyn.faster", e ) )
        {
            animation->changeSpeed ( 1 );
            return true;
        }
        if ( ShortcutRegistry::matchesLocal ( "dyn.slower", e ) )
        {
            animation->changeSpeed ( -1 );
            return true;
        }
        if ( ShortcutRegistry::matchesLocal ( "dyn.resetSpeed", e ) )
        {
            animation->changeSpeed ( 0 );
            return true;
        }
        switch ( key )
        {
        case Qt::Key_Space:
            if ( !e->isAutoRepeat () )
                animation->toggle ();
            return true;
        case Qt::Key_Left:
        case Qt::Key_Right:
            animation->step ( key == Qt::Key_Right ? 1 : -1 );
            return true;
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_R:
            animation->changeSpeed ( key == Qt::Key_R ? 0 : key == Qt::Key_Up ? 1 : -1 );
            return true;
        default:
            break;
        }
    }
    if ( stream )
    {
        if ( ShortcutRegistry::matchesLocal ( "win.freeze", e ) || key == Qt::Key_P )
        {
            if ( !e->isAutoRepeat () )
                freezeFrame ();
            return true;
        }
        if ( !e->isAutoRepeat () )
        {
            if ( ShortcutRegistry::matchesLocal ( "win.reset", e ) )
            {
                adjustLive ( Qt::Key_0 );
                return true;
            }
            if ( ShortcutRegistry::matchesLocal ( "win.rotateRight", e ) )
            {
                adjustLive ( Qt::Key_1 );
                return true;
            }
            if ( ShortcutRegistry::matchesLocal ( "win.rotateLeft", e ) )
            {
                adjustLive ( Qt::Key_2 );
                return true;
            }
            if ( ShortcutRegistry::matchesLocal ( "win.flipH", e ) )
            {
                adjustLive ( Qt::Key_3 );
                return true;
            }
            if ( ShortcutRegistry::matchesLocal ( "win.flipV", e ) )
            {
                adjustLive ( Qt::Key_4 );
                return true;
            }
        }
    }
    if ( key >= Qt::Key_0 && key <= Qt::Key_8 )
    {
        if ( stream && key <= Qt::Key_4 && !e->isAutoRepeat () )
            adjustLive ( key );
        return true;
    }
    if ( key == Qt::Key_I || key == Qt::Key_E || key == Qt::Key_Space )
    {
        hint ( stream ? "按 P 固定当前画面后再编辑" : "动态贴图仅支持播放，复制当前帧后可编辑" );
        return true;
    }
    return false;
}

void PinWindow::addMediaActions ( QMenu& menu )
{
    if ( animation )
    {
        menu.addAction (
            glyph ( animation->playing () ? Pause : Resume ),
            animation->playing () ? "暂停\tSpace" : "播放\tSpace",
            animation,
            &DynamicPin::toggle
        );
        menu.addAction (
            "上一帧\t←",
            [ this ]
            {
                animation->step ( -1 );
            }
        );
        menu.addAction (
            "下一帧\t→",
            [ this ]
            {
                animation->step ( 1 );
            }
        );
        auto speeds = menu.addMenu ( "播放速度  " + speedText ( animation->speed () ) );
        speeds->addAction (
            "加快\t↑",
            [ this ]
            {
                animation->changeSpeed ( 1 );
            }
        );
        speeds->addAction (
            "减慢\t↓",
            [ this ]
            {
                animation->changeSpeed ( -1 );
            }
        );
        speeds->addAction (
            "恢复原速\tR",
            [ this ]
            {
                animation->changeSpeed ( 0 );
            }
        );
        menu.addSeparator ();
        menu.addAction ( "复制当前帧和动图\tCtrl+C", this, &PinWindow::copyAnimation );
        menu.addAction (
            "保存完整动图…\tCtrl+S",
            [ this ]
            {
                saveAnimation ( false );
            }
        );
        menu.addAction (
            "保存当前帧…",
            [ this ]
            {
                emit action ( Output::Save, image );
            }
        );
    }
    else
    {
        menu.addAction ( glyph ( Pin ), "转换为图像贴图\tP", this, &PinWindow::freezeFrame );
#ifdef Q_OS_WIN
        if ( stream->sourceHidden () )
            menu.addAction ( "恢复源窗口", stream, &WindowPin::restoreSource );
#endif
        menu.addAction (
            "复制当前画面\tCtrl+C",
            [ this ]
            {
                emit action ( Output::Copy, image );
            }
        );
        menu.addAction (
            "保存当前画面…\tCtrl+S",
            [ this ]
            {
                emit action ( Output::Save, image );
            }
        );
        auto process = menu.addMenu ( "旋转与翻转" );
        process->setEnabled ( !isLocked () );
        const QStringList names{ "重置处理\t0", "向右旋转\t1", "向左旋转\t2", "水平翻转\t3", "垂直翻转\t4" };
        for ( int i = 0; i < names.size (); ++i )
            process->addAction (
                names[ i ],
                [ this, i ]
                {
                    adjustLive ( Qt::Key_0 + i );
                }
            );
    }
}
