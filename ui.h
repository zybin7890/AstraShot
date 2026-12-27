#pragma once
#include <functional>
#include <QBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>

enum Icon
{
    Focus,
    Select,
    Box,
    Oval,
    Line,
    Arrow,
    Index,
    Pen,
    Highlight,
    Mosaic,
    Text,
    Spotlight,
    Blur,
    Undo,
    Redo,
    Scan,
    Join,
    Pin,
    Save,
    Close,
    Check,
    Copy,
    Open,
    Settings,
    Trash,
    More,
    History,
    Timer,
    Lock,
    Unlock,
    Plus,
    Minus,
    Back,
    Eye,
    Image,
    Palette,
    Rotate,
    Logo,
    Record,
    Pause,
    Resume,
    Stop,
    Translate,
    Exchange,
    Formula,
    FreeSelect,
    PolygonSelect,
    RegionsSelect,
    RoundCorners,
    QrScan
};
QIcon        glyph ( Icon shape, QColor color = QColor ( "#263D4A" ) );
QPushButton* button ( QString text, Icon shape, QString kind, std::function<void ()> onClick );
QPushButton* actionButton ( Icon shape, QString tip, std::function<void ()> onClick, bool primary = false );
QLabel*      label ( QString text, QString kind = "body" );
void         shadow ( QWidget* widget, int blur = 24 );
void         theme ();
QWidget*     strip ( QWidget* parent );
