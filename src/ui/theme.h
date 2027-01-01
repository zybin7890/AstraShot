// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QColor>
#include <QString>

namespace Theme
{
enum class Mode
{
    Light  = 0,
    Dark   = 1,
    System = 2
};

struct PaletteTokens
{
    bool   dark = true;
    QColor windowBg;
    QColor sidebarBg;
    QColor cardBg;
    QColor surfaceBg;
    QColor toolbarBg;
    QColor inputBg;
    QColor hoverBg;
    QColor pressedBg;
    QColor border;
    QColor borderStrong;
    QColor textPrimary;
    QColor textSecondary;
    QColor textMuted;
    QColor accent;
    QColor accentHover;
    QColor accentPressed;
    QColor accentSoft;
    QColor accentInk;
    QColor danger;
    QColor dangerSoft;
    QColor success;
    QColor warning;
};

Mode                 configuredMode ();
bool                 isDark ();
QColor               accentColor ();
QColor               lockBorderColor ();
QColor               maskColor ();
QColor               passThroughColor ();
int                  toolbarIconSize ();
const PaletteTokens& tokens ();
void                 apply ();
QString              floatingBarStyle ( bool dark );
} // namespace Theme
