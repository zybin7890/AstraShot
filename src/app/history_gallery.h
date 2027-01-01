// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QDialog>
#include <QStringList>

class QLabel;
class QGridLayout;
class QPushButton;

class HistoryGallery final : public QDialog
{
    Q_OBJECT
public:
    explicit HistoryGallery ( QWidget* parent = nullptr );
    void reload ( const QStringList& files );
    static QWidget* artwork ();

signals:
    void openFileRequested ( const QString& path );
    void copyFileRequested ( const QString& path );
    void pinFileRequested ( const QString& path );
    void removeFileRequested ( const QString& path );
    void clearAllRequested ();
    void captureRequested ();

protected:
    void resizeEvent ( QResizeEvent* event ) override;

private:
    void arrange ();
    int columns = 0;
    QLabel*      countLabel = nullptr;
    QPushButton* clearBtn   = nullptr;
    QWidget*     gridHost   = nullptr;
    QGridLayout* grid       = nullptr;
};
