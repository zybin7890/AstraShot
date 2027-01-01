// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once

#include <functional>
#include <QDateTime>
#include <QImage>

class QWidget;

namespace SaveOptions
{
struct Rules
{
    QString manual;
    QString quick;
    bool    remember  = true;
    bool    notify    = true;
    bool    overwrite = false;

    static Rules read ();
    void         store () const;
};

struct Context
{
    QDateTime now;
    QSize     size;
    QString   title, process;
};

QString defaultFolder ();
void    revealFile ( const QString& path );
QString resolveFolder ( QString input );
QString expand ( const QString& pattern, const Context& context, bool quick, QString& error );
void    edit ( QWidget* parent, const QString& folder, Rules& rules );

using Locator = std::function<void ( const QString& )>;
struct Animation
{
    QString    suffix;
    QByteArray bytes;
};
bool save ( QWidget* parent, QImage image, bool quick, Locator locate = {}, const Animation& motion = {} );
} // namespace SaveOptions
