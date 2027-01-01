// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace SaveOptions
{
template <class Writer>
QString quickWrite ( const QString& file, bool overwrite, Writer write, QString& error )
{
    const QFileInfo info ( file );
    const auto      dir = info.absoluteDir ();
    if ( !dir.mkpath ( "." ) )
    {
        error = "无法创建保存目录\n" + QDir::toNativeSeparators ( dir.absolutePath () );
        return {};
    }
    if ( overwrite )
        return write ( file ) ? file : QString ();

    // Reserve the name exclusively. QFile::rename may fall back to copying over a concurrently created file.
    // The writer commits via QSaveFile, replacing only this zero-byte reservation.
    QString next = file;
    for ( int n = 1;; ++n )
    {
        QFile reserved ( next );
        if ( reserved.open ( QIODevice::WriteOnly | QIODevice::NewOnly ) )
        {
            reserved.close ();
            if ( write ( next ) )
                return next;
            if ( reserved.size () == 0 )
                reserved.remove ();
            return {};
        }
        if ( !QFileInfo::exists ( next ) )
        {
            error = reserved.errorString ();
            return {};
        }
        next = dir.filePath ( info.completeBaseName () + "_" + QString::number ( n ) + "." + info.suffix () );
    }
}
} // namespace SaveOptions
