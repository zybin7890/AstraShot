// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include "canvas.h"

#include <memory>
#include <QDialog>

class Collage final : public QDialog
{
    Q_OBJECT
public:
    explicit Collage ( QWidget* parent = nullptr );
    ~Collage () override;
    void addImage ( QImage image, QString name = {} );
    void outputFinished ( Output request, bool success );
    void reject () override;

signals:
    void action ( Output request, QImage image );
    void captureRequested ();

protected:
    void dragEnterEvent ( QDragEnterEvent* event ) override;
    void dropEvent ( QDropEvent* event ) override;

private:
    struct Editor;
    std::unique_ptr<Editor> editor;
};
