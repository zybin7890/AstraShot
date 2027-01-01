// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QColor>
#include <QIcon>
#include <QString>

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
    QrScan,
    PrivacyIcon,
    LiveIcon,
    Chevron,
    EraseInk,
    ZoomGlass,
    // v2 Settings & HUD icons
    TableIcon,
    WatermarkIcon,
    CutoutIcon,
    KeyboardIcon,
    MouseIcon,
    SystemIcon,
    InfoIcon,
    ImportExportIcon,
    FolderIcon,
    PrintIcon,
    GlobalKeyIcon,
    CheckCircle,
    CloseCircle
};

namespace Icons
{
QIcon   svg ( const QString& name, const QColor& color = QColor () );
QIcon   render ( Icon shape, const QColor& color = QColor () );
QPixmap pixmap ( Icon shape, const QSize& logicalSize, qreal dpr, const QColor& color = QColor () );
void    clearCache ();
} // namespace Icons
