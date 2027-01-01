// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "recognition.h"

#include <QImage>
#include <QList>
#include <QRect>
#include <QWidget>

class QLabel;
class QPushButton;

// PixPin-style in-place OCR text selection & live translation overlay.
// Sits directly over the selected screenshot crop or pin without opening a separate modal window.
class InplaceTextOverlay final : public QWidget
{
    Q_OBJECT
public:
    enum class Mode
    {
        SelectText,
        Translate
    };

    explicit InplaceTextOverlay ( const QImage& source, QRect targetArea, Mode initialMode, QWidget* parent );
    bool isRunning () const
    {
        return busy;
    }
    bool handleKey ( QKeyEvent* event );

    // Smart preprocessing: invert dark backgrounds and upscale tiny UI text for higher OCR accuracy.
    static QImage preprocessForOcr ( const QImage& input, double& scaleOut );

signals:
    void openFullReview ( const QImage& image, bool translateMode );
    void finished ();

protected:
    void paintEvent ( QPaintEvent* ) override;
    void resizeEvent ( QResizeEvent* ) override;
    void mousePressEvent ( QMouseEvent* ) override;
    void mouseMoveEvent ( QMouseEvent* ) override;
    void mouseReleaseEvent ( QMouseEvent* ) override;
    void keyPressEvent ( QKeyEvent* ) override;

private:
    QImage        source;
    QRect         targetRect;
    Mode          mode = Mode::SelectText;
    PinWords      words;
    QList<QRectF> translatedBoxes;
    QStringList   sourceLines;
    QStringList   translatedLines;
    QString       statusText;
    bool          busy          = true;
    bool          bilingual     = false;
    bool          selecting     = false;
    int           anchorIdx     = -1;
    int           endIdx        = -1;
    int           currentModel  = -1;
    QWidget*      hud           = nullptr;
    QLabel*       statusLabel   = nullptr;
    QPushButton*  modeToggleBtn = nullptr;
    QPushButton*  bilingualBtn  = nullptr;
    QPushButton*  copyBtn       = nullptr;

    void    buildHud ();
    void    layoutHud ();
    void    runOcr ();
    void    runTranslate ();
    QString selectedText () const;
    QString allText () const;
    QRectF  wordScreenRect ( int index ) const;
    int     wordAt ( QPointF pos ) const;
    void    copySelection ();
};
