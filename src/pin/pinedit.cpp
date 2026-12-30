// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "pin_window.h"

#include <QScreen>

void Canvas::setPinEditor ( const QList<Mark>& initial, const QPainterPath& clip )
{
    pinEditor = true;
    marks     = initial;
    cutout    = clip;
    undoList  = { initial };
    redoList.clear ();
    buttons.last ()->setToolTip ( "应用到贴图  Enter / 空格" );
    buttons.last ()->setAccessibleName ( "应用到贴图" );
    setTool ( rememberedTool () );
    updateLayout ();
}

void PinWindow::retainLayers ( const Canvas& canvas )
{
    layers = {};
    if ( canvas.annotations ().isEmpty () )
        return;
    layers.base        = canvas.cleanCrop ();
    layers.clip        = canvas.selectionClip ();
    layers.marks       = canvas.annotations ();
    const QPoint shift = -canvas.area ().topLeft ();
    for ( auto& m : layers.marks )
        m.translate ( shift );
}

void PinWindow::toggleMarks ()
{
    if ( layers.base.isNull () )
        return;
    layers.hidden = !layers.hidden;
    // Hide just the preview. Copy, OCR, save and the history retain redaction.
    update ();
    emit statusChanged ();
}

void PinWindow::beginEdit ( bool privacy )
{
    if ( pinCanvas || stream || animation || passing )
        return;
    cancelRecognition ();
    setTextMode ( false );
    tools->hide ();
    const auto oldRect   = geometry ();
    const auto available = screen ()->availableGeometry ();
    const auto size      = oldRect.size ().expandedTo ( QSize ( 940, 580 ) ).boundedTo ( available.size () );
    QRect      work ( QPoint (), size );
    work.moveCenter ( oldRect.center () );
    work.moveLeft ( qBound ( available.left (), work.left (), available.right () - size.width () + 1 ) );
    work.moveTop ( qBound ( available.top (), work.top (), available.bottom () - size.height () + 1 ) );
    auto* c   = new Canvas ( layers.base.isNull () ? image : layers.base, true );
    pinCanvas = c;
    c->setParent ( this, Qt::Widget );
    c->setAttribute ( Qt::WA_NoMousePropagation );
    c->setPinEditor ( layers.marks, layers.clip );
    connect (
        c,
        &Canvas::pinEditingFinished,
        this,
        [ this, c, oldRect ]
        {
            if ( pinCanvas != c )
                return;
            pinCanvas = nullptr;
            setGeometry ( oldRect );
            setFocus ();
            update ();
        }
    );
    connect (
        c,
        &Canvas::requested,
        this,
        [ this, c ] ( Output request )
        {
            if ( pinCanvas != c )
                return;
            const QImage result = c->result ();
            if ( result.isNull () )
                return;
            if ( request == Output::ApplyPin || request == Output::Copy || request == Output::Save
                 || request == Output::QuickSave )
            {
                if ( result != image )
                {
                    // Old text layers or a transform reset could otherwise reveal redacted text.
                    originalImage  = {};
                    originalLayers = {};
                    originalWords.clear ();
                    words.clear ();
                    note.clear ();
                    html.clear ();
                }
                image = result;
                retainLayers ( *c );
                c->close ();
                emit statusChanged ();
            }
            if ( request != Output::ApplyPin )
                emit action ( request, result );
        }
    );
    setGeometry ( work );
    c->setGeometry ( rect () );
    c->show ();
    c->raise ();
    c->setFocus ();
    if ( privacy )
        c->startPrivacy ();
}
