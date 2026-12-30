// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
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

signals:
    void openFileRequested ( const QString& path );
    void copyFileRequested ( const QString& path );
    void pinFileRequested ( const QString& path );
    void removeFileRequested ( const QString& path );
    void clearAllRequested ();
    void captureRequested ();

private:
    QLabel*      countLabel = nullptr;
    QPushButton* clearBtn   = nullptr;
    QWidget*     gridHost   = nullptr;
    QGridLayout* grid       = nullptr;
};
