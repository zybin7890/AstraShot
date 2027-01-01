// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "canvas.h"
#include "privacy.h"

class QCheckBox;
class PrivacyEditor final : public QWidget
{
    Q_OBJECT
public:
    explicit PrivacyEditor ( QImage pixels, QWidget* parent, QList<QRect> previousMasks = {}, QRectF anchorRect = {} );
    QList<Mark> masks () const;
    QRectF      previewRect () const;
    bool        scanning () const
    {
        return busy;
    }
    bool handle ( QKeyEvent* event );
signals:
    void completed ( bool accepted, bool send, Output action, int nextTool );

protected:
    void keyPressEvent ( QKeyEvent* event ) override;
    void resizeEvent ( QResizeEvent* ) override;
    void paintEvent ( QPaintEvent* ) override;
    void mousePressEvent ( QMouseEvent* event ) override;
    void mouseMoveEvent ( QMouseEvent* event ) override;
    void mouseReleaseEvent ( QMouseEvent* event ) override;
    void wheelEvent ( QWheelEvent* event ) override;
    void leaveEvent ( QEvent* ) override;

private:
    QImage                      pixels, preview;
    QRectF                      inplaceAnchor;
    Qt::GlobalColor             backdrop;
    QList<bool>                 defaults;
    QList<PrivacyTarget>        targets, before;
    QList<QList<PrivacyTarget>> previous, next;
    PrivacyScan*                scan;
    QWidget*                    controls;
    QLabel *                    status, *help, *number;
    QPushButton *               pixelate, *soften, *apply, *back, *forward;
    QSlider*                    intensity;
    QCheckBox *                 sync, *automatic;
    bool                        busy = true, blur = false, cancelled = false;
    QString                     warning;
    int                         amount[ 2 ]   = { 18, 12 };
    int                         initialPixels = 18;
    int                         hover = -1, dragged = -1;
    Qt::Edges                   edges;
    bool                        selecting = false, removing = false, panning = false, manualBox = false;
    QPoint                      first, end;
    QPointF                     pan, origin;
    double                      zoom = 1.;
    QRectF                      viewport () const;
    QPoint                      pixel ( QPointF position ) const;
    QRectF                      display ( const QRect& area ) const;
    int                         targetAt ( QPointF pos, Qt::Edges& sides ) const;
    void                        layoutControls ();
    void                        refresh ();
    void                        chooseMode ( bool useBlur );
    void                        change ( const QList<int>& affected, bool active );
    void                        commit ();
    void                        undo ( bool redo );
    void                        autoSelect ();
    void finish ( bool accepted, bool send = false, Output action = Output::Copy, int nextTool = 0 );
};
